#include "table.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace callsign::fights {
namespace {

constexpr double two_sigma = 1.96;  // ошибка в 1 случае из 20
constexpr double rare = 0.05;
constexpr std::size_t few = 20;  // на восьми боях ложная тревога выходила почти вдвое чаще обещанной

double mean(const std::vector<double>& all) {
    double sum = 0.0;
    for (const double v : all) sum += v;
    return sum / static_cast<double>(all.size());
}

double error_of_mean(const std::vector<double>& all) {
    if (all.size() < 2) return 0.0;
    const double middle = mean(all), n = static_cast<double>(all.size());
    double spread = 0.0;
    for (const double v : all) spread += (v - middle) * (v - middle);
    return std::sqrt(spread / (n - 1.0) / n);
}

double median(std::vector<double> all) {
    std::sort(all.begin(), all.end());
    return 0.5 * (all[(all.size() - 1) / 2] + all[all.size() / 2]);
}

template <class Get>
std::vector<double> each(const std::vector<Fight>& fights, Get&& get) {
    std::vector<double> all;
    for (const Fight& fight : fights) all.push_back(get(fight));
    return all;
}

std::string number(double value, int digits, bool sign = false) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(digits) << (sign ? std::showpos : std::noshowpos) << value;
    std::string text = out.str();
    std::replace(text.begin(), text.end(), '.', ',');
    return text;
}

const char* yes_no(bool yes) { return yes ? "да" : "нет"; }

}  // namespace

double chance(long only_before, long only_after) {
    const long all = only_before + only_after;
    double sum = 0.0;
    for (long i = 0; i <= std::min(only_before, only_after); ++i) {
        sum += std::exp(std::lgamma(static_cast<double>(all + 1)) - std::lgamma(static_cast<double>(i + 1)) -
                        std::lgamma(static_cast<double>(all - i + 1)) - static_cast<double>(all) * std::log(2.0));
    }
    return std::min(2.0 * sum, 1.0);
}

std::string compare(std::span<const Fight> before, std::span<const Fight> after, std::uint64_t count) {
    std::vector<Fight> was, now;
    std::size_t same = 0, alike = 0;
    for (const Fight& b : before) {
        const auto a = std::find_if(after.begin(), after.end(), [&](const Fight& f) { return f.seed == b.seed; });
        if (b.seed > count || a == after.end()) continue;
        was.push_back(b);
        now.push_back(*a);
        same += a->digest == b.digest;
        alike += a->values == b.values;
    }
    if (was.empty()) throw std::invalid_argument("нет ни одного боя, посчитанного в обеих версиях");

    std::ostringstream out;
    out << "Боёв на версию: " << was.size() << ". ";
    if (same == was.size()) {
        out << "Все бои совпали шаг в шаг: поведение не изменилось.\n\n";
    } else {
        out << "Совпали шаг в шаг: " << same << ", совпали по всем числам: " << alike << ".\n";
        // Отпечаток берёт и память бойца: новое поле меняет его, даже если бойцы ведут себя по-прежнему.
        if (alike > same) out << "Где сошлись все числа, а отпечаток нет, бойцы скорее всего вели себя так же, но это не доказано.\n";
        out << "\n";
    }
    if (was.size() < few) out << "Боёв меньше " << few << ": это проба запуска, выводов по ней не делать.\n\n";
    out << "| В среднем за бой | До | После | Разница | Случайность даёт до | Больше случайности |\n| --- | --- | --- | --- | --- | --- |\n";
    const auto average = [&](const char* what, int digits, auto&& get) {
        const std::vector<double> b = each(was, get), a = each(now, get);
        // Сравниваем бой с тем же номером: мелкая правка многие бои не меняет, и случайности в разнице меньше.
        std::vector<double> changes;
        for (std::size_t i = 0; i < a.size(); ++i) changes.push_back(a[i] - b[i]);
        const double noise = two_sigma * error_of_mean(changes), change = mean(changes);
        out << "| " << what << " | " << number(mean(b), digits) << " | " << number(mean(a), digits) << " | " << number(change, digits, true) << " | "
            << number(noise, digits) << " | " << yes_no(std::abs(change) > noise) << " |\n";
    };
    const auto plain = [](Value value) { return [value](const Fight& f) { return static_cast<double>(f[value]); }; };
    average("Наших выбыло: убиты или тяжело ранены", 2, plain(Value::OursOut));
    average("Наших убито", 2, plain(Value::OursDead));
    average("Наших ранено хоть раз, вместе с выбывшими", 2, plain(Value::OursHurt));
    average("Чужих выбыло", 2, plain(Value::TheirsOut));
    average("Чужих убито", 2, plain(Value::TheirsDead));
    average("Чужих ранено хоть раз, вместе с выбывшими", 2, plain(Value::TheirsHurt));
    average("Закончено перевязок у наших", 2, plain(Value::OursBandaged));
    average("Закончено перевязок у чужих", 2, plain(Value::TheirsBandaged));
    average("Минут до последнего выстрела", 1, [](const Fight& f) { return static_cast<double>(f[Value::Seconds]) / 60.0; });
    average("Выстрелов", 0, plain(Value::Shots));

    out << "\n| В скольких боях | До | После | Больше случайности |\n| --- | --- | --- | --- |\n";
    const auto share = [&](const char* what, auto&& is) {
        long b = 0, a = 0, only_before = 0, only_after = 0;
        for (std::size_t i = 0; i < was.size(); ++i) {
            const bool before_is = is(was[i]), after_is = is(now[i]);
            b += before_is;
            a += after_is;
            only_before += before_is && !after_is;
            only_after += after_is && !before_is;
        }
        out << "| " << what << " | " << b << " | " << a << " | " << yes_no(chance(only_before, only_after) < rare) << " |\n";
    };
    share("Наши попали в своего", [](const Fight& f) { return f[Value::OursHitOwn] > 0; });
    share("Чужие попали в своего", [](const Fight& f) { return f[Value::TheirsHitOwn] > 0; });
    share("Наших ранено или выбыло больше 4", [](const Fight& f) { return f[Value::OursHurt] > 4; });
    share("Наших убито больше 2", [](const Fight& f) { return f[Value::OursDead] > 2; });
    share("Наши без единой раны", [](const Fight& f) { return f[Value::OursHurt] == 0; });
    share("Чужих выбыло больше, чем наших", [](const Fight& f) { return f[Value::TheirsOut] > f[Value::OursOut]; });

    const auto total = [](const std::vector<Fight>& fights, Value value) {
        long sum = 0;
        for (const Fight& fight : fights) sum += fight[value];
        return sum;
    };
    out << "\nВсего попаданий по своим: у наших было " << total(was, Value::OursHitOwn) << ", стало " << total(now, Value::OursHitOwn) << "; у чужих было "
        << total(was, Value::TheirsHitOwn) << ", стало " << total(now, Value::TheirsHitOwn)
        << ". Это для справки: одна очередь даёт сразу много, поэтому судить по числу боёв выше.\n"
        << "\nРаненых и выбывших наших в серединном бою, половина боёв не хуже: до " << number(median(each(was, plain(Value::OursHurt))), 1) << ", после "
        << number(median(each(now, plain(Value::OursHurt))), 1) << " из 8.\n"
        << "«Да» бывает и случайно: в каждой строке в 1 случае из 20, а строк здесь 16. «Нет» не значит, что перемены нет: её могло не хватить на столько боёв.\n";
    return out.str();
}

}  // namespace callsign::fights
