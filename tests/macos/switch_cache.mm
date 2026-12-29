// Link against the macOS preview controller and the Metal engine.
#import "KomaRenderController.hpp"
#include <cassert>

int main() {
    @autoreleasepool {
        KomaRenderController render;
        auto store = [&](int index, NSUInteger length) {
            auto preview = std::make_shared<DecodedPreviewEntry>();
            preview->photoId = std::to_string(index);
            preview->path = "source";
            preview->width = 1600;
            preview->height = 900;
            preview->size = 123;
            preview->mtime = 42;
            render.storePreview(preview);
            render.storeFrame(preview->photoId + "|edit", *preview,
                              [NSMutableData dataWithLength:length], nil, {});
        };
        auto hit = [&](int index) {
            DecodedPreviewEntry stamp;
            auto id = std::to_string(index);
            if (!render.cachedDimensions(id, stamp)) return false;
            assert(stamp.width == 1600 && stamp.height == 900);
            auto lookup = [&](const std::string& edit) {
                return render.lookupFrame(id + edit, stamp, nullptr, nullptr, nullptr);
            };
            assert(!lookup("|different"));
            assert(lookup("|edit"));
            ++stamp.mtime;
            assert(!lookup("|edit"));
            return true;
        };
        for (int i = 0; i < 4; ++i) store(i, 512 * 1024);
        render.memoryPressure(DISPATCH_MEMORYPRESSURE_WARN);
        assert(!render.cachedPreview("0") && render.cachedPreview("3"));
        for (int i = 0; i < 4; ++i) assert(hit(i));
        store(4, 7 * 1024 * 1024);
        assert(!hit(0) && hit(3) && hit(4));
        render.memoryPressure(DISPATCH_MEMORYPRESSURE_CRITICAL);
        assert(!hit(4) && !render.cachedPreview("4"));
        store(5, 1024);
        assert(!hit(5));
        render.memoryPressure(DISPATCH_MEMORYPRESSURE_NORMAL);
        store(6, 1024);
        assert(hit(6));
    }
}
