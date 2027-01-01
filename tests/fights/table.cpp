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

struct Mean {
    double value = 0.0;
    double error = 0.0;  // ошибка среднего
    double middle = 0.0;
};

template <class Get>
Mean mean(const std::vector<Fight>& fights, Get&& get) {
    std::vector<double> all;
    for (const Fight& fight : fights) all.push_back(get(fight));
    std::sort(all.begin(), all.end());
    const auto n = static_cast<double>(all.size());
    Mean result;
    for (const double v : all) result.value += v / n;
    double spread = 0.0;
    for (const double v : all) spread += (v - result.value) * (v - result.value);
    if (all.size() > 1) result.error = std::sqrt(spread / (n - 1.0) / n);
    result.middle = 0.5 * (all[(all.size() - 1) / 2] + all[all.size() / 2]);
    return result;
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

double chance(long a, long b, long n) {
    const long both = a + b;
    const auto choose = [](long from, long take) {
        return std::lgamma(static_cast<double>(from + 1)) - std::lgamma(static_cast<double>(take + 1)) - std::lgamma(static_cast<double>(from - take + 1));
    };
    const auto probability = [&](long i) { return std::exp(choose(n, i) + choose(n, both - i) - choose(2 * n, both)); };
    const double seen = probability(a) * (1.0 + 1e-9);
    double sum = 0.0;
    for (long i = std::max(0L, both - n); i <= std::min(n, both); ++i) {
        if (const double p = probability(i); p <= seen) sum += p;
    }
    return std::min(sum, 1.0);
}

std::string compare(std::span<const Fight> before, std::span<const Fight> after, std::uint64_t count) {
    std::vector<Fight> was, now;
    std::size_t same = 0;
    for (const Fight& b : before) {
        const auto a = std::find_if(after.begin(), after.end(), [&](const Fight& f) { return f.seed == b.seed; });
        if (b.seed > count || a == after.end()) continue;
        was.push_back(b);
        now.push_back(*a);
        same += a->digest == b.digest;
    }
    if (was.empty()) throw std::invalid_argument("нет ни одного боя, посчитанного в обеих версиях");

    std::ostringstream out;
    out << "Боёв на версию: " << was.size() << ". ";
    if (same == was.size()) {
        out << "Все бои совпали шаг в шаг: поведение не изменилось.\n\n";
    } else {
        out << "Совпали целиком: " << same << ".\n\n";
    }
    if (was.size() < few) out << "Боёв меньше " << few << ": это проба запуска, выводов по ней не делать.\n\n";
    out << "| В среднем за бой | До | После | Разница | Случайность даёт до | Больше случайности |\n| --- | --- | --- | --- | --- | --- |\n";
    const auto average = [&](const char* what, int digits, auto&& get) {
        const Mean b = mean(was, get), a = mean(now, get);
        const double noise = two_sigma * std::hypot(a.error, b.error), change = a.value - b.value;
        out << "| " << what << " | " << number(b.value, digits) << " | " << number(a.value, digits) << " | " << number(change, digits, true) << " | "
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

    const auto n = static_cast<long>(was.size());
    out << "\n| В скольких боях | До | После | Больше случайности |\n| --- | --- | --- | --- |\n";
    const auto share = [&](const char* what, auto&& is) {
        const auto b = static_cast<long>(std::count_if(was.begin(), was.end(), is)), a = static_cast<long>(std::count_if(now.begin(), now.end(), is));
        out << "| " << what << " | " << b << " | " << a << " | " << yes_no(chance(b, a, n) < rare) << " |\n";
    };
    share("Наши попали в своего", [](const Fight& f) { return f[Value::OursHitOwn] > 0; });
    share("Чужие попали в своего", [](const Fight& f) { return f[Value::TheirsHitOwn] > 0; });
    share("Наших ранено или выбыло больше 4", [](const Fight& f) { return f[Value::OursHurt] > 4; });
    share("Наших убито больше 2", [](const Fight& f) { return f[Value::OursDead] > 2; });
    share("Наши без единой раны", [](const Fight& f) { return f[Value::OursHurt] == 0; });
    share("Чужих выбыло больше, чем наших", [](const Fight& f) { return f[Value::TheirsOut] > f[Value::OursOut]; });

    out << "\nРаненых и выбывших наших в серединном бою, половина боёв не хуже: до " << number(mean(was, plain(Value::OursHurt)).middle, 1) << ", после "
        << number(mean(now, plain(Value::OursHurt)).middle, 1) << " из 8.\n"
        << "«Да» бывает и случайно: в каждой строке в 1 случае из 20, а строк здесь 16. «Нет» не значит, что перемены нет: её могло не хватить на столько боёв.\n";
    return out.str();
}

}  // namespace callsign::fights
