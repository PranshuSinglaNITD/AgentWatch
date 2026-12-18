//A fixed-capacity circular buffer pre-allocated once per tracked process so steady-state telemetry incurs zero heap allocations.push() overwrites the oldest reading in $O(1)$ time.is_leak_trend() checks whether a process's RAM grew by at least min_growth_mb over the sliding window with at least 75% non-decreasing steps—filtering out normal garbage-collection spikes while catching genuine monotonic memory leaks.C++
#pragma once
#include "common.hpp"
class RingBuffer {
public:
    explicit RingBuffer(size_t capacity = 15)
        : data_(capacity, 0.0), capacity_(capacity), head_(0), count_(0) {}

    void push(double value) {
        if (capacity_ == 0) {
            return;
        }
        data_[head_] = value;
        head_ = (head_ + 1) % capacity_;
        if (count_ < capacity_) {
            ++count_;
        }
    }

    size_t size() const noexcept {
        return count_;
    }

    double at(size_t index) const {
        size_t start = (count_ == capacity_) ? head_ : 0;
        return data_[(start + index) % capacity_];
    }

    double oldest() const {
        return count_ == 0 ? 0.0 : at(0);
    }

    double newest() const {
        return count_ == 0 ? 0.0 : at(count_ - 1);
    }

    double average() const {
        if (count_ == 0) {
            return 0.0;
        }
        double sum = 0.0;
        for (size_t i = 0; i < count_; ++i) {
            sum += at(i);
        }
        return sum / static_cast<double>(count_);
    }

    bool is_leak_trend(double min_growth_mb) const {
        if (count_ < 8) {
            return false;
        }
        if (newest() - oldest() < min_growth_mb) {
            return false;
        }
        size_t non_decreasing = 0;
        for (size_t i = 1; i < count_; ++i) {
            if (at(i) >= at(i - 1) - 0.1) {
                ++non_decreasing;
            }
        }
        return non_decreasing * 4 >= (count_ - 1) * 3;
    }

private:
    vector<double> data_;
    size_t capacity_;
    size_t head_;
    size_t count_;
};