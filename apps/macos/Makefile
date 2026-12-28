CXX      := clang++
PYTHON   ?= python3
CXXFLAGS := -O2 -std=c++17 -fobjc-arc -Wall -Wextra -Wno-unused-parameter

ROOT_DIR     := ../..
ENGINE_DIR   := $(ROOT_DIR)/engine
ENGINE_INC   := $(ENGINE_DIR)/include
ENGINE_DYLIB := $(ENGINE_DIR)/build/libchromafilm_metal.dylib
PLATFORM_DIR := $(ROOT_DIR)/platform/macos
BUILD_DIR := build
APP_ICNS := $(BUILD_DIR)/Koma.icns
APP_ICON := $(BUILD_DIR)/Koma.icon
APP_BUNDLE ?= $(abspath $(ROOT_DIR)/build/$(shell plutil -extract CFBundleName raw Info.plist).app)

FRAMEWORKS := -framework Cocoa \
              -framework WebKit -framework CoreVideo -framework Vision -framework CoreML -lz \
              -framework CoreImage \
              -framework CoreGraphics \
              -framework ImageIO \
              -framework UniformTypeIdentifiers \
              -framework Metal \
              -framework QuartzCore \
              -lsqlite3

.PHONY: all app verify binary
all app verify:
	PYTHON="$(PYTHON)" bash scripts/build.sh "$(APP_BUNDLE)"

binary: $(BUILD_DIR)/Koma $(APP_ICNS)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(ENGINE_DYLIB):
	$(MAKE) -C $(ENGINE_DIR) all

$(APP_ICNS): scripts/make_icon.py | $(BUILD_DIR)
	$(PYTHON) scripts/make_icon.py "$(APP_ICNS)" --icon-bundle "$(APP_ICON)"

$(BUILD_DIR)/Koma: src/ChromaFilmApp.mm src/KomaImageCodec.hpp src/KomaRenderPipeline.inc src/KomaAgentIntegration.inc src/KomaCatalogSession.inc src/KomaWebBridge.inc src/KomaExportService.inc src/KomaAgentSession.inc src/KomaVisualProof.hpp src/KomaEditorIPC.hpp src/KomaAgentMasks.hpp src/KomaAgent.hpp src/KomaAgentProtocol.hpp src/KomaAgentHttp.hpp src/KomaRaw.hpp src/KomaLensDB.hpp src/KomaExternalCatalog.hpp src/KomaLutExport.hpp src/KomaXmpSidecar.hpp src/KomaCatalog.hpp src/KomaPhoto.hpp src/KomaOutput.hpp src/KomaReferenceMatch.hpp src/KomaAutoGrade.hpp src/KomaBurstCluster.hpp src/KomaPresets.hpp src/KomaMasks.hpp src/KomaSelection.hpp src/KomaRaster.hpp src/KomaExport.hpp src/CFLibraryStore.mm src/CFLibraryStore.hpp src/CFFilmFrame.mm src/CFMount.mm src/CFFilmFrame.hpp $(PLATFORM_DIR)/KomaMetalCanvas.h $(PLATFORM_DIR)/KomaMetalCanvas.mm $(ENGINE_INC)/chromafilm_metal.h $(ENGINE_DYLIB) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -DKOMA_USE_METAL_CANVAS -I"$(ENGINE_INC)" -I"$(PLATFORM_DIR)" -Isrc \
		src/ChromaFilmApp.mm \
		src/CFLibraryStore.mm \
		src/CFFilmFrame.mm src/CFMount.mm \
		"$(PLATFORM_DIR)/KomaMetalCanvas.mm" \
		"$(ENGINE_DYLIB)" \
		-Wl,-rpath,@executable_path/../Frameworks \
		$(FRAMEWORKS) \
		-o "$(BUILD_DIR)/Koma"
