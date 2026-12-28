# Uplink - build with OpenOrbis v0.5.2
#   make            PS4 package (IV0000-UPLK00001_00-UPLINKPS40000000.pkg)
#   make host       Linux test build (bin/uplink-host) with a software screen
#   make tests      host tests (needs the mock server, see tests/run_cloud_test.sh)
# First run ./deps/build-deps.sh once.

TITLE       := Uplink
VERSION     := 1.08
TITLE_ID    := UPLK00001
CONTENT_ID  := IV0000-UPLK00001_00-UPLINKPS40000000

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
DEPS_PS4    := deps/ps4
DEPS_HOST   := deps/host

SRCS        := $(wildcard src/*.cpp)
C_SRCS      := third_party/cJSON.c
CPP3        := third_party/qrcodegen.cpp
JBC_SRCS    := $(wildcard third_party/libjbc/*.c)

INTDIR      := build/ps4
OBJS        := $(patsubst src/%.cpp,$(INTDIR)/%.o,$(SRCS)) $(INTDIR)/cJSON.o $(INTDIR)/qrcodegen.o \
               $(patsubst third_party/libjbc/%.c,$(INTDIR)/jbc_%.o,$(JBC_SRCS))

TARGET      := --target=x86_64-pc-freebsd12-elf
CXXFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -Wall -Wno-unused-function -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $(TOOLCHAIN) \
               -isystem $(TOOLCHAIN)/include/c++/v1 -isystem $(TOOLCHAIN)/include -I$(DEPS_PS4)/include -include deps/ps4_errno.h -std=c++17 -c
CFLAGS      := $(TARGET) -fPIC -funwind-tables -O2 -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $(TOOLCHAIN) \
               -isystem $(TOOLCHAIN)/include -include deps/ps4_errno.h -c
# libjbc is freestanding C with its own minimal declarations
JBCFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -ffreestanding -nostdlibinc -c

LIBS        := -lc -lkernel -lc++ -lSceUserService -lSceVideoOut -lSceAudioOut -lScePad -lSceSysmodule \
               -lSceNet -lSceNetCtl -lSceImeDialog -lSceCommonDialog -lSceRandom -lSceSystemService -lSDL2
DEPLIBS     := $(DEPS_PS4)/lib/libmbedtls.a $(DEPS_PS4)/lib/libmbedx509.a $(DEPS_PS4)/lib/libmbedcrypto.a \
               $(DEPS_PS4)/lib/libeverest.a $(DEPS_PS4)/lib/libp256m.a
LDFLAGS     := -m elf_x86_64 -pie --script $(INTDIR)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib

PKGTOOL     := $(TOOLCHAIN)/bin/linux/PkgTool.Core
ASSETS      := $(wildcard assets/fonts/*) assets/cacert.pem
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
# zeros on the console. libc keeps its "there are threads" flag in one of them, so malloc ran without its lock and the app
# died when the screen and an upload allocated at the same moment. check_oelf.py stops the build if it ever happens again.
$(INTDIR)/link.x: $(TOOLCHAIN)/link.x Makefile
	@mkdir -p $(INTDIR)
	sed 's/\*(\.data)$$/*(.data .data.*)/' $< > $@

eboot.bin: $(OBJS) $(DEPLIBS) $(INTDIR)/link.x tools/check_oelf.py
	ld.lld $(OBJS) $(DEPLIBS) -o $(INTDIR)/uplink.elf $(LDFLAGS) $(LIBS) $(TOOLCHAIN)/lib/crt1.o
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/uplink.elf -out=$(INTDIR)/uplink.oelf --eboot "eboot.bin" --paid 0x3800000000000011
	python3 tools/check_oelf.py $(INTDIR)/uplink.elf $(INTDIR)/uplink.oelf || { rm -f eboot.bin; exit 1; }

$(INTDIR)/%.o: src/%.cpp src/*.h
	@mkdir -p $(INTDIR)
	clang++ $(CXXFLAGS) -o $@ $<

$(INTDIR)/cJSON.o: third_party/cJSON.c
	@mkdir -p $(INTDIR)
	clang $(CFLAGS) -o $@ $<

$(INTDIR)/qrcodegen.o: third_party/qrcodegen.cpp
	@mkdir -p $(INTDIR)
	clang++ $(CXXFLAGS) -o $@ $<

$(INTDIR)/jbc_%.o: third_party/libjbc/%.c
	@mkdir -p $(INTDIR)
	clang $(JBCFLAGS) -o $@ $<

assets/cacert.pem:
	cp ../../emberly/source/resources/certs/cacert.pem $@

# ---- host test build

HOSTFLAGS   := -O1 -g -Wall -Wno-unused-function -std=c++17 -Isrc -I$(DEPS_HOST)/include
HOSTLIBS    := $(DEPS_HOST)/lib/libmbedtls.a $(DEPS_HOST)/lib/libmbedx509.a $(DEPS_HOST)/lib/libmbedcrypto.a \
               $(DEPS_HOST)/lib/libeverest.a $(DEPS_HOST)/lib/libp256m.a -lpthread

host: bin/uplink-host

bin/cJSON.o: third_party/cJSON.c
	@mkdir -p bin
	clang -O1 -c -o $@ $<

bin/uplink-host: $(SRCS) src/*.h bin/cJSON.o $(CPP3)
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ $(SRCS) $(CPP3) bin/cJSON.o $(HOSTLIBS)

clean:
	rm -rf build bin eboot.bin pkg.gp4 sce_sys/param.sfo *.pkg

.PHONY: all host clean
