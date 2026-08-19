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

# Tiny3D provides the 3D renderer and the gltf -> .t3dm model converter. It is
# a separate library that installs alongside libdragon; see README.md.
ifeq ($(wildcard $(N64_INST)/include/t3d.mk),)
$(info Tiny3D was not found at $(N64_INST)/include/t3d.mk.)
$(info Install it (see README.md) -- the 3D scenes need it.)
$(error Tiny3D is required)
endif
include $(N64_INST)/include/t3d.mk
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

MODELS_DIR := $(ASSETS_DIR)/models

FS_SPRITES := $(patsubst $(ASSETS_DIR)/%.png,$(FS_DIR)/%.sprite,$(wildcard $(ASSETS_DIR)/*.png))
# Model textures are converted separately: they are sampled by the 3D renderer,
# where a 64x64 CI4 sprite costs 2 KB of the RDP's 4 KB of texture memory. AUTO
# would pick RGBA16 and not fit.
FS_MODEL_TEXTURES := $(patsubst $(MODELS_DIR)/%.png,$(FS_DIR)/%.sprite,$(wildcard $(MODELS_DIR)/*.png))
FS_MODELS := $(patsubst $(MODELS_DIR)/%.glb,$(FS_DIR)/%.t3dm,$(wildcard $(MODELS_DIR)/*.glb))
FS_FONTS := $(FS_DIR)/display.font64 $(FS_DIR)/ui.font64 $(FS_DIR)/small.font64
FS_FILES := $(FS_SPRITES) $(FS_MODEL_TEXTURES) $(FS_MODELS) $(FS_FONTS)

$(FS_DIR)/%.sprite: $(ASSETS_DIR)/%.png
	@mkdir -p $(dir $@)
	@echo "    [SPRITE] $@"
	$(N64_MKSPRITE) --format AUTO -o $(FS_DIR) "$<"

$(FS_DIR)/%.sprite: $(MODELS_DIR)/%.png
	@mkdir -p $(dir $@)
	@echo "    [SPRITE] $@"
	$(N64_MKSPRITE) --format CI4 -D NONE -o $(FS_DIR) "$<"

# --asset-path tells the converter which directory prefix to rewrite into
# "rom:/". Our DFS is flat, so it has to be the models directory itself:
# assets/models/case.png then becomes rom:/case.sprite, which is exactly where
# the sprite rule above puts it.
#
# Models are NOT converted with --ignore-materials any more. That flag writes a
# zeroed material, which silently costs both the RSP draw flags and every UV
# (see AGENTS.md); materials now carry Fast64-compatible data written by
# tools/blender_f3d.py, and the converter sets up tiles and combiners itself.
#
# A model with animation also produces <name>.<n>.sdata beside the .t3dm, which
# Tiny3D streams from ROM at playback time. It lands in $(FS_DIR) and mkdfs
# picks it up with everything else; it must not be passed through mkasset,
# because it is read by seeking rather than in one go.
$(FS_DIR)/%.t3dm: $(MODELS_DIR)/%.glb
	@mkdir -p $(dir $@)
	@echo "    [T3D-MODEL] $@"
	$(T3D_GLTF_TO_3D) --asset-path=$(MODELS_DIR)/ "$<" $@
	$(N64_BINDIR)/mkasset -c 2 -o $(FS_DIR) $@

# Three fonts, each converted at the size it was drawn for.
#
# The two Pixel Operator faces are raster fonts authored on a pixel grid, so
# they are converted --monochrome at their native size (16 and 8): antialiasing
# a font that has no curves only produces grey fringes, and at 8 pixels that is
# the difference between a readable prize ladder and a smear. Anton is an
# outline face used only for headings, where a 1px outline is what keeps it
# legible against a lit 3D set.
#
# mkfont names its output after the input file, hence the renames -- the code
# loads rom://display.font64 and friends.
$(FS_DIR)/display.font64: $(ASSETS_DIR)/Anton-Regular.ttf
	@mkdir -p $(dir $@)
	@echo "    [FONT] $@"
	$(N64_MKFONT) --size 28 --outline 1 --display 320x240 -o $(FS_DIR) "$<"
	@mv $(FS_DIR)/Anton-Regular.font64 $@

$(FS_DIR)/ui.font64: $(ASSETS_DIR)/PixelOperator-Bold.ttf
	@mkdir -p $(dir $@)
	@echo "    [FONT] $@"
	$(N64_MKFONT) --size 16 --monochrome -o $(FS_DIR) "$<"
	@mv $(FS_DIR)/PixelOperator-Bold.font64 $@

$(FS_DIR)/small.font64: $(ASSETS_DIR)/PixelOperator8.ttf
	@mkdir -p $(dir $@)
	@echo "    [FONT] $@"
	$(N64_MKFONT) --size 8 --monochrome -o $(FS_DIR) "$<"
	@mv $(FS_DIR)/PixelOperator8.font64 $@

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

# --- Art pipeline -----------------------------------------------------------
# Three stages, each independently runnable, in increasing order of how much
# hand work they throw away. A plain `make` runs none of them: the .glb and
# .png files are committed, so building the ROM needs neither Blender nor
# Python. See docs/authoring.md.
#
#   make models     .blend -> .glb        after editing art          (safe)
#   make textures   regenerate the placeholder PNGs                  (overwrites)
#   make blends     regenerate every .blend from scratch             (DESTRUCTIVE)
BLENDS := $(wildcard $(MODELS_DIR)/*.blend)
BLENDER ?= blender
PYTHON ?= python3

models:
	@for blend in $(BLENDS); do \
		echo "    [BLENDER] $$blend"; \
		$(BLENDER) --background "$$blend" --factory-startup \
			--python tools/blender_export_gltf.py -- --out $(MODELS_DIR) || exit 1; \
	done
.PHONY: models

textures:
	$(PYTHON) tools/gen_model_textures.py --out $(MODELS_DIR)
.PHONY: textures

# Rebuilds the .blend files from tools/blender_build_assets.py, discarding
# anything an artist has done to them. It is the bootstrap that produced the
# committed placeholders, kept runnable so the geometry stays reproducible --
# not part of any normal workflow.
blends:
	@echo "This overwrites every $(MODELS_DIR)/*.blend with a generated placeholder."
	@echo "Ctrl-C now if that is not what you want."
	@sleep 3
	$(BLENDER) --background --factory-startup \
		--python tools/blender_build_assets.py -- --out $(MODELS_DIR)
.PHONY: blends

# --- Emulator ---------------------------------------------------------------
# Boots the ROM in ares on a private X server and captures frames, so a build can
# be checked without a person watching a window. See tools/emu/README.md.
EMU := tools/emu/n64emu.py
EMU_FLAGS ?= --shot-at 2,5 --seconds 6

emu: $(TARGET).z64
	python3 $(EMU) $(TARGET).z64 $(EMU_FLAGS)
.PHONY: emu

emu-doctor:
	@python3 $(EMU) --doctor
.PHONY: emu-doctor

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

# Include dependency files if they exist.
#
# These have to be found recursively. Objects mirror the source tree, so
# src/screens/screen_menu.c produces build/screens/screen_menu.d -- and a
# non-recursive $(BUILD_DIR)/*.d silently misses every source in a
# subdirectory, which means editing a shared header rebuilds src/game.c and
# nothing else. That failure is invisible: the build succeeds and the ROM runs
# with stale objects compiled against the old header.
-include $(shell find $(BUILD_DIR) -name "*.d" 2>/dev/null)

