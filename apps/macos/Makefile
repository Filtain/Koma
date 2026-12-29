CXX      := clang++
PYTHON   ?= python3
CXXFLAGS := -O2 -std=c++17 -Wall -Wextra -Wno-unused-parameter

ROOT_DIR     := ../..
ENGINE_DIR   := $(ROOT_DIR)/engine
ENGINE_INC   := $(ENGINE_DIR)/include
ENGINE_DYLIB := $(ENGINE_DIR)/build/libchromafilm_metal.dylib
OPTICS_DIR   := $(ROOT_DIR)/core/optics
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

CPPFLAGS += -DKOMA_USE_METAL_CANVAS -DKOMA_USE_CORE_OPTICS -I$(ENGINE_INC) -I$(OPTICS_DIR) -I$(PLATFORM_DIR) -Isrc \
            -I$(ROOT_DIR)/core/color -I$(ROOT_DIR)/core/catalog -I$(ROOT_DIR)/core/raw -I$(ROOT_DIR)/core/grading \
            -I$(ROOT_DIR)/core/recipes -I$(ROOT_DIR)/core/edit -I$(ROOT_DIR)/core/tasks
APP_SRCS := $(wildcard src/*.mm)
OBJS := $(patsubst src/%.mm,$(BUILD_DIR)/obj/%.o,$(APP_SRCS)) $(BUILD_DIR)/obj/KomaMetalCanvas.o $(BUILD_DIR)/obj/koma_optics.o $(BUILD_DIR)/obj/koma_reference.o $(BUILD_DIR)/obj/koma_auto_grade.o $(BUILD_DIR)/obj/koma_raw_light.o \
        $(BUILD_DIR)/obj/koma_edit.o $(BUILD_DIR)/obj/koma_catalog_schema.o $(BUILD_DIR)/obj/koma_catalog_store.o $(BUILD_DIR)/obj/koma_library.o \
        $(BUILD_DIR)/obj/koma_catalog_files.o $(BUILD_DIR)/obj/koma_external.o $(BUILD_DIR)/obj/koma_xmp.o $(BUILD_DIR)/obj/pugixml.o
include $(ROOT_DIR)/mk/compile.mk

# The engine sub-make owns its dependency graph. Its library timestamp changes
# only after a real relink, including when invoked directly via make binary.
.PHONY: check-engine
$(ENGINE_DYLIB): check-engine
	$(MAKE) -C $(ENGINE_DIR) lib

$(APP_ICNS): scripts/make_icon.py | $(BUILD_DIR)
	"$(PYTHON)" scripts/make_icon.py "$(APP_ICNS)" --icon-bundle "$(APP_ICON)"

vpath %.mm src $(PLATFORM_DIR)
vpath %.cpp $(ROOT_DIR)/platform/desktop $(ROOT_DIR)/vendor/pugixml $(OPTICS_DIR) $(ROOT_DIR)/core/edit $(ROOT_DIR)/core/catalog $(ROOT_DIR)/core/grading $(ROOT_DIR)/core/raw
$(OBJ_DIR)/%.o: %.mm
	$(call COMPILE,-fobjc-arc)
$(OBJ_DIR)/%.o: %.cpp
	$(COMPILE)

$(BUILD_DIR)/Koma: LINK_FLAGS := -Wl,-rpath,@executable_path/../Frameworks $(FRAMEWORKS)
$(BUILD_DIR)/Koma: $(OBJS) $(ENGINE_DYLIB) force-precise
	$(LINK)

# Compile each header in isolation to catch hidden include-order dependencies.
PUBLIC_HEADERS := $(wildcard src/*.hpp src/*.h)
.PHONY: check-headers $(addprefix check-,$(PUBLIC_HEADERS))
check-headers: $(addprefix check-,$(PUBLIC_HEADERS))
$(addprefix check-,$(PUBLIC_HEADERS)): check-%: %
	@printf '#import "%s"\n' "$(notdir $<)" | $(CXX) $(CPPFLAGS) $(CXXFLAGS) -Wno-unused-function -fobjc-arc -x objective-c++ -fsyntax-only -
