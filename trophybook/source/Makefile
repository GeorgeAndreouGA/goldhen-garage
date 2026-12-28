# Trophy Book - build with OpenOrbis v0.5.2
#   make            PS4 package (IV0000-TRBK00001_00-TROPHYBOOK000000.pkg)
#   make host       Linux test build (bin/trophybook-host) with a software screen
#   make tests      host tests: button presses, names and guide links, the trophy reader against sqlite3, the rarity reader,
#                   then a walk through every page, the want list and the picture page
# The only libraries besides the console's own are in third_party/: stb (images, text), qrcodegen (the guide codes), libjbc.

TITLE       := Trophy Book
VERSION     := 1.02
TITLE_ID    := TRBK00001
CONTENT_ID  := IV0000-TRBK00001_00-TROPHYBOOK000000

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)

SRCS        := $(wildcard src/*.cpp)
JBC_SRCS    := $(wildcard third_party/libjbc/*.c)

INTDIR      := build/ps4
OBJS        := $(patsubst src/%.cpp,$(INTDIR)/%.o,$(SRCS)) $(INTDIR)/qrcodegen.o $(patsubst third_party/libjbc/%.c,$(INTDIR)/jbc_%.o,$(JBC_SRCS))

TARGET      := --target=x86_64-pc-freebsd12-elf
CXXFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -Wall -Wno-unused-function -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $(TOOLCHAIN) \
               -isystem $(TOOLCHAIN)/include/c++/v1 -isystem $(TOOLCHAIN)/include -include deps/ps4_errno.h -std=c++17 -c
# libjbc is freestanding C with its own minimal declarations
JBCFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -ffreestanding -nostdlibinc -c

LIBS        := -lc -lkernel -lc++ -lSceUserService -lSceVideoOut -lSceAudioOut -lScePad -lSceSysmodule \
               -lSceNet -lSceNetCtl -lSceImeDialog -lSceCommonDialog -lSceSystemService -lSDL2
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
	ld.lld $(OBJS) -o $(INTDIR)/trophybook.elf $(LDFLAGS) $(LIBS) $(TOOLCHAIN)/lib/crt1.o
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/trophybook.elf -out=$(INTDIR)/trophybook.oelf --eboot "eboot.bin" --paid 0x3800000000000011
	python3 tools/check_oelf.py $(INTDIR)/trophybook.elf $(INTDIR)/trophybook.oelf || { rm -f eboot.bin; exit 1; }

$(INTDIR)/%.o: src/%.cpp src/*.h
	@mkdir -p $(INTDIR)
	clang++ $(CXXFLAGS) -o $@ $<

$(INTDIR)/qrcodegen.o: third_party/qrcodegen.cpp third_party/qrcodegen.hpp
	@mkdir -p $(INTDIR)
	clang++ $(CXXFLAGS) -o $@ $<

$(INTDIR)/jbc_%.o: third_party/libjbc/%.c
	@mkdir -p $(INTDIR)
	clang $(JBCFLAGS) -o $@ $<

# ---- host test build

HOSTFLAGS   := -O1 -g -Wall -Wno-unused-function -std=c++17 -Isrc

host: bin/trophybook-host

bin/trophybook-host: $(SRCS) third_party/qrcodegen.cpp src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ $(SRCS) third_party/qrcodegen.cpp -lpthread

bin/input_test: tests/input_test.cpp src/padevents.h src/ui.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/input_test.cpp

UNIT_SRCS   := $(filter-out src/main.cpp src/screen_%.cpp src/share.cpp src/music.cpp,$(SRCS)) third_party/qrcodegen.cpp

bin/unit_test: tests/unit_test.cpp $(UNIT_SRCS) src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/unit_test.cpp $(UNIT_SRCS) -lpthread

bin/trophy_dump: tests/trophy_dump.cpp src/trophy.cpp src/appdb.cpp src/common.cpp src/timeutil.cpp src/ui.cpp src/platform.cpp src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/trophy_dump.cpp src/trophy.cpp src/appdb.cpp src/common.cpp src/timeutil.cpp src/ui.cpp src/platform.cpp -lpthread

# The tests need a made-up console: tools/gen_fake_console.py (a few minutes the first time)
tests: bin/trophy_dump bin/trophybook-host bin/input_test bin/unit_test
	bin/input_test
	bin/unit_test
	python3 -I tests/trophy_test.py bin/trophy_dump $${TROPHYBOOK_FAKE_ROOT:-/tmp/tb-root}
	python3 -I tests/rarity_test.py bin/trophy_dump $${TROPHYBOOK_FAKE_ROOT:-/tmp/tb-root}
	tests/ui_test.sh $${TROPHYBOOK_FAKE_ROOT:-/tmp/tb-root}

clean:
	rm -rf build bin eboot.bin pkg.gp4 sce_sys/param.sfo *.pkg

.PHONY: all host clean tests
