# SPDX-License-Identifier: 0BSD
#
# Cross compiler: gcc for m68k-amigaos, https://github.com/AmigaPorts/m68k-amigaos-gcc
CC = m68k-amigaos-gcc

# LHa for UNIX, which the toolchain installs next to the compiler.
LHA = lha

# Code for a 68020 or later with an FPU, and libnix as the C runtime.
CFLAGS = -O2 -Wall -m68020-60 -m68881 -mcrt=nix20

# Both programs print their version as the first line of the output. It comes
# from git: the release tag on a tagged commit, the commits since the last
# tag otherwise, and the date of the commit.
VERSION ?= $(shell git describe --tags --always --dirty | sed 's/^v//')
DATE ?= $(shell git log -1 --format=%cd --date=format:%-d.%-m.%Y)
DEFINES = -DVERSION='"$(VERSION)"' -DDATE='"$(DATE)"'

PROGRAMS = rawframe fpsptest
ARCHIVE = m68k-fpu-probes-$(VERSION).lha

all: $(PROGRAMS)

# rawframe has no startup code, so that no C runtime looks at the CPU before
# it does. Its entry point is the first code in the file, which needs
# -fno-toplevel-reorder. Both are built every time: the version can change
# without the source.
rawframe: rawframe.c FORCE
	$(CC) $(CFLAGS) $(DEFINES) -fno-toplevel-reorder -nostartfiles -o $@ $<

# -lm brings in the floating point support of libnix's printf.
fpsptest: fpsptest.c FORCE
	$(CC) $(CFLAGS) $(DEFINES) -o $@ $< -lm

# The archive of a GitHub release: the programs with their documentation.
release: $(PROGRAMS)
	rm -rf build-release $(ARCHIVE)
	mkdir -p build-release/m68k-fpu-probes
	cp $(PROGRAMS) README.md LICENSE build-release/m68k-fpu-probes/
	cd build-release && $(LHA) aq ../$(ARCHIVE) m68k-fpu-probes
	rm -rf build-release
	echo "wrote $(ARCHIVE)"

# Sign TAG at the head of main and push it, which starts the Release
# workflow; see tools/release-tag.sh. A dry run unless CONFIRM=yes:
#   make release-tag TAG=v3.1 NOTES=tmp/v3.1-notes.md [CONFIRM=yes]
release-tag:
	tools/release-tag.sh "$(TAG)" "$(NOTES)" $(if $(filter yes,$(CONFIRM)),--confirm)

clean:
	rm -rf $(PROGRAMS) build-release m68k-fpu-probes-*.lha

FORCE:

.PHONY: all clean release release-tag FORCE
