#pragma once

#include <cstddef>
#include <functional>
#include <memory>

namespace callsign {

// Делит работу между потоками. При одном потоке всё идёт в вызывающем, без пула.
class Workers {
public:
    // 0: столько потоков, сколько есть у процессора.
    explicit Workers(unsigned threads);
    ~Workers();
    Workers(const Workers&) = delete;
    Workers& operator=(const Workers&) = delete;

    unsigned threads() const { return threads_; }

    // Вызывает work(i) для каждого i от 0 до count. Порядок не определён.
    // Возвращается, когда закончены все. Первая ошибка пробрасывается наружу.
    void for_each(std::size_t count, const std::function<void(std::size_t)>& work);
    // То же, но каждый i раздаётся отдельно: для дорогой и неровной работы.
    void for_each_single(std::size_t count, const std::function<void(std::size_t)>& work);

private:
    void split(std::size_t count, std::size_t blocks, const std::function<void(std::size_t)>& work);

    struct Pool;
    unsigned threads_;
    std::unique_ptr<Pool> pool_;
};

}  // namespace callsign
