# Ambient Frame - PS4 build (OpenOrbis PS4 Toolchain v0.5.x)
#   export OO_PS4_TOOLCHAIN=/path/to/PS4Toolchain ; make
TITLE       := Ambient Frame
VERSION     := 1.02
TITLE_ID    := AMBF00001
CONTENT_ID  := IV0000-AMBF00001_00-AMBIENTFRAME0000

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
INTDIR      := build/ps4
SRCS        := src/main.c src/config.c src/gfx.c src/photos.c src/util.c src/weather.c src/music.c src/platform_ps4.c third_party/cJSON.c
OBJS        := $(patsubst %.c,$(INTDIR)/%.o,$(SRCS))
LIBS        := -lc -lkernel -lSceVideoOut -lSceAudioOut -lScePad -lSceUserService -lSceSysmodule \
               -lSceSystemService -lSceNet -lSceSsl -lSceHttp -lSceRtc
ASSETS      := $(wildcard assets/fonts/*)
LIBMODULES  := $(wildcard sce_module/*)

CC          := clang
LD          := ld.lld
CFLAGS      := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -c -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -Wno-incompatible-function-pointer-types
LDFLAGS     := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib $(LIBS) $(TOOLCHAIN)/lib/crt1.o
BIN         := $(TOOLCHAIN)/bin/linux

all: $(CONTENT_ID).pkg

$(CONTENT_ID).pkg: pkg.gp4
	$(BIN)/PkgTool.Core pkg_build $< .

pkg.gp4: eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png $(LIBMODULES) $(ASSETS)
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
	$(LD) $(OBJS) -o $(INTDIR)/ambientframe.elf $(LDFLAGS)
	$(BIN)/create-fself -in=$(INTDIR)/ambientframe.elf -out=$(INTDIR)/ambientframe.oelf --eboot "eboot.bin" --paid 0x3800000000000011

$(INTDIR)/%.o: %.c src/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -rf build/ps4 eboot.bin pkg.gp4 sce_sys/param.sfo $(CONTENT_ID).pkg
