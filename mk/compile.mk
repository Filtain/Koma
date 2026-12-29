# Shared Clang rules for Apple targets. Keep paths relative (the checkout can
# contain spaces) and invalidate objects when the effective configuration changes.
OBJ_DIR := $(BUILD_DIR)/obj
export MACOSX_DEPLOYMENT_TARGET ?= 14.0
# Apple's Make 3.81 compares whole seconds. Files written in the same second
# (especially a config stamp, a small object and its executable) can look equal.
# Keep Make's normal checks, including -W and missing headers, and check the
# filesystem's finer timestamps only when Make thinks all real inputs are old.
.PHONY: force-precise
BUILD_INPUTS = $(filter-out force-precise,$^)
NEEDS_BUILD = $(if $(filter-out force-precise,$?),yes,$(shell find $(BUILD_INPUTS) -newer "$@" -print 2>/dev/null || echo stale))
COMPILE = $(if $(NEEDS_BUILD),$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(1) -MMD -MP -MF "$(@:.o=.d)" -MT "$@" -c "$<" -o "$@")
LINK = $(if $(NEEDS_BUILD),$(CXX) $(LDFLAGS) $(BUILD_INPUTS) $(LINK_FLAGS) -o "$@")

$(BUILD_DIR) $(OBJ_DIR):
	mkdir -p "$@"

# A forced comparison takes milliseconds. Avoid touching the dependency if
# nothing changed, even on external volumes with coarse timestamp granularity.
.PHONY: force-config
$(OBJ_DIR)/config: force-config | $(OBJ_DIR)
	@set -e; tmp="$@.$$$$"; \
	{ printf '%s\n' '$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS)' \
	    '$(MACOSX_DEPLOYMENT_TARGET) $(SDKROOT) $(DEVELOPER_DIR)'; \
	    $(CXX) --version; xcrun --sdk macosx --show-sdk-path; } > "$$tmp"; \
	if cmp -s "$$tmp" "$@"; then rm -f "$$tmp"; else mv "$$tmp" "$@"; fi

# An interrupted compile must not leave a usable object without its dependency graph.
.DELETE_ON_ERROR:
MISSING_DEPS := $(filter-out $(wildcard $(OBJS:.o=.d)),$(OBJS:.o=.d))
ifneq ($(strip $(MISSING_DEPS)),)
$(MISSING_DEPS:.d=.o): force-config
endif
$(OBJS): $(OBJ_DIR)/config $(firstword $(MAKEFILE_LIST)) $(lastword $(MAKEFILE_LIST)) force-precise | $(OBJ_DIR)
-include $(OBJS:.o=.d)
