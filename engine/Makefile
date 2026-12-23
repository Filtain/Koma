CXX      := clang++
CXXFLAGS := -O2 -std=c++17 -fobjc-arc -Wall -Wextra -Wno-unused-parameter -Iinclude
FRAMEWORKS := -framework Foundation -framework Metal -framework CoreImage -framework CoreGraphics -framework ImageIO -framework UniformTypeIdentifiers -lz

BUILD_DIR := build
DYLIB     := $(BUILD_DIR)/libchromafilm_metal.dylib
CLI       := $(BUILD_DIR)/chromafilm-cli

LIB_SRCS  := src/cf_recipe.mm src/cf_metal_engine.mm

.PHONY: all clean

all: $(DYLIB) $(CLI)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(DYLIB): $(LIB_SRCS) include/chromafilm_metal.h src/cf_recipe.hpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -dynamiclib -install_name @rpath/libchromafilm_metal.dylib $(LIB_SRCS) $(FRAMEWORKS) -o $@

$(CLI): src/cf_cli.mm $(DYLIB) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) src/cf_cli.mm $(DYLIB) -Wl,-rpath,@executable_path $(FRAMEWORKS) -o $@

clean:
	rm -rf $(BUILD_DIR)
