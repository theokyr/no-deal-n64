TARGET := no-deal

all: $(TARGET).z64
.PHONY: all

# Goals that build nothing for the N64 and therefore need no toolchain, so that
# `make test` works on a machine that only has a host compiler.
GOALS := $(if $(MAKECMDGOALS),$(MAKECMDGOALS),all)
HOST_ONLY_GOALS := test clean
ifeq ($(filter-out $(HOST_ONLY_GOALS),$(GOALS)),)
N64_REQUIRED := 0
else
N64_REQUIRED := 1
endif

ifeq ($(N64_REQUIRED),1)
# --- Toolchain discovery ----------------------------------------------------
# libdragon lives at $(N64_INST). Honour it if already exported (this is what
# `libdragon make` does inside its container), otherwise look in the usual
# places so a plain `make` works with no environment setup.
ifeq ($(strip $(N64_INST)),)
N64_INST_SEARCH := \
	$(HOME)/.local/n64_inst \
	$(HOME)/n64_inst \
	/opt/libdragon \
	/opt/n64_inst \
	/usr/local/n64_inst \
	/n64_toolchain
N64_INST := $(firstword $(foreach d,$(N64_INST_SEARCH),$(if $(wildcard $(d)/include/n64.mk),$(d))))
endif

ifeq ($(strip $(N64_INST)),)
$(info No libdragon installation found. Looked for include/n64.mk under:)
$(foreach d,$(N64_INST_SEARCH),$(info   $(d)))
$(info Install libdragon (see README.md) or set N64_INST to its prefix, e.g.)
$(info   make N64_INST=/path/to/n64_inst)
$(error N64_INST is not set and no toolchain could be discovered)
endif

ifeq ($(wildcard $(N64_INST)/include/n64.mk),)
$(error N64_INST is set to "$(N64_INST)" but $(N64_INST)/include/n64.mk does not exist)
endif

# Exported so any tool or recursive make we invoke sees the same toolchain.
export N64_INST

include $(N64_INST)/include/n64.mk
endif # N64_REQUIRED

SRC_DIR := src
BUILD_DIR := build

# Find all source files recursively
SRC := $(shell find $(SRC_DIR) -name "*.c")
# Create list of object files
OBJS := $(SRC:$(SRC_DIR)/%.c=$(BUILD_DIR)/%.o)

# Create directories for object files
OBJDIRS := $(sort $(dir $(OBJS)))
$(shell mkdir -p $(OBJDIRS))

# Filesystem (DFS) contents, generated from assets/
ASSETS_DIR := assets
FS_DIR := filesystem

FS_SPRITES := $(patsubst $(ASSETS_DIR)/%.png,$(FS_DIR)/%.sprite,$(wildcard $(ASSETS_DIR)/*.png))
FS_FONTS := $(FS_DIR)/font.font64
FS_FILES := $(FS_SPRITES) $(FS_FONTS)

$(FS_DIR)/%.sprite: $(ASSETS_DIR)/%.png
	@mkdir -p $(dir $@)
	@echo "    [SPRITE] $@"
	$(N64_MKSPRITE) --format AUTO -o $(FS_DIR) "$<"

$(FS_DIR)/font.font64: $(ASSETS_DIR)/Pacifico-Regular.ttf
	@mkdir -p $(dir $@)
	@echo "    [FONT] $@"
	$(N64_MKFONT) --size 16 -o $(FS_DIR) "$<"
	@mv $(FS_DIR)/Pacifico-Regular.font64 $@

# ROM settings
$(TARGET).z64: N64_ROM_TITLE="No Deal"
$(TARGET).z64: N64_ROM_REGIONFREE=true

# Link object files first to create the ELF
$(TARGET).elf: $(OBJS)

# Create the DFS filesystem
$(BUILD_DIR)/$(TARGET).dfs: $(FS_FILES)
	@echo "    [FILESYSTEM] $@"
	$(N64_MKDFS) $@ $(FS_DIR)

# Make ROM depend on filesystem
$(TARGET).z64: $(BUILD_DIR)/$(TARGET).dfs

# Explicit pattern rule for object files
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	@echo "    [CC] $<"
	$(CC) -c $(CFLAGS) -o $@ $<

# --- Host tests -------------------------------------------------------------
# src/logic/ is platform-independent C, so the rules can be tested with the host
# compiler instead of an emulator. Needs no N64 toolchain.
HOST_CC ?= cc
HOST_CFLAGS ?= -std=c11 -Wall -Wextra -O1 -g
HOST_BUILD_DIR := build/host
TEST_BIN := $(HOST_BUILD_DIR)/run_tests
TEST_SRC := tests/test_nodeal.c src/logic/nodeal.c src/ui/money.c src/ui/grid.c

$(TEST_BIN): $(TEST_SRC) $(wildcard src/logic/*.h src/ui/*.h)
	@mkdir -p $(HOST_BUILD_DIR)
	@echo "    [HOSTCC] $@"
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $(TEST_SRC) -lm

test: $(TEST_BIN)
	@$(TEST_BIN)
.PHONY: test

# Clean up build products
clean:
	rm -rf $(BUILD_DIR)/* $(FS_DIR) *.z64 *.elf filesystem.dat
.PHONY: clean

# Include dependency files if they exist
-include $(wildcard $(BUILD_DIR)/*.d)

