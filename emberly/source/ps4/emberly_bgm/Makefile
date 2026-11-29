# Emberly in-game music (GoldHEN plugin).
#   make            emberly_bgm.prx (needs OO_PS4_TOOLCHAIN: OpenOrbis 0.5.x, GOLDHEN_SDK: a built GoldHEN_Plugins_SDK)
#   make test       the Linux tests (cc, ffmpeg for the test tones)

TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
GH_SDK    := $(GOLDHEN_SDK)
BUILD     := build
TARGET    := $(BUILD)/emberly_bgm.prx

SOURCES   := source/main.c source/bgm_core.c source/bgm_player.c source/bgm_pull.c
OBJS      := $(patsubst source/%.c,$(BUILD)/%.o,$(SOURCES))

CC        := clang
LD        := ld.lld
CFLAGS    := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -mstackrealign -c -Wall -D__USE_KLOG__ \
             -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I$(GH_SDK)/include -Isource
LIBS      := -lGoldHEN_Hook -lkernel -lSceLibcInternal -lSceSysmodule
LDFLAGS   := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x -e _init --eh-frame-hdr -L$(TOOLCHAIN)/lib -L$(GH_SDK) $(LIBS)

all: $(TARGET)

$(BUILD)/%.o: source/%.c source/bgm_core.h source/bgm_player.h source/bgm_pull.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<

$(TARGET): $(OBJS)
	$(LD) $(GH_SDK)/build/crtprx.o $(OBJS) -o $(BUILD)/emberly_bgm.elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(BUILD)/emberly_bgm.elf -out=$(BUILD)/emberly_bgm.oelf --lib=$@ --paid 0x3800000000000011

TEST_DIR := $(BUILD)/test
test:
	@mkdir -p $(TEST_DIR)
	ffmpeg -loglevel error -y -f lavfi -i "sine=f=440:d=3:r=48000" -ac 2 -b:a 192k $(TEST_DIR)/a.mp3
	ffmpeg -loglevel error -y -f lavfi -i "sine=f=660:d=2:r=44100" -ac 2 -b:a 192k $(TEST_DIR)/b.mp3
	ffmpeg -loglevel error -y -f lavfi -i "sine=f=330:d=2:r=22050" -ac 1 -b:a 64k $(TEST_DIR)/c.mp3
	ffmpeg -loglevel error -y -f lavfi -i "sine=f=550:d=2:r=44100" -ac 2 -sample_fmt s32 -c:a flac $(TEST_DIR)/d.flac
	ffmpeg -loglevel error -y -f lavfi -i "sine=f=770:d=2:r=96000" -ac 1 -c:a pcm_s16le $(TEST_DIR)/e.wav
	ffmpeg -loglevel error -y -f lavfi -i "sine=f=440:d=2:r=48000" -af "pan=5.1|c0=c0|c1=c0|c2=c0|c3=c0|c4=c0|c5=c0" -c:a flac $(TEST_DIR)/f.flac
	cc -O1 -g -fsanitize=address,undefined -Wall -Isource source/bgm_core.c source/bgm_player.c source/bgm_pull.c test/bgm_test.c \
	   -lpthread -o $(TEST_DIR)/bgm_test
	$(TEST_DIR)/bgm_test $(TEST_DIR)

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
