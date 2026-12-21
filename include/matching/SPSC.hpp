#pragma once
#include <array>
#include <atomic>
#include <cassert>
#include <iostream>
#include <stdexcept>
#include <thread>

template <class T, int C, bool debug = false>
class SPSC {
   public:
    SPSC() {};
    void write(const T& order) {
        while (!canWrite()) {
            throw std::runtime_error("Queue full");
            //std::cout << "Queue full" << std::endl;
            //std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        int l = last_.load(std::memory_order_relaxed);
        buffer_[l & (C - 1)] = order;
        last_.store(l + 1, std::memory_order_release);
    }

    void tryWrite(const T& order) {
        if (!canWrite()) return;
        int l = last_.load(std::memory_order_relaxed);
        buffer_[l & (C - 1)] = order;
        last_.store(l + 1, std::memory_order_release);
    }

    T read() {
        if (!canRead()) throw std::runtime_error("Queue empty");
        int f = first_.load(std::memory_order_relaxed);
        T ret = buffer_[f & (C - 1)];
        buffer_[f & (C - 1)] = T();
        first_.store(f + 1, std::memory_order_release);
        return ret;
    }

    std::vector<T> drain() {
        int f = first_.load(std::memory_order_relaxed);
        int l = last_.load(std::memory_order_acquire);

        std::vector<T> ret;
        ret.reserve(l - f);
        for (int i = f; i < l; ++i) {
            ret.push_back(buffer_[i & (C - 1)]);
        }

        first_.store(l, std::memory_order_release);
        return ret;
    }

    bool canRead() {
        return first_.load(std::memory_order_relaxed) !=
               last_.load(std::memory_order_acquire);
    }

    bool canWrite() {
        return last_.load(std::memory_order_relaxed) -
                   first_.load(std::memory_order_acquire) <
               C;
    }

    int capacity() { return C; }

   private:
    std::array<T, C> buffer_;
    alignas(64) std::atomic<uint64_t> first_{0}, last_{0};
};

template <class T, bool debug = false>
using DefaultSPSC = SPSC<T, (1 << 22), debug>;
