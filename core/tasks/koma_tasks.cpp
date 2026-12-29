#include "koma_tasks.hpp"
#include <algorithm>
#include <stdexcept>

namespace koma::tasks {

SerialQueue::SerialQueue(Failure failure) : failure_(std::move(failure)) {
    if (!failure_) throw std::invalid_argument("A task failure handler is required");
    worker_ = std::thread([this] { work(); });
}
SerialQueue::~SerialQueue() { close(); }

bool SerialQueue::push(Job job, const Generation* stream) {
    if (!job) return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closing_) return false;
        if (stream) {
            auto older = [stream](const Item& i){ return stream == i.stream; };
            jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), older), jobs_.end());
        }
        jobs_.push_back({std::move(job), stream});
    }
    ready_.notify_one();
    return true;
}

void SerialQueue::close() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closing_ = true;
    }
    ready_.notify_one();
    if (worker_.joinable()) worker_.join();
}

void SerialQueue::work() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock,[&] { return closing_ || !jobs_.empty(); });
            if (jobs_.empty()) return;
            job = std::move(jobs_.front().run);
            jobs_.pop_front();
        }
        try { job(); }
        catch (...) { failure_(std::current_exception()); }
    }
}

} // namespace koma::tasks
