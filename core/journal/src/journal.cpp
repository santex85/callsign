#include "callsign/journal/journal.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

#include "format.hpp"

namespace callsign {
namespace {

using namespace record_format;

class FileJournal final : public Journal {
public:
    explicit FileJournal(std::filesystem::path path) : path_(std::move(path)) {}

    void begin(const BattleSetup& setup, const Catalog& catalog) override {
        if (stage_ != Stage::New) throw std::logic_error("журнал уже начат");
        file_.open(path_, std::ios::binary | std::ios::trunc);
        check_file();
        stage_ = Stage::Open;
        fighters_ = setup.fighters.size();
        blocks_.assign(fighters_ * fighter_blocks, {});

        Bytes head(signature.begin(), signature.end());
        Writer{head}(version, schema());
        write(head);

        now_.clear();
        Writer{now_}(setup, catalog);
        chunk_.clear();
        pack({}, now_, chunk_);
        write_chunk(ChunkKind::Head, 0);
    }

    void record(const Frame& frame) override {
        if (stage_ != Stage::Open) throw std::logic_error("журнал не начат или уже закончен");
        if (frame.clock.tick != static_cast<Tick>(frames_)) {
            throw std::logic_error("журнал ждал шаг " + std::to_string(frames_) + ", а получил " +
                                   std::to_string(frame.clock.tick));
        }
        if (frame.bodies.size() != fighters_ || frame.minds.size() != fighters_) {
            throw std::logic_error("число бойцов в журнале изменилось посреди боя");
        }
        if (frames_ % whole_frame_every == 0) {
            for (Bytes& block : blocks_) block.clear();
        }
        chunk_.clear();
        common_block(frame, [this](const auto&... values) {
            now_.clear();
            Writer{now_}(values...);
            pack({}, now_, chunk_);
        });
        auto before = blocks_.begin();
        for (std::size_t i = 0; i < fighters_; ++i) {
            each_fighter_block(frame.bodies[i], frame.minds[i], [&](const auto&... values) {
                now_.clear();
                Writer{now_}(values...);
                pack(*before, now_, chunk_);
                std::swap(*before++, now_);
            });
        }
        write_chunk(ChunkKind::Frame, frames_);
        ++frames_;
    }

    void finish() override {
        if (stage_ != Stage::Open) throw std::logic_error("журнал не начат или уже закончен");
        stage_ = Stage::Finished;
        chunk_.clear();
        write_chunk(ChunkKind::End, frames_);
        file_.close();
        check_file();
    }

private:
    enum class Stage { New, Open, Finished };

    void check_file() const {
        if (!file_) throw std::runtime_error("не удалось записать бой в файл " + path_.string());
    }
    void write(const Bytes& bytes) {
        file_.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        check_file();
    }
    void write_chunk(ChunkKind kind, std::size_t number) {
        if (chunk_.size() > UINT32_MAX || number > UINT32_MAX) throw std::length_error("бой слишком велик для записи");
        ChunkHeader header{kind, static_cast<std::uint32_t>(number), static_cast<std::uint32_t>(chunk_.size()),
                           chunk_hash(chunk_)};
        Bytes bytes;
        Writer{bytes}(header.kind, header.number, header.size, header.hash, header.expected_self_check());
        write(bytes);
        write(chunk_);
        file_.flush();
        check_file();
    }

    std::filesystem::path path_;
    std::ofstream file_;
    Stage stage_ = Stage::New;
    std::size_t fighters_ = 0;
    std::size_t frames_ = 0;
    std::vector<Bytes> blocks_;  // блоки бойцов прошлого шага
    Bytes now_;
    Bytes chunk_;
};

class NoJournal final : public Journal {
public:
    void begin(const BattleSetup&, const Catalog&) override {}
    void record(const Frame&) override {}
    void finish() override {}
};

class FileRecord final : public BattleRecord {
public:
    explicit FileRecord(const std::filesystem::path& path) : path_(path), file_(path, std::ios::binary) {
        if (!file_) fail("не открывается");
        file_size_ = std::filesystem::file_size(path);
        read_head();
        find_frames();
    }

    const BattleSetup& setup() const override { return setup_; }
    const Catalog& catalog() const override { return catalog_; }
    std::size_t frame_count() const override { return frames_.size(); }
    RecordState state() const override { return state_; }

    RecordedFrame read(std::size_t frame) override {
        if (frame >= frames_.size() && state_ == RecordState::Damaged) {
            fail("файл испорчен, прочитать можно только шаги до " + std::to_string(frames_.size()));
        }
        if (frame >= frames_.size()) {
            throw std::out_of_range("в записи нет шага " + std::to_string(frame) + ", всего их " +
                                    std::to_string(frames_.size()));
        }
        try {
            go_to(frame);
            return decode();
        } catch (const std::exception& error) {
            ready_ = 0;
            fail("не читается шаг " + std::to_string(frame) + ": " + error.what());
        }
    }

private:
    struct Chunk {
        std::uint64_t at = 0;  // где в файле начинается содержимое
        ChunkHeader header;
    };

    [[noreturn]] void fail(const std::string& what) const {
        throw std::runtime_error("запись боя " + path_.string() + ": " + what);
    }

    bool read_bytes(std::uint64_t at, std::size_t size, Bytes& bytes) {
        if (at > file_size_ || size > file_size_ - at) return false;
        bytes.resize(size);
        file_.clear();
        file_.seekg(static_cast<std::streamoff>(at));
        file_.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
        return static_cast<bool>(file_);
    }

