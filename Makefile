# Standalone libaseq build.
#
# Builds the library (libaseq.a) and the two command-line examples:
#   libaseq_render_wav  - render a sequence to WAV
#   libaseq_play_sfx    - render a sound effect to WAV
#
# Usage:
#   make                 # US build
#   make VERSION=jp      # JP / US / EU / SH / CN
#   make VERSION=eu
#   make VERSION=sh
#   make VERSION=cn
#   make clean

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
AR ?= ar
CFLAGS ?= -O2 -g -Wall -Wextra
LDFLAGS ?= -lm

DEFINES := -DVERSION_$(VERSION_UPPER)=1 -DEXTERNAL_DATA=1 -DAVOID_UB=1 \
           -DUSE_SYSTEM_MALLOC -D_LANGUAGE_C=1 -DF3DEX_GBI_2E=1 \
           -DNO_SEGMENTED_MEMORY=1
INCLUDES := -Iinclude -Isrc -Isrc/audio/$(AUDIO_DIR) -Isrc/audio -I.

BUILD_DIR := build/$(VERSION)
OBJ_DIR := $(BUILD_DIR)/obj

LIB_SRC := \
    libaseq/libaseq.c \
    libaseq/libaseq_util.c \
    libaseq/libaseq_aiff.c \
    libaseq/libaseq_adpcm.c \
    libaseq/libaseq_table.c \
    libaseq/libaseq_bank.c \
    libaseq/libaseq_seq.c

PLATFORM_SRC := \
    src/pc/mixer.c \
    src/pc/stubs.c

AUDIO_SRC := \
    src/audio/$(AUDIO_DIR)/data.c \
    src/audio/$(AUDIO_DIR)/effects.c \
    src/audio/$(AUDIO_DIR)/heap.c \
    src/audio/$(AUDIO_DIR)/load.c \
    src/audio/$(AUDIO_DIR)/playback.c \
    src/audio/$(AUDIO_DIR)/seqplayer.c \
    src/audio/$(AUDIO_DIR)/synthesis.c

ifneq ($(filter $(VERSION),eu sh cn),)
AUDIO_SRC += src/audio/$(AUDIO_DIR)/port.c
endif
ifneq ($(filter $(VERSION),sh cn),)
AUDIO_SRC += \
    src/audio/$(AUDIO_DIR)/audio_session_presets.c \
    src/audio/$(AUDIO_DIR)/debug_prints.c
endif

LIB_OBJS := $(patsubst %.c,$(OBJ_DIR)/%.o,$(sort $(LIB_SRC) $(PLATFORM_SRC) $(AUDIO_SRC)))

RENDER_OBJ := $(OBJ_DIR)/libaseq/examples/libaseq_render_wav.o
SFX_OBJ := $(OBJ_DIR)/libaseq/examples/libaseq_play_sfx.o

LIBASEQ_LIB := libaseq.a
RENDER_BIN := libaseq_render_wav$(EXEEXT)
SFX_BIN := libaseq_play_sfx$(EXEEXT)

.PHONY: all lib clean

all: $(LIBASEQ_LIB) $(RENDER_BIN) $(SFX_BIN)

lib: $(LIBASEQ_LIB)

$(LIBASEQ_LIB): $(LIB_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

$(RENDER_BIN): $(RENDER_OBJ) $(LIBASEQ_LIB)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(SFX_BIN): $(SFX_OBJ) $(LIBASEQ_LIB)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -c $< -o $@

clean:
	rm -rf build
	rm -f $(LIBASEQ_LIB) $(RENDER_BIN) $(SFX_BIN) \
	      libaseq_render_wav libaseq_play_sfx libaseq_render_wav.exe libaseq_play_sfx.exe
