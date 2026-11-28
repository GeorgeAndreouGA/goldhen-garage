# PS4 NetSave - build with OpenOrbis v0.5.2
#   make            PS4 package (IV0000-NETS00001_00-PS4NETSAVE000000.pkg)
#   make host       Linux test build (bin/netsave-host, bin/hosttest)
# First run ./deps/build-deps.sh once.

TITLE       := PS4 NetSave
VERSION     := 1.06
TITLE_ID    := NETS00001
CONTENT_ID  := IV0000-NETS00001_00-PS4NETSAVE000000

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
DEPS_PS4    := deps/ps4
DEPS_HOST   := deps/host

SRCS        := $(wildcard src/*.cpp)
JBC_SRCS    := $(wildcard third_party/libjbc/*.c)

INTDIR      := build/ps4
OBJS        := $(patsubst src/%.cpp,$(INTDIR)/%.o,$(SRCS)) $(patsubst third_party/libjbc/%.c,$(INTDIR)/jbc_%.o,$(JBC_SRCS)) $(INTDIR)/sqlite3.o
SQLITEDEFS  := -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_OMIT_DEPRECATED -DSQLITE_TEMP_STORE=3

TARGET      := --target=x86_64-pc-freebsd12-elf
CXXFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -Wall -Wno-unused-function -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $(TOOLCHAIN) \
               -isystem $(TOOLCHAIN)/include/c++/v1 -isystem $(TOOLCHAIN)/include -I$(DEPS_PS4)/include -include deps/ps4_errno.h -std=c++17 -c
# libjbc is freestanding C with its own minimal declarations
JBCFLAGS    := $(TARGET) -fPIC -funwind-tables -O2 -ffreestanding -nostdlibinc -c

LIBS        := -lc -lkernel -lc++ -lSceUserService -lSceVideoOut -lSceAudioOut -lScePad -lSceSysmodule \
               -lSceNet -lSceNetCtl -lSceImeDialog -lSceCommonDialog -lSceRandom -lSceSystemService -lSDL2
DEPLIBS     := $(DEPS_PS4)/lib/libsmb2.a $(DEPS_PS4)/lib/libnfs.a $(DEPS_PS4)/lib/libssh2.a \
               $(DEPS_PS4)/lib/libmbedtls.a $(DEPS_PS4)/lib/libmbedx509.a $(DEPS_PS4)/lib/libmbedcrypto.a \
               $(DEPS_PS4)/lib/libeverest.a $(DEPS_PS4)/lib/libp256m.a
LDFLAGS     := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib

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

eboot.bin: $(OBJS) $(DEPLIBS)
	ld.lld $(OBJS) $(DEPLIBS) -o $(INTDIR)/netsave.elf $(LDFLAGS) $(LIBS) $(TOOLCHAIN)/lib/crt1.o
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/netsave.elf -out=$(INTDIR)/netsave.oelf --eboot "eboot.bin" --paid 0x3800000000000011

$(INTDIR)/%.o: src/%.cpp src/*.h
	@mkdir -p $(INTDIR)
	clang++ $(CXXFLAGS) -o $@ $<

$(INTDIR)/jbc_%.o: third_party/libjbc/%.c
	@mkdir -p $(INTDIR)
	clang $(JBCFLAGS) -o $@ $<

$(INTDIR)/sqlite3.o: third_party/sqlite/sqlite3.c
	@mkdir -p $(INTDIR)
	clang $(TARGET) -fPIC -funwind-tables -O2 -D__PS4__ -D_DEFAULT_SOURCE -D_BSD_SOURCE -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include \
	      -include deps/ps4_errno.h $(SQLITEDEFS) -c -o $@ $<

# ---- host test build

HOSTFLAGS   := -O1 -g -Wall -Wno-unused-function -std=c++17 -I$(DEPS_HOST)/include
HOSTLIBS    := $(DEPS_HOST)/lib/libsmb2.a $(DEPS_HOST)/lib/libnfs.a $(DEPS_HOST)/lib/libssh2.a \
               $(DEPS_HOST)/lib/libmbedtls.a $(DEPS_HOST)/lib/libmbedx509.a $(DEPS_HOST)/lib/libmbedcrypto.a \
               $(DEPS_HOST)/lib/libeverest.a $(DEPS_HOST)/lib/libp256m.a -lpthread
LIBSRCS     := $(filter-out src/main.cpp,$(SRCS))

host: bin/netsave-host bin/hosttest

bin/sqlite3.o: third_party/sqlite/sqlite3.c
	@mkdir -p bin
	clang -O1 $(SQLITEDEFS) -c -o $@ $<

bin/netsave-host: $(SRCS) src/*.h bin/sqlite3.o
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ $(SRCS) bin/sqlite3.o $(HOSTLIBS)

bin/hosttest: tests/hosttest.cpp $(LIBSRCS) src/*.h bin/sqlite3.o
	@mkdir -p bin
	clang++ $(HOSTFLAGS) -o $@ tests/hosttest.cpp $(LIBSRCS) bin/sqlite3.o $(HOSTLIBS)

clean:
	rm -rf build bin eboot.bin pkg.gp4 sce_sys/param.sfo *.pkg

.PHONY: all host clean
