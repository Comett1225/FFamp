#include "parallel.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace absent {

namespace {

struct Pool {
    std::mutex gate;
    std::mutex state;
    std::condition_variable wake;
    std::condition_variable done;
    const std::function<void(size_t)>* job = nullptr;
    size_t count = 0;
    std::atomic<size_t> next{SIZE_MAX / 2};
    std::atomic<size_t> left{0};
    size_t round = 0;
    size_t busy = 0;
    size_t helpers = 0;

    Pool() {
        helpers = std::clamp<size_t>(std::thread::hardware_concurrency(), 1, 8) - 1;
        for (size_t i = 0; i < helpers; ++i) std::thread([this] { serve(); }).detach();
    }

    void drain() {
        for (size_t i = next.fetch_add(1); i < count; i = next.fetch_add(1)) {
            (*job)(i);
            if (left.fetch_sub(1) == 1) {
                std::lock_guard<std::mutex> lock(state);
                done.notify_all();
            }
        }
    }

    void serve() {
        size_t seen = 0;
        std::unique_lock<std::mutex> lock(state);
        for (;;) {
            wake.wait(lock, [&] { return round != seen; });
            seen = round;
            ++busy;
            lock.unlock();
            drain();
            lock.lock();
            if (--busy == 0) done.notify_all();
        }
    }

    void run(size_t jobs, const std::function<void(size_t)>& work) {
        std::unique_lock<std::mutex> only(gate, std::try_to_lock);
        if (!only.owns_lock() || !helpers || jobs < 2) {
            for (size_t i = 0; i < jobs; ++i) work(i);
            return;
        }
        {
            std::unique_lock<std::mutex> lock(state);
            done.wait(lock, [&] { return busy == 0; });
            job = &work;
            count = left = jobs;
            next = 0;
            ++round;
        }
        wake.notify_all();
        drain();
        std::unique_lock<std::mutex> lock(state);
        done.wait(lock, [&] { return left == 0; });
        next = SIZE_MAX / 2;
    }
};

Pool& pool() {
    static Pool* made = new Pool;
    return *made;
}

}

static thread_local int gLimit = 0;

int workerLimit() { return gLimit; }

int workerCores() {
    const int cores = int(std::max(1u, std::thread::hardware_concurrency()));
    return gLimit > 0 ? std::min(gLimit, cores) : cores;
}

QuietWork::QuietWork(int limit) : before(gLimit) { gLimit = limit; }

QuietWork::~QuietWork() { gLimit = before; }

size_t parallelWidth() { return gLimit > 0 ? 1 : pool().helpers + 1; }

int encoderThreads() { return gLimit > 0 ? gLimit : int(std::max(2u, std::thread::hardware_concurrency()) - 1); }

void parallelFor(size_t count, const std::function<void(size_t)>& job) {
    if (gLimit > 0) {
        for (size_t i = 0; i < count; ++i) job(i);
        return;
    }
    pool().run(count, job);
}

}
