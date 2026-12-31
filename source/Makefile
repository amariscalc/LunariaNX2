NX := $(DEVKITPRO)/libounce
A64 := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf
TOOLS := $(DEVKITPRO)/tools/bin
-include $(NX)/switch2_cpu.mk
SWITCH2_CPU ?= -mcpu=cortex-a78c+crypto
ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE
OUT := ../build
NAME := $(OUT)/lunaria-probe
SOURCES := surface.c manifest.c apk.c main.c pcm_track.c android_audio.c audio_probe.c dex_probe.c execute_probe.c startup_probe.c android_elf.c elf_probe.c \
           ndk_image.c bionic.c bionic_heap.c vendor/linker64.c dvm.c platform.c vendor/dex.c
HEADERS := $(wildcard *.inc *.h compat/*.h vendor/*.h vendor/dvm/*.h vendor/jvm/*.h)
FLAGS := -std=gnu11 -D_GNU_SOURCE -D__SWITCH__ -D__SWITCH2__ -O2 -ffunction-sections \
         -fdata-sections -Wall -Wextra -Wno-override-init -isystem $(NX)/include \
         -Icompat -I. -Ivendor -I$(OUT)

.PHONY: all
all: $(NAME).nro

$(OUT):
	mkdir -p $@

$(NAME).elf: Makefile $(SOURCES) $(HEADERS) $(OUT)/expected_elf.h | $(OUT)
	$(A64)-gcc $(ARCH) $(FLAGS) -specs=$(NX)/switch.specs $(SOURCES) \
	    -L$(NX)/lib -Wl,--gc-sections -lnx -lm $(ZLIB_LIB) -o $@

$(NAME).nacp: Makefile | $(OUT)
	$(TOOLS)/nacptool --create "Lunaria NX2 Probe" "@amariscalc" 0.27.0 $@

$(NAME).nro: $(NAME).elf $(NAME).nacp
	$(TOOLS)/elf2nro $< $@ --nacp=$(NAME).nacp

# Reuse the fixed, byte-checked 0.8 test guest. This is Android test data,
# not a Switch shared library. The source is in guest.S.
$(OUT)/expected_elf.h: ../switch/lunaria-probe/libnx2probe.so embed_fixture.py | $(OUT)
	python3 embed_fixture.py $< > $@.tmp
	mv $@.tmp $@

# Use the portlib if installed. With no zlib the XML loader reports the
# unresolved imports rather than claiming the second module is ready.
ZLIB_ROOT ?= $(DEVKITPRO)/portlibs/switch
ifeq ($(words $(wildcard $(ZLIB_ROOT)/lib/libz.a $(ZLIB_ROOT)/include/zlib.h)),2)
FLAGS += -DLUNARIA_ZLIB -isystem $(ZLIB_ROOT)/include
ZLIB_LIB := $(ZLIB_ROOT)/lib/libz.a
else
$(warning Missing target zlib in $(ZLIB_ROOT). XML and later modules will be unavailable.)
endif
