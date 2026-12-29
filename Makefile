# Koma — 4-Platform Monorepo Developer Makefile
PYTHON ?= python3
APP_OUT ?= build/release/Koma.app
ZIP_OUT ?= build/release/Koma-dev.zip
CMAKE_BUILD_DIR ?= build/cmake-core

.PHONY: help core-test js-check gen verify-generated macos-dev macos-color-test macos-app macos-test macos-pack clean

help:
	@echo "Koma 4-Platform Monorepo Targets:"
	@echo "  make gen         Generate color transforms and film catalogs from JSON"
	@echo "  make verify-generated  Fail if a generated file has drifted"
	@echo "  make macos-dev   Incrementally compile the app, engine and RAW helper"
	@echo "  make macos-color-test  Check built-in output transforms and v8/v9 film charts on Metal"
	@echo "  make core-test   Build & run cross-platform CMake CTest suite (core + platform)"
	@echo "  make js-check    Syntax-check shared Desktop Studio Web UI (ui/studio-web/*.js)"
	@echo "  make macos-app   Build & ad-hoc codesign macOS Koma.app (APP_OUT=$(APP_OUT))"
	@echo "  make macos-test  Run macOS offline smoke + agent + v1.3 workflow tests against APP_OUT"
	@echo "  make macos-pack  Package signed macOS ZIP kit (ZIP_OUT=$(ZIP_OUT))"
	@echo "  make clean       Remove local intermediate CMake/engine/macos object builds"

gen:
	"$(PYTHON)" -B scripts/gen_color_constants.py
	"$(PYTHON)" -B scripts/gen_film_catalog.py

verify-generated:
	"$(PYTHON)" -B scripts/gen_color_constants.py --check
	"$(PYTHON)" -B scripts/gen_film_catalog.py --check

core-test: verify-generated
	cmake -S . -B "$(CMAKE_BUILD_DIR)"
	cmake --build "$(CMAKE_BUILD_DIR)" --parallel
	ctest --test-dir "$(CMAKE_BUILD_DIR)" --output-on-failure

js-check:
	@for f in ui/studio-web/*.js; do node --check "$$f" || exit 1; done
	@node tests/core/test_desktop_bridge.js
	@echo "All ui/studio-web/*.js syntax checks passed."

macos-dev: verify-generated
	$(MAKE) -C engine all
	+bash core/raw/build.sh
	$(MAKE) -C apps/macos binary PYTHON="$(PYTHON)"

macos-color-test: core-test
	$(MAKE) -C engine film-probe
	engine/build/film-probe engine/shaders/metal/chromafilm_kernels.metal assets/recipes/v1 --check-grade
	"$(PYTHON)" -B tests/core/gpu_parity.py "$(CMAKE_BUILD_DIR)/output_reference" --metal "$(CMAKE_BUILD_DIR)/output_metal"
	"$(PYTHON)" -B tests/core/film_chart.py engine/build/film-probe --version 8
	"$(PYTHON)" -B tests/core/film_chart.py engine/build/film-probe --version 9
	"$(PYTHON)" -B tests/core/spectra_replay.py engine/build/film-probe

macos-app:
	PYTHON="$(PYTHON)" bash apps/macos/scripts/build.sh "$(APP_OUT)"

macos-test:
	bash tests/macos/Check-Koma.command "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/p7.py "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/catalog_replay.py "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/catalog_recovery.py "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/color_management.py "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/agent.py "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/v13_pro_workflow.py "$(APP_OUT)"

macos-pack:
	bash apps/macos/scripts/pack_test_mac.sh "$(APP_OUT)" "$(ZIP_OUT)"

clean:
	rm -rf "$(CMAKE_BUILD_DIR)" engine/build apps/macos/build
