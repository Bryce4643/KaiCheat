# SPDX-License-Identifier: GPL-2.0-only
# KaiCheat: build/subsdk9, an NSO that kaiHEN's LayeredFS adds to a game as
# one more subsdk (sdmc:/kaihen/contents/<program id>/exefs/subsdk9).
# Built as kaiHEN's attach module is: a shared object without startup files.
DEVKITPRO ?= /opt/devkitpro
LIBOUNCE ?= $(DEVKITPRO)/libounce
include $(LIBOUNCE)/switch2_cpu.mk
PREFIX := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-
OUT := build
VERSION := 0.6.1

SOURCES := main util log ro fs config cheats vm memory modules input overlay ui clocks fonts paint
OBJECTS := $(OUT)/crt0.o $(addprefix $(OUT)/,$(addsuffix .o,$(SOURCES)))

ARCH := $(SWITCH2_CPU) -mtp=soft -fPIC
# No C library: util.c has memcpy and friends, so the compiler must not turn
# their loops back into calls to themselves.
CFLAGS := $(ARCH) -std=gnu11 -O2 -Wall -Wextra -Werror -fvisibility=hidden \
    -ffunction-sections -fdata-sections -fno-stack-protector -fno-builtin \
    -fno-tree-loop-distribute-patterns -fno-asynchronous-unwind-tables -MMD -MP \
    -D__SWITCH__ -D__SWITCH2__ -DKC_VERSION='"$(VERSION)"' \
    -I$(LIBOUNCE)/include -Iinclude -Icommon

all: $(OUT)/subsdk9

$(OUT):
	mkdir -p $@

$(OUT)/%.o: source/%.c | $(OUT)
	$(PREFIX)gcc $(CFLAGS) -c $< -o $@

$(OUT)/%.o: common/%.c | $(OUT)
	$(PREFIX)gcc $(CFLAGS) -c $< -o $@

$(OUT)/%.o: source/%.s | $(OUT)
	$(PREFIX)gcc $(ARCH) -c $< -o $@

# rtld relocates the module, binds its imports from the game's SDK and runs
# kaicheatInit as its DT_INIT. -z now: KaiCheat's own imports are bound when
# it loads, so its threads never go through rtld's lazy resolver.
$(OUT)/kaicheat.elf: $(OBJECTS) module.ld
	$(PREFIX)gcc $(ARCH) -nostartfiles -nostdlib -shared -Wl,-T,module.ld -Wl,--gc-sections \
	    -Wl,-z,text -Wl,-z,now -Wl,--build-id=sha1 -Wl,--hash-style=sysv \
	    -Wl,-init=kaicheatInit -Wl,-Bsymbolic -Wl,--exclude-libs=ALL \
	    $(OBJECTS) -L$(LIBOUNCE)/lib -lounce_core -lgcc -o $@

$(OUT)/subsdk9: $(OUT)/kaicheat.elf
	$(DEVKITPRO)/tools/bin/elf2nso $< $@

# Host tests of the parser and the VM (any C compiler for the PC).
HOSTCC ?= clang
test: | $(OUT)
	$(HOSTCC) -std=gnu11 -O1 -g -Wall -Wextra -DKC_HOST_TEST -Itests -Isource \
	    tests/host_test.c source/vm.c source/cheats.c source/config.c source/util.c \
	    -o $(OUT)/host_test$(EXE)
	$(OUT)/host_test$(EXE)

# KaiCheat Manager (build/kaicheat-manager.nro), with this build of the
# module inside it. Run it from devkitPro's MSYS2 shell. devkitPro's rules
# cannot handle spaces in paths, so the app is built in a copy under
# MANAGER_WORK.
MANAGER_WORK ?= /tmp/kaicheat-manager
manager: $(OUT)/subsdk9
	rm -rf $(MANAGER_WORK)
	mkdir -p $(MANAGER_WORK)/data
	cp -r manager/source manager/Makefile $(MANAGER_WORK)/
	cp common/*.c common/*.h $(MANAGER_WORK)/source/
	if [ -f manager/icon.jpg ]; then cp manager/icon.jpg $(MANAGER_WORK)/; fi
	cp manager/data/*.png $(MANAGER_WORK)/data/
	cp $(OUT)/subsdk9 $(MANAGER_WORK)/data/kaicheat_module.bin
	$(MAKE) -C $(MANAGER_WORK) DEVKITPRO=$(DEVKITPRO) VERSION=$(VERSION)
	cp $(MANAGER_WORK)/kaicheat-manager.nro $(OUT)/

# Host tests of the manager's JSON, database and cheat file code.
# DB: a folder with switch-cheats-db files (see tests/manager_test.c).
manager-test: | $(OUT)
	mkdir -p $(OUT)/manager-test
	$(HOSTCC) -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -D_CRT_SECURE_NO_WARNINGS 	    -Itests/manager_shim $(if $(EXE),-Itests/manager_shim/win) \
	    -Imanager/source tests/manager_test.c manager/source/json.c manager/source/dbparse.c \
	    manager/source/cheatfile.c -o $(OUT)/manager_test$(EXE)
	$(OUT)/manager_test$(EXE) $(OUT)/manager-test $(DB)

clean:
	rm -rf $(OUT)

-include $(OUT)/*.d

# PNGs of the in-game menu and the Manager's screens, drawn on the PC
# (needs Python with Pillow). SHOT: a screenshot to put the menu over.
PREVIEW ?= $(OUT)/preview
SHOT ?= tests/preview_background.jpg
PYTHON ?= python
preview: | $(OUT)
	mkdir -p $(PREVIEW)
	$(HOSTCC) -std=gnu11 -O1 -g -DKC_HOST_TEST -D_CRT_SECURE_NO_WARNINGS -Itests -Isource -Icommon \
	    tests/overlay_preview.c source/ui.c source/fonts.c common/paint.c source/util.c \
	    source/config.c -o $(OUT)/overlay_preview$(EXE)
	$(OUT)/overlay_preview$(EXE) $(PREVIEW)
	$(PYTHON) tools/preview.py $(PREVIEW) $(SHOT) $(PREVIEW)
	$(HOSTCC) -std=gnu11 -O1 -g -Wno-format -D_CRT_SECURE_NO_WARNINGS -DKC_PREVIEW \
	    -DKC_VERSION='"$(VERSION)"' -Itests/manager_shim $(if $(EXE),-Itests/manager_shim/win) \
	    -Imanager/source -Icommon tests/manager_preview.c manager/source/gfx.c \
	    manager/source/fonts.c manager/source/icons.c common/paint.c -o $(OUT)/manager_preview$(EXE)
	$(OUT)/manager_preview$(EXE) $(PREVIEW)
	$(PYTHON) -c "import sys,glob; from PIL import Image; [Image.frombytes('RGBA',(1280,720),open(f,'rb').read()).convert('RGB').save(f[:-5]+'.png') for f in glob.glob(sys.argv[1]+'/*.rgba') if 'x' not in f.split('/')[-1]]" $(PREVIEW)

.PHONY: all clean test manager manager-test preview
