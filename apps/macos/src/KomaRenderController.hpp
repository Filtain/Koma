#pragma once
#include "../../../core/recipes/koma_defaults.gen.hpp"
#import "KomaPreview.hpp"
#import "KomaDevelopOptions.hpp"
#import "KomaMasks.hpp"
#ifdef KOMA_USE_METAL_CANVAS
#import <Metal/Metal.h>
#endif
#include <atomic>
#include "koma_tasks.hpp"
#include <future>
#include <functional>
#include <list>
#include <memory>
#include <unordered_map>

// Each session has a single writer. Export and preview must never share the
// mutable negative, grading, or recipe caches in a CFEngineRef.
class KomaEngineSession {
public:
    KomaEngineSession() = default;
    KomaEngineSession(const KomaEngineSession&) = delete;
    KomaEngineSession& operator=(const KomaEngineSession&) = delete;
    ~KomaEngineSession();
    bool open(NSString* resourceRoot, char* error, size_t capacity);
    void close();
    CFEngineRef engine = nullptr;
    std::string loadedRecipeId;
};

class KomaRenderController final : public KomaEngineSession {
public:
    KomaRenderController();

    dispatch_queue_t gpuQueue;
    dispatch_queue_t decodeQueue;
    dispatch_semaphore_t decodeSem;
    dispatch_queue_t selectionQueue;
    koma::tasks::RenderTasks tasks;
    std::atomic<unsigned long> pressure{0};
    std::atomic<int> softProofAtomic{CF_SOFT_PROOF_NONE};
    std::atomic<uint64_t> frameSeq{0};
    std::atomic<double> lastSelection{0};

    // Owned by the preview queue (or the single headless session thread).
    std::shared_ptr<DecodedPreviewEntry> activePreview;
    uint32_t prevW = 0, prevH = 0;
    int isRaw = 0, renderVersion = CF_RENDER_VERSION;
    bool jpegDisabled = false, variantCompareActive = false;
    std::string gpuNegativePhotoId, gpuDarkroomPhotoId;
    std::string activeRecipeId = koma::recipes::defaultRecipe;
    KomaDevelopOptions lastDevOpt{};
    CFDarkroomOptions lastDarkOpt{};
    KomaGradeOptions lastGrading{};
    CFFilmFrameOptions lastFrameOpt{};
    NSString* currentCapturedAt = @"";
    NSDictionary* currentMetadata = nil;
#ifdef KOMA_USE_METAL_CANVAS
    std::atomic<bool> compareRequested{false};
    std::string canvasComparePhotoId, canvasCompareGeomKey;
#endif

    using Preview = std::shared_ptr<DecodedPreviewEntry>;
    Preview cachedPreview(const std::string& id);
    void storePreview(Preview entry);
    bool cachedDimensions(const std::string& id, DecodedPreviewEntry& source);
    bool lookupFrame(const std::string& key, const DecodedPreviewEntry& source, NSData* __strong* jpg, NSDictionary* __strong* hist, CFFrameInset* inset);
    void storeFrame(const std::string& key, const DecodedPreviewEntry& source, NSData* jpg, NSDictionary* hist, const CFFrameInset& inset);
    NSData* mostRecentFrame(const std::string& prefix);
    void invalidateFrames();
    void invalidateAll();
    void memoryPressure(unsigned long event);
    Preview acquire(const std::string& key, const std::function<Preview()>& decode);
private:
    void trimCachesLocked();
    std::mutex cacheMutex;
    std::list<Preview> previews;
    std::list<RenderedFrameEntry> frames;
    std::unordered_map<std::string, std::shared_future<Preview>> decodes;
};
