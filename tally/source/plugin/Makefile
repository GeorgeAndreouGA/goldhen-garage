# Tally tracker (GoldHEN plugin): tally_tracker.prx
#   make     needs OO_PS4_TOOLCHAIN (OpenOrbis 0.5.x) and GOLDHEN_SDK (a built GoldHEN_Plugins_SDK, see ../README or the top of this file)
#
# GoldHEN_Plugins_SDK: git clone https://github.com/GoldHEN/GoldHEN_Plugins_SDK, then plain `make` in it (not make -j).

TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
GH_SDK    := $(GOLDHEN_SDK)
BUILD     := build
TARGET    := $(BUILD)/tally_tracker.prx

SOURCES   := source/main.c
OBJS      := $(patsubst source/%.c,$(BUILD)/%.o,$(SOURCES))

CC        := clang
LD        := ld.lld
# -mstackrealign: an older playtime plugin crashed games from a misaligned stack
CFLAGS    := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -mstackrealign -c -Wall -D__USE_KLOG__ \
             -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I$(GH_SDK)/include -Isource
LIBS      := -lGoldHEN_Hook -lkernel -lSceLibcInternal -lSceSysmodule
LDFLAGS   := -m elf_x86_64 -pie --script $(BUILD)/link.x -e _init --eh-frame-hdr -L$(TOOLCHAIN)/lib -L$(GH_SDK) $(LIBS)

all: tally_tracker.prx

tally_tracker.prx: $(TARGET)
	cp $(TARGET) $@

$(BUILD)/%.o: source/%.c
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<

# The same patched script and check as the app (see ../Makefile): data outside .data would be zero on the console.
$(BUILD)/link.x: $(TOOLCHAIN)/link.x Makefile
	@mkdir -p $(BUILD)
	sed 's/\*(\.data)$$/*(.data .data.*)/' $< > $@

$(TARGET): $(OBJS) $(BUILD)/link.x ../tools/check_oelf.py
	$(LD) $(GH_SDK)/build/crtprx.o $(OBJS) -o $(BUILD)/tally_tracker.elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(BUILD)/tally_tracker.elf -out=$(BUILD)/tally_tracker.oelf --lib=$@ --paid 0x3800000000000011
	python3 ../tools/check_oelf.py $(BUILD)/tally_tracker.elf $(BUILD)/tally_tracker.oelf || { rm -f $@; exit 1; }

clean:
	rm -rf $(BUILD) tally_tracker.prx

.PHONY: all clean
