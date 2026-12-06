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

# A ROM that plays itself. Every performance question in this game is
# per-camera and reaching all six means playing a whole game, so
# `make AUTOPLAY=1` builds a ROM that does that from boot -- which is what a
# console session with a notebook and a stopwatch was before. It is also a
# runtime switch on the L overlay, so a normal build can turn it on; the flag
# only decides what the ROM does when it is switched on and left alone.
AUTOPLAY ?= 0
SWEEP ?= 0
CFLAGS += -DNODEAL_AUTOPLAY=$(AUTOPLAY) -DNODEAL_AUTOSWEEP=$(SWEEP)

# The remote reboot path (src/devlink.h): a ROM that can hand the console back
# to the flashcart menu when the host asks, so a build can be replaced without
# anyone walking over to it. On by default -- it costs a few instructions per
# frame -- and `make DEVLINK=0` builds a ROM with no such path in it at all.
DEVLINK ?= 1
CFLAGS += -DNODEAL_DEVLINK=$(DEVLINK)

# Changing a make variable rebuilds nothing, so the flag is recorded in a file
# and the object that reads it depends on that file. Without this, `make
# AUTOPLAY=1` after a normal build relinks the previous autoplay.o and produces
# a ROM that does not play itself -- which looks exactly like a broken
# autoplayer, and cost one emulator run to find out that it is not.
AUTOPLAY_STAMP := $(BUILD_DIR)/autoplay-$(AUTOPLAY)-$(SWEEP).stamp
$(AUTOPLAY_STAMP):
	@mkdir -p $(dir $@)
	@rm -f $(BUILD_DIR)/autoplay-*.stamp
	@touch $@
$(BUILD_DIR)/autoplay.o: $(AUTOPLAY_STAMP)

# Same trap, same fix: DEVLINK only reaches one object, and changing a make
# variable rebuilds nothing on its own.
DEVLINK_STAMP := $(BUILD_DIR)/devlink-$(DEVLINK).stamp
$(DEVLINK_STAMP):
	@mkdir -p $(dir $@)
	@rm -f $(BUILD_DIR)/devlink-*.stamp
	@touch $@
$(BUILD_DIR)/devlink.o: $(DEVLINK_STAMP)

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
MUSIC_DIR := $(ASSETS_DIR)/music
SFX_DIR := $(ASSETS_DIR)/sfx

