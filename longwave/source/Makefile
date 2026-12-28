# Longwave - build with OpenOrbis v0.5.2
#   make            PS4 package (IV0000-LWAV00001_00-LONGWAVEPS400000.pkg)
#   make host       Linux test build (bin/longwave) with a software screen
#   make art        repaint assets/tuner.jpg, assets/book.jpg and sce_sys/icon0.png (needs Pillow)
# First run ./deps/build-deps.sh (mbedTLS) and ./deps/build-fdk.sh ps4 once; set OO_PS4_TOOLCHAIN.

TITLE       := Longwave
VERSION     := 1.04
TITLE_ID    := LWAV00001
CONTENT_ID  := IV0000-LWAV00001_00-LONGWAVEPS400000

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
DEPS_PS4    := deps/ps4
DEPS_HOST   := deps/host

SRCS        := $(wildcard src/*.cpp)
INTDIR      := build/ps4
OBJS        := $(patsubst src/%.cpp,$(INTDIR)/%.o,$(SRCS)) $(INTDIR)/cJSON.o

TARGET      := --target=x86_64-pc-freebsd12-elf
CXXFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -Wall -Wno-unused-function -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $(TOOLCHAIN) \
               -isystem $(TOOLCHAIN)/include/c++/v1 -isystem $(TOOLCHAIN)/include -I$(DEPS_PS4)/include -include deps/ps4_errno.h -std=c++17 -c
CFLAGS      := $(TARGET) -fPIC -funwind-tables -O2 -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $(TOOLCHAIN) \
               -isystem $(TOOLCHAIN)/include -include deps/ps4_errno.h -c

LIBS        := -lc -lkernel -lc++ -lSceUserService -lSceVideoOut -lSceAudioOut -lScePad -lSceSysmodule \
               -lSceNet -lSceNetCtl -lSceImeDialog -lSceCommonDialog -lSceRandom -lSceSystemService
DEPLIBS     := $(DEPS_PS4)/lib/libfdkaac.a $(DEPS_PS4)/lib/libmbedtls.a $(DEPS_PS4)/lib/libmbedx509.a $(DEPS_PS4)/lib/libmbedcrypto.a \
               $(DEPS_PS4)/lib/libeverest.a $(DEPS_PS4)/lib/libp256m.a
LDFLAGS     := -m elf_x86_64 -pie --script $(INTDIR)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib --wrap=socket

PKGTOOL     := $(TOOLCHAIN)/bin/linux/PkgTool.Core
ASSETS      := $(wildcard assets/fonts/*) assets/cacert.pem assets/tuner.jpg assets/book.jpg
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

eboot.bin: $(OBJS) $(DEPLIBS) $(INTDIR)/link.x tools/check_oelf.py
	ld.lld $(OBJS) $(DEPLIBS) -o $(INTDIR)/longwave.elf $(LDFLAGS) $(LIBS) $(TOOLCHAIN)/lib/crt1.o
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/longwave.elf -out=$(INTDIR)/longwave.oelf --eboot "eboot.bin" --paid 0x3800000000000011
	python3 tools/check_oelf.py $(INTDIR)/longwave.elf $(INTDIR)/longwave.oelf || { rm -f eboot.bin; exit 1; }

$(INTDIR)/%.o: src/%.cpp src/*.h
	@mkdir -p $(INTDIR)
	clang++ $(CXXFLAGS) -o $@ $<

$(INTDIR)/cJSON.o: third_party/cJSON.c
	@mkdir -p $(INTDIR)
	clang $(CFLAGS) -o $@ $<

assets/cacert.pem:
	cp ../../emberly/source/resources/certs/cacert.pem $@

art:
	tools/gen_art.sh

# ---- host test build

HOSTFLAGS   := -O2 -g -Wall -Wno-unused-function -Wno-parentheses -std=c++17 -Isrc -I$(DEPS_HOST)/include
HOSTLIBS    := $(DEPS_HOST)/lib/libfdkaac.a $(DEPS_HOST)/lib/libmbedtls.a $(DEPS_HOST)/lib/libmbedx509.a $(DEPS_HOST)/lib/libmbedcrypto.a \
               $(DEPS_HOST)/lib/libeverest.a $(DEPS_HOST)/lib/libp256m.a -lpthread

host: bin/longwave

bin/cJSON.o: third_party/cJSON.c
	@mkdir -p bin
	clang -O1 -c -o $@ $<

bin/longwave: $(SRCS) src/*.h bin/cJSON.o
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ $(SRCS) bin/cJSON.o $(HOSTLIBS)

# ---- tests (desktop): need ffmpeg for the sample sounds

TEST_SRCS   := src/stream.cpp src/audio.cpp src/net.cpp src/dns.cpp src/common.cpp src/platform.cpp

bin/stream_test: tests/stream_test.cpp $(TEST_SRCS) src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/stream_test.cpp $(TEST_SRCS) $(HOSTLIBS)

bin/dns_test: tests/dns_test.cpp src/dns.cpp src/common.cpp src/platform.cpp src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/dns_test.cpp src/dns.cpp src/common.cpp src/platform.cpp -lpthread

bin/ui_test: tests/ui_test.cpp src/ui.cpp src/common.cpp src/platform.cpp src/*.h
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/ui_test.cpp src/ui.cpp src/common.cpp src/platform.cpp -lpthread

test: bin/longwave bin/stream_test bin/dns_test bin/ui_test assets/cacert.pem
	bin/ui_test
	python3 tests/mock_dns.py bin/dns_test
	bin/dns_test --fuzz
	python3 tests/run_tests.py

clean:
	rm -rf build bin eboot.bin pkg.gp4 sce_sys/param.sfo *.pkg

.PHONY: all host test clean art
