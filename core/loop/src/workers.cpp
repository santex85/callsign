#include "callsign/loop/workers.hpp"

#include <algorithm>
#include <thread>

#include "BS_thread_pool.hpp"

namespace callsign {

struct Workers::Pool {
    explicit Pool(unsigned threads) : threads_pool(threads) {}
    BS::thread_pool<> threads_pool;
};

Workers::Workers(unsigned threads)
    : threads_(threads != 0 ? threads : std::max(1u, std::thread::hardware_concurrency())) {
    if (threads_ > 1) pool_ = std::make_unique<Pool>(threads_);
}

Workers::~Workers() = default;

void Workers::for_each(std::size_t count, const std::function<void(std::size_t)>& work) {
    if (!pool_ || count < 2) {
        for (std::size_t i = 0; i < count; ++i) work(i);
        return;
    }
    // Кусков больше, чем потоков: бойцы под огнём думают дольше, и так нагрузка ровнее.
    const std::size_t blocks = std::min<std::size_t>(count, std::size_t{threads_} * 4);
    auto done = pool_->threads_pool.submit_loop(std::size_t{0}, count, [&work](std::size_t i) { work(i); }, blocks);
    // Сначала дождаться всех: get() бросает первую ошибку, пока остальные ещё держат ссылку на work.
    done.wait();
    done.get();
}

}  // namespace callsign
