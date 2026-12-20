#pragma once
// Progress of work on a worker thread (installing an engine, fetching releases, cloning a project), read by the UI.
#include <atomic>
#include <mutex>
#include <string>

namespace hub {

class JobStatus {
public:
    void set(const std::string& stage, float fraction = -1.0f) {
        std::lock_guard lock(mutex_);
        stage_ = stage;
        fraction_ = fraction;
    }
    void setFraction(float fraction) {
        std::lock_guard lock(mutex_);
        fraction_ = fraction;
    }
    std::string stage() const {
        std::lock_guard lock(mutex_);
        return stage_;
    }
    float fraction() const {  // -1: unknown (an indeterminate bar)
        std::lock_guard lock(mutex_);
        return fraction_;
    }
    std::atomic<bool> cancel{false};

private:
    mutable std::mutex mutex_;
    std::string stage_;
    float fraction_ = -1.0f;
};

}  // namespace hub
