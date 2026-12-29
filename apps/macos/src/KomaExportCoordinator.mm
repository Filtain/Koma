#import "KomaExportCoordinator.hpp"

KomaExportCoordinator::KomaExportCoordinator() {
    queue = dispatch_queue_create("dev.koma.export", DISPATCH_QUEUE_SERIAL);
    dispatch_queue_set_specific(queue, this, this, nullptr);
}

bool KomaExportCoordinator::onQueue() const {
    return dispatch_get_specific(this) == this;
}

void KomaExportCoordinator::submit(dispatch_block_t job) {
    dispatch_async(queue, ^{
        @autoreleasepool { job(); }
        session.close(); // release full-resolution textures between UI jobs
    });
}

bool KomaExportCoordinator::runSync(bool (^job)()) {
    if (onQueue()) return job();
    __block bool ok = false;
    dispatch_sync(queue, ^{
        @autoreleasepool { ok = job(); }
        session.close(); // a long-lived agent should not pin the last full-resolution image
    });
    return ok;
}

void KomaExportCoordinator::drain() {
    batchCancelRequested.store(true);
    if (onQueue()) session.close();
    else dispatch_sync(queue, ^{ session.close(); });
}
