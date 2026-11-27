# Platter - PS4 build (OpenOrbis PS4 Toolchain v0.5.x)
#   export OO_PS4_TOOLCHAIN=/path/to/PS4Toolchain ; make
TITLE       := Platter
VERSION     := 1.00
TITLE_ID    := PLTR00001
CONTENT_ID  := IV0000-PLTR00001_00-PLATTERDRIVEHLTH

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
INTDIR      := build/ps4
SRCS        := src/main.c src/gfx.c src/smart.c src/scan.c src/report.c src/drive_ps4.c src/platform_ps4.c
OBJS        := $(patsubst %.c,$(INTDIR)/%.o,$(SRCS))
LIBS        := -lc -lkernel -lSceVideoOut -lScePad -lSceUserService -lSceSystemService -lSceRtc
ASSETS      := $(wildcard assets/fonts/*)
LIBMODULES  := $(wildcard sce_module/*)

CC          := clang
LD          := ld.lld
CFLAGS      := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -c -D_BSD_SOURCE -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -Wall -Wno-unused-function -Wno-incompatible-function-pointer-types
LDFLAGS     := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib $(LIBS) $(TOOLCHAIN)/lib/crt1.o
BIN         := $(TOOLCHAIN)/bin/linux

all: $(CONTENT_ID).pkg

$(CONTENT_ID).pkg: pkg.gp4
	$(BIN)/PkgTool.Core pkg_build $< .

pkg.gp4: eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_sys/pic0.png sce_sys/pic1.png $(LIBMODULES) $(ASSETS)
	$(BIN)/create-gp4 -out $@ --content-id=$(CONTENT_ID) --files "$^"

sce_sys/param.sfo: Makefile
	$(BIN)/PkgTool.Core sfo_new $@
	$(BIN)/PkgTool.Core sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(BIN)/PkgTool.Core sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(BIN)/PkgTool.Core sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(BIN)/PkgTool.Core sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(BIN)/PkgTool.Core sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(BIN)/PkgTool.Core sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(BIN)/PkgTool.Core sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(BIN)/PkgTool.Core sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(BIN)/PkgTool.Core sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(BIN)/PkgTool.Core sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

eboot.bin: $(OBJS)
	$(LD) $(OBJS) -o $(INTDIR)/platter.elf $(LDFLAGS)
	$(BIN)/create-fself -in=$(INTDIR)/platter.elf -out=$(INTDIR)/platter.oelf --eboot "eboot.bin" --paid 0x3800000000000011

$(INTDIR)/%.o: %.c src/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -rf build/ps4 eboot.bin pkg.gp4 sce_sys/param.sfo $(CONTENT_ID).pkg
