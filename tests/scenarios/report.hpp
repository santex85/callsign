#pragma once

#include <cstdint>
#include <map>
#include <optional>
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
    std::optional<double> value;  // что вышло у сравнения всех прогонов
    std::string limit;            // и с чем сравнивали, словами для таблицы

    bool holds() const;
};

// Итог сценария по всем его прогонам.
class Report {
public:
    void begin_run(std::string scene_case, std::string fighter, std::uint64_t seed);
    void end_runs();
    void absorb(const Report& other);  // дописать прогоны из другого отчёта

    bool situation(const std::string& text, bool ok);
    void required(const std::string& text, bool ok);
    void compared(const std::string& text, bool ok, double value, const std::string& limit);  // число и порог только печатаются
    void mostly(const std::string& text, bool ok, double more_than);  // в доле прогонов больше more_than
    void forbidden(const std::string& text, bool happened);
    void allowed(const std::string& text, bool happened);

    // Числа прогона, по ним сравниваем бойцов и условия. Пустая строка в запросе: любые.
    void measure(const std::string& name, double value);
    double mean(const std::string& name, const std::string& scene_case = "", const std::string& fighter = "") const;
    double total(const std::string& name, const std::string& scene_case = "", const std::string& fighter = "") const;
    // Наибольшее минус наименьшее без десятой части самых малых и десятой части самых больших.
    // Иначе чем больше прогонов, тем вернее один запоздавший даёт разброс за всех.
    double spread(const std::string& name, const std::string& scene_case = "") const;

    bool passed() const;
    const std::vector<Rule>& rules() const { return rules_; }
    std::string text() const { return rules_text() + numbers(); }
    std::string numbers() const;                 // средние по условиям и бойцам
    std::string table(int scenario) const;       // строки таблицы: сценарий, проверка, доля, порог

private:
    std::string rules_text() const;
    void count(RuleKind kind, const std::string& text, bool yes, double more_than = -1.0);
    std::vector<double> values(const std::string& name, const std::string& scene_case, const std::string& fighter) const;

    std::string case_, fighter_, label_;
    std::vector<Rule> rules_;
    std::map<std::tuple<std::string, std::string, std::string>, std::vector<double>> measures_;  // что, условия, боец
};

}  // namespace scenarios
