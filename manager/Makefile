# SPDX-License-Identifier: GPL-2.0-only
# KaiCheat Manager: an hbmenu app (kaicheat-manager.nro) that installs
# KaiCheat and cheat files, and downloads cheats. Build it from the folder
# above with "make manager", which puts the KaiCheat module in
# data/kaicheat_module.bin and builds in a folder without spaces.
.SUFFIXES:

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libounce/switch2_rules

VERSION ?= 0.6.1

TARGET		:=	kaicheat-manager
BUILD		:=	build
SOURCES		:=	source
DATA		:=	data
INCLUDES	:=	source
APP_TITLE	:=	KaiCheat Manager
APP_AUTHOR	:=	KaiCheat
APP_VERSION	:=	$(VERSION)

ARCH	:=	$(SWITCH2_CPU) -mtp=soft -fPIE

CFLAGS	:=	-g -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -O2 -ffunction-sections \
			$(ARCH) $(DEFINES) -DKC_VERSION='"$(VERSION)"'

CFLAGS	+=	$(INCLUDE) -D__SWITCH__

ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS	:=	-lz -lnx

LIBDIRS	:=	$(PORTLIBS) $(LIBNX)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)
export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
			$(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
BINFILES	:=	kaicheat_module.bin logo_small.png logo_big.png

export LD	:=	$(CC)
export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES))
export OFILES_SRC	:=	$(CFILES:.c=.o)
export OFILES 	:=	$(OFILES_BIN) $(OFILES_SRC)
export HFILES_BIN	:=	$(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
			-I$(CURDIR)/$(BUILD)
export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export APP_ICON := $(LIBNX)/default_icon.jpg
ifneq (,$(wildcard icon.jpg))
	export APP_ICON := $(TOPDIR)/icon.jpg
endif
export NROFLAGS += --icon=$(APP_ICON) --nacp=$(CURDIR)/$(TARGET).nacp

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(DATA)/kaicheat_module.bin $(TARGET).nro $(TARGET).nacp $(TARGET).elf

else
.PHONY:	all

DEPENDS	:=	$(OFILES:.o=.d)

all	:	$(OUTPUT).nro

$(OUTPUT).nro	:	$(OUTPUT).elf $(OUTPUT).nacp

$(OUTPUT).elf	:	$(OFILES)

$(OFILES_SRC)	: $(HFILES_BIN)

%.bin.o	%_bin.h :	%.bin
	@echo $(notdir $<)
	@$(bin2o)

%.png.o	%_png.h :	%.png
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)

endif
