.SUFFIXES:
ifeq ($(strip $(DEVKITARM)),)
$(error "Define DEVKITARM (usa la imagen docker devkitpro/devkitarm)")
endif
include $(DEVKITARM)/ds_rules
TARGET		:=	HotlineMiamiDS
BUILD		:=	build
SOURCES		:=	source
INCLUDES	:=	source
NITRODATA	:=	nitrofiles
GAME_TITLE	:=	Hotline Miami DS
GAME_SUBTITLE1	:=	Port no oficial (no comercial)
GAME_SUBTITLE2	:=	GameMaker -> libnds
ARCH	:=	-march=armv5te -mtune=arm946e-s -marm
CFLAGS	:=	-g -Wall -O2 -ffast-math -ffunction-sections -fdata-sections $(ARCH) $(INCLUDE) -DARM9
ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=ds_arm9.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS	:= 	-lfat -lnds9 -lz -lm
LIBDIRS	:=	$(LIBNDS) $(PORTLIBS)
ifneq ($(BUILD),$(notdir $(CURDIR)))
export TOPDIR	:=	$(CURDIR)
export OUTPUT	:=	$(CURDIR)/$(TARGET)
export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR	:=	$(CURDIR)/$(BUILD)
export NITRO_FILES	:=	$(CURDIR)/$(NITRODATA)
CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
export LD	:=	$(CC)
export OFILES	:=	$(CFILES:.c=.o)
export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) $(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)
.PHONY: $(BUILD) clean
$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
clean:
	@rm -fr $(BUILD) $(TARGET).elf $(TARGET).nds
else
$(OUTPUT).nds	: 	$(OUTPUT).elf
$(OUTPUT).nds	: 	$(shell find $(TOPDIR)/$(NITRODATA))
$(OUTPUT).elf	:	$(OFILES)
-include $(DEPSDIR)/*.d
endif
