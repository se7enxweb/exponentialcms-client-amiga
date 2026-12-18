# exponentialcms-client-amiga - GNU make, for a cross compiler on a development host (or GCC on the Amiga itself).
#
#   make TARGET=m68k-amigaos AMISSL=/path/to/AmiSSL     AmigaOS 3.x, 68020+, bebbo's m68k-amigaos-gcc, AmiSSL
#   make TARGET=ppc-amigaos  AMISSL=/path/to/AmiSSL     AmigaOS 4.x, ppc-amigaos-gcc (newlib), AmiSSL
#   make TARGET=ppc-morphos                             MorphOS, ppc-morphos-gcc, plain http (no AmiSSL there yet)
#   make TARGET=x86_64-aros                             AROS x86_64 (ABI v1), plain http; not checked in CI
#   make TARGET=host                                    the POSIX host, OpenSSL; checks the portable core as C89
#   make TARGET=... NO_TLS=1                            any Amiga target without AmiSSL: plain http only
#
# AMISSL is the directory the AmiSSL SDK archive (AmiSSL-<version>-SDK.lha) was unpacked into; it holds
# AmiSSL/Developer/include. Everything is written to build/$(TARGET)/: libexpclient.a, expcat and ExpReader.
#
# SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
# SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later

TARGET ?= m68k-amigaos
AMISSL ?=
NO_TLS ?=
OUT := build/$(TARGET)

CORE := src/exp_json.c src/exp_client.c src/exp_api.c
WARN := -Wall -Wextra -Wno-unused-parameter -Wdeclaration-after-statement
CFLAGS_BASE := -Iinclude -Isrc $(WARN)
AMISSL_INC := $(firstword $(wildcard $(AMISSL)/AmiSSL/Developer/include $(AMISSL)/Developer/include $(AMISSL)/include))

ifeq ($(TARGET),m68k-amigaos)
  CC := m68k-amigaos-gcc
  AR := m68k-amigaos-ar
  CFLAGS := $(CFLAGS_BASE) -Os -m68020 -noixemul -fomit-frame-pointer
  LDFLAGS := -m68020 -noixemul
  LIBS := -lm
  NET := src/exp_net_amiga.c
  READER := 1
else ifeq ($(TARGET),ppc-amigaos)
  CC := ppc-amigaos-gcc
  AR := ppc-amigaos-ar
  CFLAGS := $(CFLAGS_BASE) -O2 -D__USE_INLINE__
  LDFLAGS :=
  NET := src/exp_net_amiga.c
  READER := 1
else ifeq ($(TARGET),ppc-morphos)
  CC := ppc-morphos-gcc
  AR := ppc-morphos-ar
  CFLAGS := $(CFLAGS_BASE) -O2 -noixemul
  LDFLAGS := -noixemul
  NET := src/exp_net_amiga.c
  READER := 1
  NO_TLS := 1
else ifeq ($(TARGET),x86_64-aros)
  CC := x86_64-aros-gcc
  AR := x86_64-aros-ar
  CFLAGS := $(CFLAGS_BASE) -O2
  LDFLAGS :=
  NET := src/exp_net_amiga.c
  READER := 1
  NO_TLS := 1
else ifeq ($(TARGET),host)
  CC ?= cc
  AR ?= ar
  CFLAGS := $(CFLAGS_BASE) -O2 -Werror
  LDFLAGS :=
  NET := src/exp_net_posix.c
  READER :=
  ifeq ($(NO_TLS),)
    LIBS := -lssl -lcrypto
  endif
else
  $(error unknown TARGET $(TARGET): m68k-amigaos, ppc-amigaos, ppc-morphos, x86_64-aros or host)
endif

ifneq ($(NO_TLS),)
  CFLAGS += -DEXP_NO_TLS
else ifneq ($(TARGET),host)
  ifeq ($(AMISSL_INC),)
    $(error AMISSL must name the unpacked AmiSSL SDK (or build with NO_TLS=1))
  endif
  CFLAGS += -I$(AMISSL_INC)
endif

OBJ := $(patsubst src/%.c,$(OUT)/%.o,$(CORE) $(NET))
PROGRAMS := $(OUT)/expcat $(if $(READER),$(OUT)/ExpReader)

.PHONY: all clean c89 test
all: $(OUT)/libexpclient.a $(PROGRAMS)
ifeq ($(TARGET),host)
all: c89
endif

$(OUT):
	mkdir -p $@

$(OUT)/%.o: src/%.c include/exponential/*.h src/exp_internal.h | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/libexpclient.a: $(OBJ)
	$(AR) rcs $@ $^

$(OUT)/expcat: examples/cli/expcat.c $(OUT)/libexpclient.a
	$(CC) $(CFLAGS) $(LDFLAGS) $< -o $@ -L$(OUT) -lexpclient $(LIBS)

$(OUT)/ExpReader: examples/reader/ExpReader.c $(OUT)/libexpclient.a
	$(CC) $(CFLAGS) $(LDFLAGS) $< -o $@ -L$(OUT) -lexpclient $(LIBS)

# The portable core and the CLI as strict C89 (the transports use system headers that are not)
c89: | $(OUT)
	$(CC) -std=c89 -pedantic-errors $(CFLAGS_BASE) -Werror -fsyntax-only $(CORE) examples/cli/expcat.c

# The parser and the generated decoders against tests/fixtures (no network), then the library and expcat against a
# mock server on 127.0.0.1: GET, POST with a JSON body, If-None-Match and 304, problems (host only)
test: $(OUT)/libexpclient.a $(OUT)/expcat
	$(CC) $(CFLAGS) tests/test_decode.c -o $(OUT)/test_decode -L$(OUT) -lexpclient $(LIBS)
	$(OUT)/test_decode
	$(CC) $(CFLAGS) tests/test_http.c -o $(OUT)/test_http -L$(OUT) -lexpclient $(LIBS)
	$(OUT)/test_http $(OUT)/expcat

clean:
	rm -rf build
