CXX := clang++
CXXFLAGS := -O2 -std=c++17 -Wall -Wextra -Wno-unused-parameter
CPPFLAGS += -Iinclude -Irecipes -I../core/color
FRAMEWORKS := -framework Foundation -framework Metal -framework CoreImage -framework CoreGraphics -framework ImageIO -framework UniformTypeIdentifiers -lz

BUILD_DIR := build
DYLIB := $(BUILD_DIR)/libchromafilm_metal.dylib
CLI := $(BUILD_DIR)/chromafilm-cli
LIB_OBJS := $(addprefix $(BUILD_DIR)/obj/,cf_recipe_loader.o cf_meter.o koma_tiles.o cf_metal_engine.o koma_color_space.o koma_measurement.o)
CLI_OBJ := $(BUILD_DIR)/obj/cf_cli.o
PROBE := $(BUILD_DIR)/film-probe
PROBE_OBJ := $(BUILD_DIR)/obj/film_probe.o
OBJS := $(LIB_OBJS) $(CLI_OBJ) $(PROBE_OBJ)

.PHONY: all lib film-probe metallib clean
all: $(DYLIB) $(CLI)
lib: $(DYLIB)
film-probe: $(PROBE)
metallib: $(BUILD_DIR)/chromafilm_kernels.metallib

include ../mk/compile.mk
vpath %.mm recipes backends/metal cli
$(OBJ_DIR)/%.o: %.mm
	$(call COMPILE,-fobjc-arc)
$(OBJ_DIR)/koma_tiles.o: render/koma_tiles.cpp
	$(COMPILE)
$(OBJ_DIR)/cf_meter.o: recipes/cf_meter.cpp
	$(COMPILE)
$(OBJ_DIR)/cf_recipe_loader.o: recipes/cf_recipe.cpp
	$(COMPILE)
$(OBJ_DIR)/%.o: ../core/color/%.cpp
	$(COMPILE)

$(PROBE_OBJ): ../tests/macos/film_probe.cpp
	$(COMPILE)

$(PROBE): LINK_FLAGS := -Wl,-rpath,@executable_path
$(PROBE): $(PROBE_OBJ) $(DYLIB) force-precise
	$(LINK)

# A source-only runtime path remains available on Command Line Tools hosts.
$(BUILD_DIR)/chromafilm_kernels.metallib: shaders/metal/chromafilm_kernels.metal $(OBJ_DIR)/config Makefile force-precise
	$(if $(NEEDS_BUILD),xcrun -sdk macosx metal -c -O2 -ffast-math -mmacosx-version-min=$(MACOSX_DEPLOYMENT_TARGET) "$<" -o "$(BUILD_DIR)/chromafilm_kernels.air" && \
	  xcrun -sdk macosx metallib "$(BUILD_DIR)/chromafilm_kernels.air" -o "$@")

$(DYLIB): LINK_FLAGS := -dynamiclib -install_name @rpath/libchromafilm_metal.dylib $(FRAMEWORKS)
$(DYLIB): $(LIB_OBJS) force-precise
	$(LINK)

$(CLI): LINK_FLAGS := -Wl,-rpath,@executable_path $(FRAMEWORKS)
$(CLI): $(CLI_OBJ) $(DYLIB) force-precise
	$(LINK)

clean:
	rm -rf $(BUILD_DIR)
