# Koma — 4-Platform Monorepo Developer Makefile
PYTHON ?= python3
APP_OUT ?= build/release/Koma.app
ZIP_OUT ?= build/release/Koma-dev.zip
CMAKE_BUILD_DIR ?= build/cmake-core

.PHONY: help core-test js-check macos-app macos-test macos-pack clean

help:
	@echo "Koma 4-Platform Monorepo Targets:"
	@echo "  make core-test   Build & run cross-platform CMake CTest suite (core + platform)"
	@echo "  make js-check    Syntax-check shared Desktop Studio Web UI (ui/studio-web/*.js)"
	@echo "  make macos-app   Build & ad-hoc codesign macOS Koma.app (APP_OUT=$(APP_OUT))"
	@echo "  make macos-test  Run macOS offline smoke + agent + v1.3 workflow tests against APP_OUT"
	@echo "  make macos-pack  Package signed macOS ZIP kit (ZIP_OUT=$(ZIP_OUT))"
	@echo "  make clean       Remove local intermediate CMake/engine/macos object builds"

core-test:
	cmake -S . -B "$(CMAKE_BUILD_DIR)"
	cmake --build "$(CMAKE_BUILD_DIR)" --parallel
	ctest --test-dir "$(CMAKE_BUILD_DIR)" --output-on-failure

js-check:
	@for f in ui/studio-web/*.js; do node --check "$$f" || exit 1; done
	@echo "All ui/studio-web/*.js syntax checks passed."

macos-app:
	PYTHON="$(PYTHON)" bash apps/macos/scripts/build.sh "$(APP_OUT)"

macos-test:
	bash tests/macos/Check-Koma.command "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/p7.py "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/agent.py "$(APP_OUT)"
	"$(PYTHON)" -B tests/macos/v13_pro_workflow.py "$(APP_OUT)"

macos-pack:
	bash apps/macos/scripts/pack_test_mac.sh "$(APP_OUT)" "$(ZIP_OUT)"

clean:
	rm -rf "$(CMAKE_BUILD_DIR)" engine/build apps/macos/build
