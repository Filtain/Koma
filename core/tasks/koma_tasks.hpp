#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace koma::tasks {

// The UI is the single issuer. Background work checks before decoding and
// again before publishing. Independent stages may depend on earlier results.
class Generation {
    std::atomic<uint64_t> serial_{0};
public:
    uint64_t issue() noexcept { return ++serial_; }
    uint64_t current() const noexcept { return serial_.load(); }
    bool accepts(uint64_t ticket) const noexcept { return ticket == current(); }
    void cancel() noexcept { issue(); }
};

struct RenderTasks {
    Generation load, develop, darkroom, grade, frame, selection;

    uint64_t loadPhoto() noexcept {
        auto ticket = load.issue();
        develop.cancel();
        darkroom.cancel();
        grade.cancel();
        frame.cancel();
        selection.cancel();
        return ticket;
    }
};

// One worker per mutable renderer. Waiting previews with the same stream may
// be coalesced. Exports and catalog operations always keep FIFO ordering.
class SerialQueue {
public:
    using Job = std::function<void()>;
    using Failure = std::function<void(std::exception_ptr)>;
    explicit SerialQueue(Failure failure);
    ~SerialQueue();
    SerialQueue(const SerialQueue&) = delete;
    SerialQueue& operator=(const SerialQueue&) = delete;

    bool push(Job job, const Generation* supersedable = nullptr);
    void close(); // Owning thread drains accepted work before releasing resources.

private:
    struct Item { Job run; const Generation* stream; };
    void work();
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Item> jobs_;
    bool closing_ = false;
    Failure failure_;
    std::thread worker_;
};

} // namespace koma::tasks