    // Пусто: целого куска здесь нет, причина в state_.
    std::optional<Chunk> read_chunk_header(std::uint64_t at) {
        state_ = RecordState::Torn;
        Bytes bytes;
        if (!read_bytes(at, chunk_header_size, bytes)) return std::nullopt;
        Chunk chunk{at + chunk_header_size, {}};
        ChunkHeader& header = chunk.header;
        Reader{bytes}(header.kind, header.number, header.size, header.hash, header.self_check);
        if (header.self_check != header.expected_self_check()) {
            state_ = RecordState::Damaged;
            return std::nullopt;
        }
        if (header.size > file_size_ - chunk.at) return std::nullopt;
        return chunk;
    }

    void load(const Chunk& chunk) {
        if (!read_bytes(chunk.at, chunk.header.size, chunk_)) throw std::runtime_error("файл не читается");
        if (chunk_hash(chunk_) != chunk.header.hash) throw std::runtime_error("файл испорчен");
    }

    void read_head() {
        Bytes bytes;
        if (!read_bytes(0, file_header_size, bytes) || !std::equal(signature.begin(), signature.end(), bytes.begin())) {
            fail("это не запись боя");
        }
        std::uint32_t file_version = 0;
        std::uint64_t file_schema = 0;
        Reader{std::span<const std::uint8_t>(bytes).subspan(signature.size())}(file_version, file_schema);
        if (file_version != version || file_schema != schema()) {
            fail("сделана другой версией игры, запишите бой заново");
        }
        const auto head = read_chunk_header(file_header_size);
        if (!head || head->header.kind != ChunkKind::Head) fail("нет начала боя");
        try {
            load(*head);
            std::span<const std::uint8_t> in = chunk_;
            Bytes block;
            unpack(in, block);
            Reader reader{block};
            reader(setup_, catalog_);
            reader.expect_end();
        } catch (const std::exception& error) {
            fail(std::string("не читается начало боя: ") + error.what());
        }
        blocks_.assign(1 + setup_.fighters.size() * fighter_blocks, {});
        frames_at_ = head->at + head->header.size;
    }

    void find_frames() {
        std::uint64_t at = frames_at_;
        while (const auto chunk = read_chunk_header(at)) {
            at = chunk->at + chunk->header.size;
            const ChunkHeader& header = chunk->header;
            const bool expected = header.number == frames_.size();
            if (header.kind == ChunkKind::Frame && expected) {
                frames_.push_back(*chunk);
                continue;
            }
            const bool end = header.kind == ChunkKind::End && expected && at == file_size_;
            state_ = end ? RecordState::Complete : RecordState::Damaged;
            return;
        }
    }

    // Приводит blocks_ к нужному кадру. ready_ это номер кадра плюс один, ноль: в blocks_ ничего нет.
    void go_to(std::size_t frame) {
        const std::size_t whole = frame - frame % whole_frame_every;
        if (ready_ == frame + 1) return;
        std::size_t next = ready_ > whole && ready_ <= frame ? ready_ : whole;
        ready_ = 0;
        for (; next <= frame; ++next) {
            load(frames_[next]);
            if (next % whole_frame_every == 0) {
                for (Bytes& block : blocks_) block.clear();
            }
            blocks_.front().clear();  // общий блок всегда записан целиком
            std::span<const std::uint8_t> in = chunk_;
            for (Bytes& block : blocks_) unpack(in, block);
            if (!in.empty()) throw std::runtime_error("лишние данные");
        }
        ready_ = frame + 1;
    }

    RecordedFrame decode() const {
        RecordedFrame frame;
        auto block = blocks_.begin();
        const auto take = [&block](auto&... values) {
            Reader reader{*block++};
            reader(values...);
            reader.expect_end();
        };
        common_block(frame, take);
        frame.bodies.resize(setup_.fighters.size());
        frame.minds.resize(setup_.fighters.size());
        for (std::size_t i = 0; i < frame.bodies.size(); ++i) each_fighter_block(frame.bodies[i], frame.minds[i], take);
        return frame;
    }

    std::filesystem::path path_;
    std::ifstream file_;
    std::uint64_t file_size_ = 0;
    std::uint64_t frames_at_ = 0;
    BattleSetup setup_;
    Catalog catalog_;
    std::vector<Chunk> frames_;
    RecordState state_ = RecordState::Torn;
    std::vector<Bytes> blocks_;  // первый общий, дальше блоки бойцов
    std::size_t ready_ = 0;
    Bytes chunk_;
};

bool explained(const Decision& decision) {
    if (decision.reason.text.empty()) return false;
    for (const RejectedOption& option : decision.rejected) {
        if (option.reason.text.empty()) return false;
    }
    return true;
}

}  // namespace

std::unique_ptr<Journal> make_journal(std::filesystem::path file) {
    if (file.empty()) return std::make_unique<NoJournal>();
    return std::make_unique<FileJournal>(std::move(file));
}

std::unique_ptr<BattleRecord> open_record(const std::filesystem::path& file) {
    return std::make_unique<FileRecord>(file);
}

std::vector<UnexplainedDecision> unexplained_decisions(BattleRecord& record) {
    if (record.state() != RecordState::Complete) {
        throw std::runtime_error("запись боя не целая, обо всех решениях по ней судить нельзя");
    }
    std::vector<UnexplainedDecision> result;
    for (std::size_t i = 0; i < record.frame_count(); ++i) {
        const RecordedFrame frame = record.read(i);
        for (const auto& [fighter, decision] : frame.decisions) {
            const UnexplainedDecision found{frame.clock.tick, fighter, !explained(decision), decision.rejected.empty()};
            if (found.no_reason || found.no_rejected) result.push_back(found);
        }
    }
    return result;
}

}  // namespace callsign
