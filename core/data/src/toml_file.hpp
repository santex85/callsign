#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include "callsign/contracts/parts.hpp"
#include "toml.hpp"

namespace callsign {

// Разрешённые кодом пределы. Не путать с диапазоном из файла: тот выбирает автор числа.
struct Limits {
    double min = std::numeric_limits<double>::lowest();
    double max = std::numeric_limits<double>::max();
};

// Один файл данных. Каждая ошибка называет файл и строку, незнакомое поле тоже ошибка: это опечатка.
class TomlFile {
public:
    TomlFile(std::filesystem::path path, std::initializer_list<std::string_view> fields) : path_(std::move(path)) {
        std::error_code ignored;
        std::ifstream input(path_, std::ios::binary);
        if (!std::filesystem::is_regular_file(path_, ignored) || !input) throw DataError(path_, 0, "файл не читается");
        const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        try {
            root_ = toml::parse(text);
        } catch (const toml::parse_error& error) {
            throw DataError(path_, static_cast<int>(error.source().begin.line),
                            "ошибка в записи TOML: " + std::string(error.description()));
        }
        allow_only(root_, fields);
        check_sources();
    }

    const toml::table& root() const { return root_; }

    [[noreturn]] void fail(const toml::node& where, const std::string& message) const {
        // У корня файла своей строки нет.
        throw DataError(path_, static_cast<int>(where.source().begin.line), message);
    }

    void allow_only(const toml::table& table, std::initializer_list<std::string_view> fields) const {
        for (const auto& [key, node] : table) {
            bool known = false;
            for (const std::string_view field : fields) known = known || key.str() == field;
            if (!known) fail(node, "незнакомое поле " + std::string(key.str()));
        }
    }

    const toml::node& require(const toml::table& table, std::string_view field) const {
        const toml::node* node = table.get(field);
        if (!node) fail(table, "нет поля " + std::string(field));
        return *node;
    }

    const toml::table& as_table(const toml::node& node, std::string_view what) const {
        const toml::table* table = node.as_table();
        if (!table) fail(node, std::string(what) + ": нужна таблица");
        return *table;
    }

    // Записи вида [[field]], их может не быть.
    template <class Use>
    void for_each(std::string_view field, Use use) const {
        const toml::node* node = root_.get(field);
        if (!node) return;
        const toml::array* list = node->as_array();
        if (!list) fail(*node, "нужен список записей [[" + std::string(field) + "]]");
        for (const toml::node& item : *list) use(as_table(item, field));
    }

    // То же, но хотя бы одна запись обязательна.
    template <class Use>
    void for_each_required(std::string_view field, Use use) const {
        const toml::node* node = root_.get(field);
        const toml::array* list = node ? node->as_array() : nullptr;
        if (!node || (list && list->empty())) fail(root_, "нет ни одной записи [[" + std::string(field) + "]]");
        for_each(field, use);
    }

    // Опечатка или устаревшая пометка в [marks] не должна остаться незамеченной.
    void check_marks(std::initializer_list<std::string_view> fields) const {
        const toml::node* marks = root_.get("marks");
        if (!marks) return;
        allow_only(as_table(*marks, "marks"), fields);
        for (const auto& [key, node] : *marks->as_table()) mark_range(node, key.str());
    }

    std::string text(const toml::node& node, std::string_view what) const {
        const auto value = node.value_exact<std::string>();
        if (!value) fail(node, std::string(what) + ": нужна строка");
        if (value->find_first_not_of(" \t\r\n") == std::string::npos) fail(node, std::string(what) + ": пустая строка");
        return *value;
    }

    std::string text(const toml::table& table, std::string_view field) const { return text(require(table, field), field); }

    bool flag(const toml::table& table, std::string_view field) const {
        const toml::node& node = require(table, field);
        const auto value = node.value_exact<bool>();
        if (!value) fail(node, std::string(field) + ": нужно true или false");
        return *value;
    }

    // Слово из заданного набора.
    template <class Value, std::size_t Count>
    Value choice(const toml::node& node, std::string_view what,
                 const std::array<std::pair<std::string_view, Value>, Count>& choices) const {
        const std::string word = text(node, what);
        std::string known;
        for (const auto& [name, value] : choices) {
            if (name == word) return value;
            known += (known.empty() ? "" : ", ") + std::string(name);
        }
        fail(node, std::string(what) + ": незнакомое слово " + word + ", можно: " + known);
    }

    // Число со всем, что о нём положено знать: { value, min, max, source | provisional | design, comment }.
    Parameter parameter(const toml::node& node, std::string_view name) const {
        const toml::table* table = node.as_table();
        if (!table) fail(node, std::string(name) + ": у числа нет диапазона и пометки");
        allow_only(*table, {"value", "min", "max", "source", "provisional", "design", "comment"});
        Parameter result = range_and_mark(*table, name);
        result.value = raw_number(require(*table, "value"), name);
        check_range(*table, name, result.value, result);
        return result;
    }

