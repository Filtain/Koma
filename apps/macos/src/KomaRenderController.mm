#import "KomaRenderController.hpp"
#include <algorithm>

KomaEngineSession::~KomaEngineSession() { close(); }

bool KomaEngineSession::open(NSString* root, char* error, size_t capacity) {
    if (engine) return true;
    NSString* shader = [root stringByAppendingPathComponent:@"shaders/chromafilm_kernels.metal"];
    NSString* recipes = [root stringByAppendingPathComponent:@"recipes/v1"];
    engine = cf_engine_create(shader.UTF8String, recipes.UTF8String, error, capacity);
    return engine != nullptr;
}

void KomaEngineSession::close() {
    if (engine) cf_engine_destroy(engine);
    engine = nullptr;
    loadedRecipeId.clear();
}

KomaRenderController::KomaRenderController() {
    gpuQueue = dispatch_queue_create("dev.koma.preview.gpu", DISPATCH_QUEUE_SERIAL);
    decodeQueue = dispatch_queue_create("dev.koma.preview.decode", DISPATCH_QUEUE_CONCURRENT);
    selectionQueue = dispatch_queue_create("dev.koma.selection", DISPATCH_QUEUE_SERIAL);
    decodeSem = dispatch_semaphore_create(std::clamp<long>(NSProcessInfo.processInfo.activeProcessorCount / 2, 2, 4));
    lastDevOpt.format_width_mm = 36.f;
    lastDevOpt.crop_fraction = 1.f;
    lastDevOpt.enable_grain = 1;
    lastDevOpt.seed = 202;
    cf_grading_init_default(&lastGrading);
}

void KomaRenderController::memoryPressure(unsigned long event) {
    pressure = event & (DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL);
    std::lock_guard<std::mutex> lock(cacheMutex);
    trimCachesLocked();
}

// Linear RGBA and compressed frames have very different costs. Keep a small
// back/forward window even on a warning, but release all caches on critical.
void KomaRenderController::trimCachesLocked() {
    const auto level = pressure.load();
    if (level & DISPATCH_MEMORYPRESSURE_CRITICAL) {
        previews.clear();
        frames.clear();
        return;
    }
    const size_t previewBudget = (level ? 64u : 192u) << 20;
    const size_t frameBudget = (level ? 8u : 48u) << 20;
    size_t count = 0, bytes = 0;
    for (auto it = previews.begin(); it != previews.end(); ++it) {
        bytes += (*it)->linearRgba.capacity() * sizeof(float);
        if (++count > (level ? 2u : 6u) || bytes > previewBudget) {
            previews.erase(it, previews.end());
            break;
        }
    }
    count = bytes = 0;
    for (auto it = frames.begin(); it != frames.end(); ++it) {
        bytes += it->frameJpeg.length;
        if (++count > (level ? 12u : 32u) || bytes > frameBudget) {
            frames.erase(it, frames.end());
            break;
        }
    }
}

void KomaRenderController::invalidateAll() {
    std::lock_guard<std::mutex> lock(cacheMutex);
    previews.clear();
    frames.clear();
}

KomaRenderController::Preview KomaRenderController::cachedPreview(const std::string& id) {
    std::lock_guard<std::mutex> lock(cacheMutex);
    for (auto it = previews.begin(); it != previews.end(); ++it) {
        if ((*it)->photoId != id) continue;
        previews.splice(previews.begin(), previews, it);
        return previews.front();
    }
    return nullptr;
}

void KomaRenderController::storePreview(Preview entry) {
    if (!entry) return;
    std::lock_guard<std::mutex> lock(cacheMutex);
    previews.remove_if([&](const auto& item) { return item->photoId == entry->photoId; });
    previews.push_front(std::move(entry));
    trimCachesLocked();
}

bool KomaRenderController::cachedDimensions(const std::string& id, DecodedPreviewEntry& source) {
    const auto prefix = id + "|";
    std::lock_guard<std::mutex> lock(cacheMutex);
    for (const auto& frame : frames) {
        if (frame.cacheKey.compare(0, prefix.size(), prefix) || std::max(frame.width, frame.height) > 1600) continue;
        source.path = frame.path;
        source.size = frame.size;
        source.mtime = frame.mtime;
        source.width = frame.width;
        source.height = frame.height;
        return true;
    }
    return false;
}

bool KomaRenderController::lookupFrame(const std::string& key, const DecodedPreviewEntry& source, NSData* __strong* jpg,
                                      NSDictionary* __strong* hist, CFFrameInset* inset) {
    std::lock_guard<std::mutex> lock(cacheMutex);
    for (auto it = frames.begin(); it != frames.end(); ++it) {
        if (it->cacheKey != key || it->path != source.path ||
            it->size != source.size || it->mtime != source.mtime) continue;
        frames.splice(frames.begin(), frames, it);
        if (jpg) *jpg = it->frameJpeg;
        if (hist) *hist = it->histogram;
        if (inset) *inset = it->inset;
        return true;
    }
    return false;
}

void KomaRenderController::storeFrame(const std::string& key, const DecodedPreviewEntry& source, NSData* jpg, NSDictionary* hist,
                                     const CFFrameInset& inset) {
    if (!jpg || key.empty()) return;
    std::lock_guard<std::mutex> lock(cacheMutex);
    frames.remove_if([&](const auto& item) { return item.cacheKey == key; });
    frames.push_front({key, jpg, hist, inset, source.path, source.size, source.mtime, source.width, source.height});
    trimCachesLocked();
}

NSData* KomaRenderController::mostRecentFrame(const std::string& prefix) {
    std::lock_guard<std::mutex> lock(cacheMutex);
    for (const auto& frame : frames) {
        if (!frame.cacheKey.compare(0, prefix.size(), prefix) && frame.frameJpeg.length) return frame.frameJpeg;
    }
    return nil;
}

void KomaRenderController::invalidateFrames() {
    std::lock_guard<std::mutex> lock(cacheMutex);
    frames.clear();
}

// Waiters join a decode without taking a slot or holding the cache mutex.
KomaRenderController::Preview KomaRenderController::acquire(
    const std::string& key, const std::function<Preview()>& decode) {
    std::shared_future<Preview> pending;
    std::promise<Preview> promise;
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        auto it = decodes.find(key);
        if (it != decodes.end()) pending = it->second;
        else decodes.emplace(key, promise.get_future().share());
    }
    if (pending.valid()) return pending.get();
    Preview result;
    dispatch_semaphore_wait(decodeSem, DISPATCH_TIME_FOREVER);
    try {
        @autoreleasepool { result = decode(); }
    } catch (...) {
        result.reset();
    }
    dispatch_semaphore_signal(decodeSem);
    promise.set_value(result);
    std::lock_guard<std::mutex> lock(cacheMutex);
    decodes.erase(key);
    return result;
}
