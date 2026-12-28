# Tally - build with OpenOrbis v0.5.2
#   make            PS4 package (IV0000-TALY00001_00-TALLYPS400000000.pkg)
#   make host       Linux test build (bin/tally-host) with a software screen
#   make plugin     the opt-in hour counter, assets/tally_tracker.prx (needs the GoldHEN plugin SDK, see plugin/Makefile)
#   make tests      host tests: the database reader, the game list, the ledger and the counter plugin's logic
# Tally has no third-party libraries besides the ones in third_party/ (stb, libjbc).

TITLE       := Tally
VERSION     := 1.05
TITLE_ID    := TALY00001
CONTENT_ID  := IV0000-TALY00001_00-TALLYPS400000000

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
ASSETS      := $(wildcard assets/fonts/*) assets/tally_tracker.prx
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
	ld.lld $(OBJS) -o $(INTDIR)/tally.elf $(LDFLAGS) $(LIBS) $(TOOLCHAIN)/lib/crt1.o
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/tally.elf -out=$(INTDIR)/tally.oelf --eboot "eboot.bin" --paid 0x3800000000000011
	python3 tools/check_oelf.py $(INTDIR)/tally.elf $(INTDIR)/tally.oelf || { rm -f eboot.bin; exit 1; }

$(INTDIR)/%.o: src/%.cpp src/*.h
	@mkdir -p $(INTDIR)
	clang++ $(CXXFLAGS) -o $@ $<

$(INTDIR)/jbc_%.o: third_party/libjbc/%.c
	@mkdir -p $(INTDIR)
	clang $(JBCFLAGS) -o $@ $<

plugin:
	$(MAKE) -C plugin
	cp plugin/tally_tracker.prx assets/tally_tracker.prx

# ---- host test build

HOSTFLAGS   := -O1 -g -Wall -Wno-unused-function -std=c++17 -Isrc

host: bin/tally-host

bin/tally-host: $(SRCS) src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ $(SRCS) -lpthread

bin/appdb_dump: tests/appdb_dump.cpp src/appdb.cpp src/common.cpp src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/appdb_dump.cpp src/appdb.cpp src/common.cpp

bin/logic_test: tests/logic_test.cpp $(SRCS) src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/logic_test.cpp src/common.cpp src/timeutil.cpp src/ledger.cpp src/library.cpp src/appdb.cpp src/platform.cpp src/tracker.cpp src/ui.cpp src/riso.cpp -lpthread

bin/plugin_test: tests/plugin_test.c plugin/source/main.c
	@mkdir -p bin
	cc -O1 -g -Wall -DTALLY_DATA_DIR='"/tmp/tally-plugin-test"' -DTALLY_START_DELAY_S=10 -Itests/plugin_shim -o $@ tests/plugin_test.c -lpthread

bin/library_dump: tests/library_dump.cpp src/library.cpp src/appdb.cpp src/common.cpp src/timeutil.cpp src/platform.cpp src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/library_dump.cpp src/common.cpp src/timeutil.cpp src/library.cpp src/appdb.cpp src/platform.cpp -lpthread

bin/capsule_test: tests/capsule_test.cpp src/capsule.cpp $(SRCS) src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/capsule_test.cpp src/capsule.cpp src/common.cpp src/timeutil.cpp src/ledger.cpp src/library.cpp src/appdb.cpp src/platform.cpp -lpthread

tests: bin/appdb_dump bin/library_dump bin/logic_test bin/plugin_test bin/capsule_test
	python3 tests/appdb_test.py bin/appdb_dump
	python3 tests/library_test.py bin/library_dump
	bin/logic_test
	bin/plugin_test
	rm -rf /tmp/tally-capsule-test && python3 tools/gen_fake_console.py /tmp/tally-capsule-test > /dev/null && bin/capsule_test /tmp/tally-capsule-test

clean:
	rm -rf build bin eboot.bin pkg.gp4 sce_sys/param.sfo *.pkg

.PHONY: all host clean plugin tests