    void read_numbers(const toml::table& numbers, ParameterTable& into) const {
        for (const auto& [key, node] : numbers) {
            const std::string name(key.str());
            if (into.contains(name)) fail(node, name + ": это число уже задано в другом файле");
            into.set(name, parameter(node, name));
        }
    }

    // Голое число. Диапазон и пометка для всех полей с этим именем записаны один раз в таблице [marks].
    double marked_number(const toml::table& table, std::string_view field, Limits limits = {}) const {
        return marked_number(require(table, field), field, limits);
    }

    int marked_count(const toml::table& table, std::string_view field) const {
        const toml::node& node = require(table, field);
        const double value = marked_number(node, field, {0.0, 1'000'000.0});
        if (value != std::floor(value)) fail(node, std::string(field) + ": нужно целое число");
        return static_cast<int>(value);
    }

    template <std::size_t Count>
    std::array<double, Count> marked_point(const toml::table& table, std::string_view field, Limits limits = {}) const {
        const toml::node& node = require(table, field);
        const toml::array* list = node.as_array();
        if (!list || list->size() != Count) {
            fail(node, std::string(field) + ": нужен список, чисел в нём должно быть " + std::to_string(Count));
        }
        std::array<double, Count> result{};
        for (std::size_t i = 0; i < Count; ++i) result[i] = marked_number((*list)[i], field, limits);
        return result;
    }

private:
    double raw_number(const toml::node& node, std::string_view name) const {
        if (!node.is_number()) fail(node, std::string(name) + ": нужно число");
        const double value = node.value<double>().value_or(std::numeric_limits<double>::quiet_NaN());
        if (!std::isfinite(value)) fail(node, std::string(name) + ": число должно быть конечным");
        return value;
    }

    double marked_number(const toml::node& node, std::string_view field, Limits limits) const {
        const double value = raw_number(node, field);
        const toml::node* marks = root_.get("marks");
        const toml::node* mark = marks ? as_table(*marks, "marks").get(field) : nullptr;
        if (!mark) fail(node, std::string(field) + ": у числа нет диапазона и пометки в таблице [marks]");
        check_range(node, field, value, mark_range(*mark, field));
        if (value < limits.min || value > limits.max) {
            fail(node, std::string(field) + ": код принимает только от " + shown(limits.min) + " до " + shown(limits.max));
        }
        return value;
    }

    Parameter mark_range(const toml::node& mark, std::string_view field) const {
        const toml::table& table = as_table(mark, field);
        allow_only(table, {"min", "max", "source", "provisional", "design", "comment"});
        return range_and_mark(table, field);
    }

    void check_range(const toml::node& where, std::string_view name, double value, const Parameter& range) const {
        if (value < range.min || value > range.max) {
            fail(where, std::string(name) + ": " + shown(value) + " вне диапазона от " + shown(range.min) + " до " +
                            shown(range.max));
        }
    }

    Parameter range_and_mark(const toml::table& table, std::string_view name) const {
        Parameter result;
        result.min = raw_number(require(table, "min"), name);
        result.max = raw_number(require(table, "max"), name);
        if (result.min > result.max) fail(table, std::string(name) + ": min больше max");

        constexpr std::array<std::pair<std::string_view, Provenance>, 3> marks{{
            {"source", Provenance::Source},
            {"provisional", Provenance::Provisional},
            {"design", Provenance::DesignDecision},
        }};
        int found = 0;
        for (const auto& [field, provenance] : marks) {
            const toml::node* node = table.get(field);
            if (!node) continue;
            ++found;
            result.provenance = provenance;
            result.note = provenance == Provenance::Source ? source_links(*node) : text(*node, field);
        }
        if (found != 1) {
            fail(table, std::string(name) + ": нужна ровно одна пометка: source, provisional или design");
        }
        if (const toml::node* comment = table.get("comment")) result.note += "; " + text(*comment, "comment");
        return result;
    }

    // В source стоит имя из таблицы [sources] или список имён.
    std::string source_links(const toml::node& node) const {
        const toml::array* list = node.as_array();
        if (!list) return source_link(node);
        if (list->empty()) fail(node, "source: пустой список");
        std::string links;
        for (const toml::node& item : *list) links += (links.empty() ? "" : ", ") + source_link(item);
        return links;
    }

    std::string source_link(const toml::node& node) const {
        const std::string name = text(node, "source");
        const toml::node* sources = root_.get("sources");
        const toml::node* link = sources ? as_table(*sources, "sources").get(name) : nullptr;
        if (!link) fail(node, "источника " + name + " нет в таблице [sources]");
        return text(*link, name);
    }

    void check_sources() const {
        const toml::node* sources = root_.get("sources");
        if (!sources) return;
        for (const auto& [key, node] : as_table(*sources, "sources")) text(node, key.str());
    }

    static std::string shown(double value) {
        std::ostringstream out;
        out << value;
        return out.str();
    }

    std::filesystem::path path_;
    toml::table root_;
};

}  // namespace callsign
