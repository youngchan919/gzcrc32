#pragma once
#include <condition_variable>
#include <future>
#include <functional>
#include <memory>
#include <vector>
#include <queue>
#include <thread>

namespace gz {
// The caller is one of the N threads and consumes results in file order.
// The scheduler keeps a bounded number of futures in flight.
class Pool {
    std::mutex mutex;
    std::condition_variable wake;
    std::queue<std::function<void(unsigned)>> jobs;
    bool done = false;
    std::vector<std::thread> workers;

    void run(unsigned id) {
        for (;;) {
            std::function<void(unsigned)> job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [&] { return done || !jobs.empty(); });
                if (done) return;
                job = std::move(jobs.front());
                jobs.pop();
            }
            job(id);
        }
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            done = true;
        }
        wake.notify_all();
        for (auto& t : workers) t.join();
    }
public:
    explicit Pool(unsigned n) {
        try {
            for (unsigned i = 1; i < n; ++i)
                workers.emplace_back([this, i] { run(i); });
        } catch (...) {
            stop();
            throw;
        }
    }
    ~Pool() { stop(); }

    // When waiting for the front result, decode another queued interval
    // on the caller. This keeps both cores useful even with just -t 2.
    void help() {
        std::function<void(unsigned)> job;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (jobs.empty()) return;
            job = std::move(jobs.front());
            jobs.pop();
        }
        job(0);
    }

    template<class F>
    auto submit(F fn) {
        using Output = decltype(fn(0u));
        auto task = std::make_shared<std::packaged_task<Output(unsigned)>>(std::move(fn));
        auto future = task->get_future();
        if (workers.empty()) (*task)(0);
        else {
            {
                std::lock_guard<std::mutex> lock(mutex);
                jobs.emplace([task](unsigned id) { (*task)(id); });
            }
            wake.notify_one();
        }
        return future;
    }
};
} // namespace gz
