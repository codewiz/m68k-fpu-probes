# SPDX-License-Identifier: 0BSD
#
# Cross compiler: gcc for m68k-amigaos, https://github.com/AmigaPorts/m68k-amigaos-gcc
CC = m68k-amigaos-gcc

# Code for a 68020 or later with an FPU, and libnix as the C runtime.
CFLAGS = -O2 -Wall -m68020-60 -m68881 -mcrt=nix20

PROGRAMS = rawframe fpsptest

all: $(PROGRAMS)

# rawframe has no startup code, so that no C runtime looks at the CPU before
# it does. Its entry point is the first code in the file, which needs
# -fno-toplevel-reorder.
rawframe: rawframe.c
	$(CC) $(CFLAGS) -fno-toplevel-reorder -nostartfiles -o $@ $<

# -lm brings in the floating point support of libnix's printf.
fpsptest: fpsptest.c
	$(CC) $(CFLAGS) -o $@ $< -lm

clean:
	rm -f $(PROGRAMS)

.PHONY: all clean
