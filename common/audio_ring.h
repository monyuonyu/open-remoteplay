#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rp {

// Sound on its way from the session's thread to the output's, without locks.
// Playing begins once a little has gathered, and again after running dry;
// more than a little waiting would only be delay, so the rest is left out.
class AudioRing {
public:
    AudioRing(size_t rate, size_t channels)
        : cushion_(rate * channels * 20 / 1000), limit_(rate * channels * 70 / 1000), ring_(rate * channels / 2) {}

    void write(const int16_t* samples, size_t count) {
        const size_t at = written_.load(std::memory_order_relaxed);
        if (at - read_.load(std::memory_order_acquire) + count > limit_) return;
        for (size_t i = 0; i < count; ++i) ring_[(at + i) % ring_.size()] = samples[i];
        written_.store(at + count, std::memory_order_release);
    }

    // Gives each sample to put(index, value): silence where there is none.
    template <typename F>
    void read(size_t count, F put) {
        const size_t at = read_.load(std::memory_order_relaxed);
        const size_t have = written_.load(std::memory_order_acquire) - at;
        if (!playing_ && have >= cushion_) playing_ = true;
        const size_t take = playing_ ? std::min(have, count) : 0;
        for (size_t i = 0; i < take; ++i) put(i, ring_[(at + i) % ring_.size()]);
        for (size_t i = take; i < count; ++i) put(i, int16_t{0});
        if (take < count) playing_ = false;
        read_.store(at + take, std::memory_order_release);
    }

private:
    const size_t cushion_, limit_;
    std::vector<int16_t> ring_;
    std::atomic<size_t> written_{0}, read_{0};
    bool playing_ = false;  // the reader's thread only
};

}  // namespace rp
