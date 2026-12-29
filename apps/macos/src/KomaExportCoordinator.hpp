#pragma once
#import "KomaRenderController.hpp"

// Full-size photos share an engine only within the same export queue.
// A synchronous agent call can also run on that queue without re-entering it.
class KomaExportCoordinator {
public:
    KomaExportCoordinator();
    void submit(dispatch_block_t job);
    void drain();
    bool onQueue() const;
    bool runSync(bool (^job)());
    KomaEngineSession session;
    std::atomic<bool> batchCancelRequested{false};
    bool singleActive = false, batchActive = false; // UI thread
private:
    dispatch_queue_t queue;
};
