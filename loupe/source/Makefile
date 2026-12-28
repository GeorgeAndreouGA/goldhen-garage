# Loupe - build with OpenOrbis v0.5.2
#   make            PS4 package (IV0000-LOUP00001_00-LOUPEPS400000000.pkg)
#   make host       Linux test build (bin/loupe-host) with a software screen
#   make tests      host tests: package checks against OpenOrbis' validator, library logic, cached and uncached pages look the same
#   make icon       repaint sce_sys/icon0.png (needs Pillow)
# Set OO_PS4_TOOLCHAIN first. Loupe has no network code and needs no libraries besides the toolchain's own.

TITLE       := Loupe
VERSION     := 1.05
TITLE_ID    := LOUP00001
CONTENT_ID  := IV0000-LOUP00001_00-LOUPEPS400000000

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)

SRCS        := $(wildcard src/*.cpp)
JBC_SRCS    := $(wildcard third_party/libjbc/*.c)
INTDIR      := build/ps4
OBJS        := $(patsubst src/%.cpp,$(INTDIR)/%.o,$(SRCS)) $(patsubst third_party/libjbc/%.c,$(INTDIR)/jbc_%.o,$(JBC_SRCS))

TARGET      := --target=x86_64-pc-freebsd12-elf
CXXFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -Wall -Wno-unused-function -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $(TOOLCHAIN) \
               -isystem $(TOOLCHAIN)/include/c++/v1 -isystem $(TOOLCHAIN)/include -include deps/ps4_errno.h -std=c++17 -c
# libjbc is freestanding C with its own minimal declarations
JBCFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -ffreestanding -nostdlibinc -c

LIBS        := -lc -lkernel -lc++ -lSceUserService -lSceVideoOut -lSceAudioOut -lScePad -lSceSysmodule -lSceSystemService -lSDL2
LDFLAGS     := -m elf_x86_64 -pie --script $(INTDIR)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib

PKGTOOL     := $(TOOLCHAIN)/bin/linux/PkgTool.Core
ASSETS      := $(wildcard assets/fonts/*)
LIBMODULES  := $(wildcard sce_module/*)

all: $(CONTENT_ID).pkg

$(CONTENT_ID).pkg: pkg.gp4
	$(PKGTOOL) pkg_build $< .

pkg.gp4: eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png $(LIBMODULES) $(ASSETS)
	$(TOOLCHAIN)/bin/linux/create-gp4 -out $@ --content-id=$(CONTENT_ID) --files "$^"

sce_sys/param.sfo: Makefile
	$(PKGTOOL) sfo_new $@
	$(PKGTOOL) sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(PKGTOOL) sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(PKGTOOL) sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 2
	$(PKGTOOL) sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(PKGTOOL) sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(PKGTOOL) sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(PKGTOOL) sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(PKGTOOL) sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(PKGTOOL) sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(PKGTOOL) sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

# OpenOrbis' link.x gathers .data but not .data.*, and create-fself leaves those stray sections out of the package: they are
# zeros on the console. libc keeps its "there are threads" flag in one of them, so malloc ran without its lock and two
# threads allocating at once could corrupt memory. check_oelf.py stops the build if it ever happens again.
$(INTDIR)/link.x: $(TOOLCHAIN)/link.x Makefile
	@mkdir -p $(INTDIR)
	sed 's/\*(\.data)$$/*(.data .data.*)/' $< > $@

eboot.bin: $(OBJS) $(INTDIR)/link.x tools/check_oelf.py
	ld.lld $(OBJS) -o $(INTDIR)/loupe.elf $(LDFLAGS) $(LIBS) $(TOOLCHAIN)/lib/crt1.o
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/loupe.elf -out=$(INTDIR)/loupe.oelf --eboot "eboot.bin" --paid 0x3800000000000011
	python3 tools/check_oelf.py $(INTDIR)/loupe.elf $(INTDIR)/loupe.oelf || { rm -f eboot.bin; exit 1; }

$(INTDIR)/%.o: src/%.cpp src/*.h
	@mkdir -p $(INTDIR)
	clang++ $(CXXFLAGS) -o $@ $<

$(INTDIR)/jbc_%.o: third_party/libjbc/%.c
	@mkdir -p $(INTDIR)
	clang $(JBCFLAGS) -o $@ $<

icon:
	python3 tools/make_icon.py sce_sys/icon0.png

# ---- host test build

HOSTFLAGS   := -O2 -g -Wall -Wno-unused-function -std=c++17 -Isrc

host: bin/loupe-host

bin/loupe-host: $(SRCS) src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ $(SRCS) -lpthread

# everything except main and the screens: what the tests link against
CORE        := src/common.cpp src/sha256.cpp src/sfo.cpp src/pkgcheck.cpp src/platform.cpp src/timeutil.cpp src/appdb.cpp src/library.cpp

bin/proof_cli: tests/proof_cli.cpp $(CORE) src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/proof_cli.cpp $(CORE) -lpthread

bin/library_test: tests/library_test.cpp $(CORE) src/jobs.cpp src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/library_test.cpp $(CORE) src/jobs.cpp -lpthread

bin/app_test: tests/app_test.cpp $(SRCS) src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/app_test.cpp $(filter-out src/main.cpp,$(SRCS)) -lpthread

bin/input_test: tests/input_test.cpp src/padevents.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/input_test.cpp

# PKGS: packages to compare with OpenOrbis' validator, e.g.  make tests PKGS="../../tally/*.pkg"
PKGS        ?= $(wildcard ../../tally/*.pkg ../../pad-tester/*.pkg ../../uplink/*.pkg)

tests: bin/proof_cli bin/library_test bin/input_test bin/app_test bin/loupe-host
	bin/input_test
	python3 tests/pkg_test.py bin/proof_cli $(PKGS)
	tests/run_library_test.sh
	tests/run_app_test.sh
	tests/cache_test.sh

clean:
	rm -rf build bin eboot.bin pkg.gp4 sce_sys/param.sfo *.pkg

.PHONY: all host clean icon tests
