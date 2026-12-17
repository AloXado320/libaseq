# Standalone example build.  The main project Makefile at the repository root
# builds libaseq.a together with both examples; this Makefile keeps the
# examples buildable in-place as well.
#
# Usage:
#   make
#   make VERSION=sh
#   ./libaseq_render_wav ../../sound 03_level_grass out.wav 8

ROOT := ../..
VERSION ?= us
VERSION_UPPER := $(shell echo $(VERSION) | tr a-z A-Z)
ifeq ($(VERSION),eu)
AUDIO_DIR := eu
else ifeq ($(VERSION),sh)
AUDIO_DIR := sh
else ifeq ($(VERSION),cn)
AUDIO_DIR := sh
else
AUDIO_DIR := us_jp
endif

ifeq ($(OS),Windows_NT)
EXEEXT ?= .exe
else
EXEEXT ?=
endif

CC ?= gcc
CFLAGS ?= -O2 -g -Wall -Wextra
LDFLAGS ?= -lm

DEFINES := -DVERSION_$(VERSION_UPPER)=1 -DEXTERNAL_DATA=1 -DAVOID_UB=1 \
           -DUSE_SYSTEM_MALLOC -D_LANGUAGE_C=1 -DF3DEX_GBI_2E=1 \
           -DNO_SEGMENTED_MEMORY=1
INCLUDES := -I$(ROOT)/include -I$(ROOT)/src -I$(ROOT)/src/audio/$(AUDIO_DIR) \
            -I$(ROOT)/src/audio -I$(ROOT)

LIB_SRC := \
    ../libaseq.c \
    ../libaseq_util.c \
    ../libaseq_aiff.c \
    ../libaseq_adpcm.c \
    ../libaseq_table.c \
    ../libaseq_bank.c \
    ../libaseq_seq.c

ENGINE_SRC := \
    $(ROOT)/src/pc/mixer.c \
    $(ROOT)/src/pc/stubs.c \
    $(ROOT)/src/audio/$(AUDIO_DIR)/data.c \
    $(ROOT)/src/audio/$(AUDIO_DIR)/effects.c \
    $(ROOT)/src/audio/$(AUDIO_DIR)/heap.c \
    $(ROOT)/src/audio/$(AUDIO_DIR)/load.c \
    $(ROOT)/src/audio/$(AUDIO_DIR)/playback.c \
    $(ROOT)/src/audio/$(AUDIO_DIR)/seqplayer.c \
    $(ROOT)/src/audio/$(AUDIO_DIR)/synthesis.c

ifneq ($(filter $(VERSION),eu sh cn),)
ENGINE_SRC += $(ROOT)/src/audio/$(AUDIO_DIR)/port.c
endif
ifneq ($(filter $(VERSION),sh cn),)
ENGINE_SRC += \
    $(ROOT)/src/audio/$(AUDIO_DIR)/audio_session_presets.c \
    $(ROOT)/src/audio/$(AUDIO_DIR)/debug_prints.c
endif

.PHONY: all clean

all: libaseq_render_wav$(EXEEXT) libaseq_play_sfx$(EXEEXT)

libaseq_render_wav$(EXEEXT): $(LIB_SRC) $(ENGINE_SRC) libaseq_render_wav.c
	$(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) $^ $(LDFLAGS) -o $@

libaseq_play_sfx$(EXEEXT): $(LIB_SRC) $(ENGINE_SRC) libaseq_play_sfx.c
	$(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) $^ $(LDFLAGS) -o $@

clean:
	rm -f libaseq_render_wav libaseq_play_sfx \
	      libaseq_render_wav.exe libaseq_play_sfx.exe
