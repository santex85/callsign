#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace scenarios {

enum class RuleKind {
    Situation,  // обстановка сложилась, иначе проверять нечего
    Required,   // должно быть видно
    Forbidden,  // нельзя: ошибка кода
    Allowed,    // можно: только считаем, на итог не влияет
};

struct Rule {
    RuleKind kind = RuleKind::Required;
    std::string text;
    int yes = 0;
    int no = 0;
    double more_than = -1.0;  // доля прогонов, если правило не обязано выполняться в каждом
    std::string example;      // первый прогон, где правило нарушено

    bool holds() const;
};

// Итог сценария по всем его прогонам.
class Report {
public:
    void begin_run(std::string scene_case, std::string fighter, std::uint64_t seed);
    void end_runs();

    bool situation(const std::string& text, bool ok);
    void required(const std::string& text, bool ok);
    void mostly(const std::string& text, bool ok, double more_than);  // в доле прогонов больше more_than
    void forbidden(const std::string& text, bool happened);
    void allowed(const std::string& text, bool happened);

    // Числа прогона, по ним сравниваем бойцов и условия. Пустая строка в запросе: любые.
    void measure(const std::string& name, double value);
    double mean(const std::string& name, const std::string& scene_case = "", const std::string& fighter = "") const;
    double total(const std::string& name, const std::string& scene_case = "", const std::string& fighter = "") const;
    double spread(const std::string& name, const std::string& scene_case = "") const;  // наибольшее минус наименьшее

    bool passed() const;
    const std::vector<Rule>& rules() const { return rules_; }
    std::string text() const;

private:
    void count(RuleKind kind, const std::string& text, bool yes, double more_than = -1.0);
    std::vector<double> values(const std::string& name, const std::string& scene_case, const std::string& fighter) const;

    std::string case_, fighter_, label_;
    std::vector<Rule> rules_;
    std::map<std::tuple<std::string, std::string, std::string>, std::vector<double>> measures_;  // что, условия, боец
};

}  // namespace scenarios
