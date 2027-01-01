#include "report.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace scenarios {

bool Rule::holds() const {
    switch (kind) {
        case RuleKind::Allowed: return true;
        case RuleKind::Forbidden: return yes == 0;
        case RuleKind::Situation:
        case RuleKind::Required:
            if (more_than >= 0.0) return yes > more_than * (yes + no);
            return yes > 0 && no == 0;
    }
    return false;
}

void Report::begin_run(std::string scene_case, std::string fighter, std::uint64_t seed) {
    case_ = std::move(scene_case);
    fighter_ = std::move(fighter);
    label_ = fighter_ + ", " + case_ + ", зерно " + std::to_string(seed);
}

void Report::end_runs() {
    case_ = fighter_ = "";
    label_ = "по всем прогонам";
}

void Report::count(RuleKind kind, const std::string& text, bool yes, double more_than) {
    auto rule = std::find_if(rules_.begin(), rules_.end(), [&](const Rule& r) { return r.text == text; });
    if (rule == rules_.end()) {
        rules_.push_back({kind, text, 0, 0, more_than, ""});
        rule = rules_.end() - 1;
    }
    if (rule->kind != kind) throw std::logic_error("правило записано дважды по-разному: " + text);
    ++(yes ? rule->yes : rule->no);
    const bool broken = kind == RuleKind::Forbidden ? yes : !yes;
    if (broken && rule->example.empty()) rule->example = label_;
}

void Report::absorb(const Report& other) {
    for (const Rule& theirs : other.rules_) {
        const auto mine = std::find_if(rules_.begin(), rules_.end(), [&](const Rule& r) { return r.text == theirs.text; });
        if (mine == rules_.end()) {
            rules_.push_back(theirs);
            continue;
        }
        if (mine->kind != theirs.kind) throw std::logic_error("правило записано дважды по-разному: " + theirs.text);
        mine->yes += theirs.yes;
        mine->no += theirs.no;
        if (mine->example.empty()) mine->example = theirs.example;
    }
    for (const auto& [key, list] : other.measures_) {
        auto& ours = measures_[key];
        ours.insert(ours.end(), list.begin(), list.end());
    }
}

bool Report::situation(const std::string& text, bool ok) {
    count(RuleKind::Situation, text, ok);
    return ok;
}
void Report::required(const std::string& text, bool ok) { count(RuleKind::Required, text, ok); }
void Report::compared(const std::string& text, bool ok, double value, const std::string& limit) {
    required(text, ok);
    const auto rule = std::find_if(rules_.begin(), rules_.end(), [&](const Rule& r) { return r.text == text; });
    rule->value = value;
    rule->limit = limit;
}
void Report::mostly(const std::string& text, bool ok, double more_than) { count(RuleKind::Required, text, ok, more_than); }
void Report::forbidden(const std::string& text, bool happened) { count(RuleKind::Forbidden, text, happened); }
void Report::allowed(const std::string& text, bool happened) { count(RuleKind::Allowed, text, happened); }

void Report::measure(const std::string& name, double value) { measures_[{name, case_, fighter_}].push_back(value); }

std::vector<double> Report::values(const std::string& name, const std::string& scene_case, const std::string& fighter) const {
    std::vector<double> result;
    for (const auto& [key, list] : measures_) {
        const auto& [what, where, who] = key;
        if (what != name || (!scene_case.empty() && where != scene_case) || (!fighter.empty() && who != fighter)) continue;
        result.insert(result.end(), list.begin(), list.end());
    }
    return result;
}

double Report::total(const std::string& name, const std::string& scene_case, const std::string& fighter) const {
    const auto list = values(name, scene_case, fighter);
    return std::accumulate(list.begin(), list.end(), 0.0);
}

// Нет данных: NaN, и любое сравнение с ним ложно. Поэтому правило без данных не проходит.
double Report::mean(const std::string& name, const std::string& scene_case, const std::string& fighter) const {
    const auto list = values(name, scene_case, fighter);
    if (list.empty()) return std::numeric_limits<double>::quiet_NaN();
    return std::accumulate(list.begin(), list.end(), 0.0) / static_cast<double>(list.size());
}

double Report::spread(const std::string& name, const std::string& scene_case) const {
    auto list = values(name, scene_case, "");
    if (list.empty()) return std::numeric_limits<double>::quiet_NaN();
    std::sort(list.begin(), list.end());
    const std::size_t cut = list.size() / 10;
    return list[list.size() - 1 - cut] - list[cut];
}

bool Report::passed() const {
    return !rules_.empty() && std::all_of(rules_.begin(), rules_.end(), [](const Rule& r) { return r.holds(); });
}

std::string Report::rules_text() const {
    std::ostringstream out;
    out.precision(3);
    for (const Rule& r : rules_) {
        const char* kind = r.kind == RuleKind::Situation   ? "обстановка"
                           : r.kind == RuleKind::Required  ? "должно"
                           : r.kind == RuleKind::Forbidden ? "нельзя"
                                                           : "можно";
        out << (r.kind == RuleKind::Allowed ? "  ·   " : r.holds() ? "  да  " : "  НЕТ ") << kind << ": " << r.text << " ("
            << r.yes << " из " << r.yes + r.no << ")";
        if (!r.holds()) out << ", например: " << r.example;
        out << "\n";
    }
    return out.str();
}

std::string Report::table(int scenario) const {
    std::ostringstream out;
    out.precision(3);
    for (const Rule& r : rules_) {
        const int all = r.yes + r.no;
        out << "| " << scenario << " | " << r.text << " | " << (r.kind == RuleKind::Allowed ? "можно" : r.holds() ? "да" : "НЕТ") << " | ";
        if (r.value && std::isnan(*r.value)) out << "нет данных";
        else if (r.value) out << *r.value;
        else out << 100.0 * r.yes / std::max(all, 1) << "% (" << r.yes << " из " << all << ")";
        out << " | ";
        if (r.value) out << r.limit;
        else if (r.kind == RuleKind::Allowed) out << "нет";
        else if (r.kind == RuleKind::Forbidden) out << "0%";
        else if (r.more_than >= 0.0) out << "больше " << 100.0 * r.more_than << "%";
        else out << "100%";
        out << " | " << (r.holds() || r.value ? "" : r.example) << " |\n";
    }
    return out.str();
}

std::string Report::numbers() const {
    std::ostringstream out;
    out.precision(3);
    std::string previous;
    for (const auto& [key, list] : measures_) {
        const auto& [what, where, who] = key;
        if (what + where != previous) out << (previous.empty() ? "" : "\n") << "  " << what << " [" << where << "]:";
        previous = what + where;
        out << " " << who << " " << std::accumulate(list.begin(), list.end(), 0.0) / static_cast<double>(list.size()) << ";";
    }
    if (!previous.empty()) out << "\n";
    return out.str();
}

}  // namespace scenarios