FS_SPRITES := $(patsubst $(ASSETS_DIR)/%.png,$(FS_DIR)/%.sprite,$(wildcard $(ASSETS_DIR)/*.png))
# Model textures are converted separately: they are sampled by the 3D renderer,
# where a 64x64 CI4 sprite costs 2 KB of the RDP's 4 KB of texture memory. AUTO
# would pick RGBA16 and not fit.
FS_MODEL_TEXTURES := $(patsubst $(MODELS_DIR)/%.png,$(FS_DIR)/%.sprite,$(wildcard $(MODELS_DIR)/*.png))
FS_MODELS := $(patsubst $(MODELS_DIR)/%.glb,$(FS_DIR)/%.t3dm,$(wildcard $(MODELS_DIR)/*.glb))
FS_FONTS := $(FS_DIR)/display.font64 $(FS_DIR)/ui.font64 $(FS_DIR)/small.font64
# Audio. A song is a merged Standard MIDI File plus a shared SoundFont bank:
# the sequence carries the notes and costs a couple of KB, the bank carries
# every instrument in the game and is paid for once. One-shot SFX are wav64.
# See docs/v2-audio.md.
FS_SONGS := $(patsubst $(MUSIC_DIR)/%.mid,$(FS_DIR)/%.mid64,$(wildcard $(MUSIC_DIR)/*.mid))
FS_BANKS := $(patsubst $(MUSIC_DIR)/%.sf2,$(FS_DIR)/%.sf64,$(wildcard $(MUSIC_DIR)/*.sf2))
FS_SFX := $(patsubst $(SFX_DIR)/%.wav,$(FS_DIR)/%.wav64,$(wildcard $(SFX_DIR)/*.wav))
FS_FILES := $(FS_SPRITES) $(FS_MODEL_TEXTURES) $(FS_MODELS) $(FS_FONTS) \
            $(FS_SONGS) $(FS_BANKS) $(FS_SFX)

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

# Audio conversion. audioconv64 names its output after its input and writes it
# into -o, which is exactly what the flat DFS wants, so unlike the fonts these
# rules need no rename.
#
# A .mid64 is only notes; every sound it makes comes from the .sf64 bank, so
# neither is useful without the other. Keep them in step.
$(FS_DIR)/%.mid64: $(MUSIC_DIR)/%.mid
	@mkdir -p $(dir $@)
	@echo "    [MID64] $@"
	$(N64_AUDIOCONV) -o $(FS_DIR) "$<"

$(FS_DIR)/%.sf64: $(MUSIC_DIR)/%.sf2
	@mkdir -p $(dir $@)
	@echo "    [SF64] $@"
	$(N64_AUDIOCONV) -o $(FS_DIR) "$<"

# VADPCM is audioconv64's default and the jam corpus's near-universal choice:
# about 3.5:1, decoded on the RSP, and seekable. Mono and 22050 Hz because an
# SFX is played through a television.
#
# Huffman is switched off, which audioconv64 leaves on for wav64 by default. It
# is a second layer of compression on top of VADPCM and it costs two things
# that matter more here than the ROM it saves. It has to be undone on the CPU
# before the RSP sees the samples. And libdragon's preload path runs the
# Huffman decoder over a scratch buffer and then invalidates the cache for the
# *unpadded* file length, which asserts -- so a Huffman wav64 cannot be
# preloaded at all, which is exactly what the Expansion Pak support in
# src/expansion.h wants to do with these.
$(FS_DIR)/%.wav64: $(SFX_DIR)/%.wav
	@mkdir -p $(dir $@)
	@echo "    [WAV64] $@"
	$(N64_AUDIOCONV) --wav-mono --wav-resample 22050 \
		--wav-compress vadpcm,huffman=false -o $(FS_DIR) "$<"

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
#   make textures   regenerate the placeholder model PNGs            (overwrites)
#   make sprites    regenerate the 2D UI PNGs (the button glyphs)    (overwrites)
#   make preview    render one model flat, to look at                (safe)
#   make silhouette pose the humanoid -> master + banker.png         (overwrites)
#   make billboard  a master you have edited -> its texture          (overwrites)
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

# One model, rendered flat and head-on, so a texture can be judged before a ROM
# is built around it. The billboards are the reason: their art is drawn on a
# square 64x64 grid and shown on a quad that is nothing like square, so the PNG
# and the picture are different shapes and only this one is the picture.
#
#   make preview MODEL=banker            -> build/preview/banker.png
PREVIEW_DIR := $(BUILD_DIR)/preview
MODEL ?= banker

# Blender's own output is kept in a log rather than filtered: a stock 5.x
# install prints an unrelated add-on traceback at startup, and a grep loose
# enough to hide that is loose enough to hide a real failure too.
preview:
	@mkdir -p $(PREVIEW_DIR)
	@$(BLENDER) --background $(MODELS_DIR)/$(MODEL).blend --factory-startup \
		--python tools/blender_preview_model.py -- \
		--out $(PREVIEW_DIR)/$(MODEL).png \
		> $(PREVIEW_DIR)/$(MODEL).log 2>&1 \
		|| { cat $(PREVIEW_DIR)/$(MODEL).log; exit 1; }
	@echo "    [PREVIEW] $(PREVIEW_DIR)/$(MODEL).png"
.PHONY: preview

# The banker's texture, which is his outline and nothing else. This poses the
# rigged humanoid in host.blend with a hand at his ear and photographs him at
# the billboard's own aspect, so his proportions are a real skeleton's rather
# than a guess -- the drawn version of this asset went wrong four separate ways
# in one afternoon, every one of them anatomy invented with polygons.
#
# It writes assets/models/banker.png directly, which is the file to paint over.
# `make textures` deliberately does not know how to make this one.
#
#   make silhouette      -> assets/models/masters/banker_rig.png, and a texture
#
# It writes banker_rig.png, never banker.png: the master beside it is somebody's
# artwork, and a scaffold that overwrites the drawing it was a scaffold for is
# the same trap as a `make textures` that rebuilds a render.
MASTERS_DIR := $(MODELS_DIR)/masters

silhouette:
	@mkdir -p $(PREVIEW_DIR) $(MASTERS_DIR)
	@$(BLENDER) --background $(MODELS_DIR)/host.blend --factory-startup \
		--python tools/blender_silhouette.py -- --pose phone --joints \
		--master $(MASTERS_DIR)/banker_rig.png \
		--out $(PREVIEW_DIR)/banker-rig-texture.png \
		> $(PREVIEW_DIR)/banker-rig.log 2>&1 \
		|| { cat $(PREVIEW_DIR)/banker-rig.log; exit 1; }
	@grep -E '^\[joints\]|^    \[' $(PREVIEW_DIR)/banker-rig.log
.PHONY: silhouette

# The other half of the same pipeline, and the one an artist runs: a master that
# has been painted on, squashed down to the texture the ROM loads. Python and
# PIL only -- no Blender, no rig.
#
# Colour survives: the master is quantised to fifteen entries plus transparency,
# which is what a CI4 sprite holds, so mksprite has nothing left to decide.
#
#   make billboard                       -> assets/models/banker.png
#   make billboard MASTER=x DST=y        -> masters/x.png to models/y.png
MASTER ?= banker
DST ?= $(MASTER)

billboard:
	@$(PYTHON) tools/billboard_texture.py \
		--master $(MASTERS_DIR)/$(MASTER).png \
		--out $(MODELS_DIR)/$(DST).png
.PHONY: silhouette

# The 2D sprites drawn over the set, which today is the controller glyph atlas
# the button prompts come out of. Separate from `textures` because that one
# regenerates the *model* textures in assets/models/ and this writes into
# assets/ itself, where the Makefile packs every PNG automatically.
sprites:
	$(PYTHON) tools/gen_ui_sprites.py --out $(ASSETS_DIR)
.PHONY: sprites

# Merges each assets/music/<song>/ directory of per-part MIDI clips, as Ableton
# exports them, into one assets/music/<song>.mid. Parts land on MIDI channels in
# filename order (hence the numeric prefixes) except drums, which go to channel
# 9 where General MIDI keeps percussion. The tempo comes from the song's own
# bpm.txt, because Ableton's clip export carries none.
SONG_DIRS := $(wildcard $(MUSIC_DIR)/*/)

songs:
	@for dir in $(SONG_DIRS); do \
		name=$$(basename $$dir); \
		if ! ls $$dir/*.mid >/dev/null 2>&1; then continue; fi; \
		if [ ! -f "$$dir/bpm.txt" ]; then \
			echo "$$dir has no bpm.txt; a merged MIDI without a tempo plays at the wrong speed"; \
			exit 1; \
		fi; \
		echo "    [MIDI] $(MUSIC_DIR)/$$name.mid"; \
		$(PYTHON) tools/mid_merge.py --bpm "$$(cat $$dir/bpm.txt)" \
			-o $(MUSIC_DIR)/$$name.mid $$dir/*.mid || exit 1; \
	done
.PHONY: songs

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

# Trims the banks named in assets/music/bank.recipe down to only the instruments
# and percussion keys the songs actually play, and writes assets/music/nodeal.sf2
# -- which is what the ROM build converts. A General MIDI bank carries 128
# instruments and a drum kit for every style; our music uses four instruments
# and five drums, and the rest is ROM we would pay for and never hear. Trimming
# is verified to render bit-identical audio, so it costs nothing but size.
#
# The recipe exists because the bank is assembled from several sources -- the
# kit from one, the guitar from another -- and that choice has to be recorded
# somewhere reproducible rather than in a shell history.
#
# This is an authoring step, not part of `make`, for the same reason `make
# models` is: the source banks are large, not ours, and gitignored, while the
# trimmed nodeal.sf2 is small enough to commit. Re-run it after adding an
# instrument to a song, or that instrument goes missing with no error.
BANK_RECIPE := $(MUSIC_DIR)/bank.recipe

bank:
	@if [ ! -f "$(BANK_RECIPE)" ]; then echo "No $(BANK_RECIPE)"; exit 1; fi
	@sources=""; flags=""; \
	while read -r line; do \
		case "$$line" in ''|'#'*) continue;; esac; \
		case "$$line" in RESAMPLE\ *) flags="$$flags --resample $${line#RESAMPLE }"; continue;; esac; \
		case "$$line" in MAX_LAYERS\ *) flags="$$flags --max-layers $${line#MAX_LAYERS }"; continue;; esac; \
		path="$(MUSIC_DIR)/$${line%%:*}"; \
		suffix="$${line#*:}"; \
		if [ "$$suffix" = "$$line" ]; then suffix=""; else suffix=":$$suffix"; fi; \
		if [ ! -f "$$path" ]; then \
			echo "$(BANK_RECIPE) names $$path, which is not there."; \
			echo "The banks are gitignored; see docs/v2-audio.md for where they came from."; \
			exit 1; \
		fi; \
		sources="$$sources --bank $$path$$suffix"; \
	done < $(BANK_RECIPE); \
	$(PYTHON) tools/sf_subset.py $$flags $$sources \
		--out $(MUSIC_DIR)/nodeal.sf2 $(wildcard $(MUSIC_DIR)/*.mid)
.PHONY: bank

# Renders the game's own music through every candidate SoundFont bank and prints
# what each would cost as a .sf64, so the bank gets picked on sound and ROM size
# together. Drop .sf2 files in assets/music/banks/ (gitignored -- they are big
# and not ours) and listen to the MP3s. Needs fluidsynth and ffmpeg.
BANKS ?= $(wildcard $(MUSIC_DIR)/banks/*.sf2)
AUDITION_SONGS ?= --song $(MUSIC_DIR)/menu_warmup.mid --song $(MUSIC_DIR)/menu_main.mid:2

auditions:
	@if [ -z "$(BANKS)" ]; then \
		echo "No banks found. Put .sf2 files in $(MUSIC_DIR)/banks/ or pass BANKS=..."; \
		exit 1; \
	fi
	$(PYTHON) tools/sf_audition.py --out auditions $(AUDITION_SONGS) $(BANKS)
.PHONY: auditions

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

# --- Hardware -------------------------------------------------------------
# Uploads to an EverDrive64 X7 over USB, asking the running ROM to hand the
# console back to the cart menu first so that nobody has to. See docs/devlink.md
# -- and note that the emulator is not a performance reference (AGENTS.md),
# which is the whole reason this loop is worth having.
DEPLOY := tools/deploy.py
DEPLOY_FLAGS ?=

deploy: $(TARGET).z64
	python3 $(DEPLOY) --no-build --rom $(TARGET).z64 $(DEPLOY_FLAGS)
.PHONY: deploy

deploy-doctor:
	@python3 $(DEPLOY) --doctor
.PHONY: deploy-doctor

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
	rm -rf $(BUILD_DIR)/* $(FS_DIR) *.z64 *.elf filesystem.dat auditions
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

