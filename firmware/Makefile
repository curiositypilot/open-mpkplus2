# OPEN MPK4 firmware build. Same layout as the OPENMPK3 firmware.
#
# Vendored libraries (exact versions; update both the files and these lines together):
#   lib/tinyusb       TinyUSB 0.21.0, commit dae3f9a366bfcddbf9dcf1b48d7500286a849539 (github.com/hathach/tinyusb),
#                     src/ only, portable/ trimmed to synopsys/dwc2, classes trimmed to hid + midi. MIT (LICENSE).
#   lib/at32f402_405  ArteryTek AT32F402_405 firmware library v2.1.5, commit 5dd9d55a2ce9ffa8fe0cb2652ac142920f2094a3
#                     (github.com/ArteryTek/AT32F402_405_Firmware_Library): CMSIS core + device headers, driver
#                     headers, the driver sources used below. BSD-3-Clause (LICENSE).
#
# VERSION is the BCD firmware version: trailer bytes 0x3FFF6/7 (shown by the bootloader, returned by C4), USB
# bcdDevice and the identity reply. Akai's own firmware is 01.xx; OPEN MPK4 uses major 40: 40.01 was the bring-up,
# 40.02 the first playable firmware, 40.03 the first fix batch, 40.04 the boot animation, 40.05 live re-voice, wheel UX, timer clock, 40.06 nine-effect wheel picker, per-track effects, latch on keys, 40.07 note output rule, per-track sound, GLIDE curve.
# BOARD picks the hardware: mini4 (the MPK mini IV, upstream's target, the default) or plus2 (the MPK mini Plus II:
# src/board_plus2.h, ld/app_plus2.ld, tools/mpk4_layout.py board 'plus2'). Each board has its own build folder and
# image name, so both can be built side by side: scripts/build-both.sh. PROBE=always (plus2) builds the image that
# starts in probe mode on every power-on (src/probe.h).
BOARD  ?= mini4
ifeq ($(BOARD),mini4)
TARGET  = openmpk4
BUILD   = build
LDSCRIPT = ld/app.ld
BOARD_DEFS =
else ifeq ($(BOARD),plus2)
ifeq ($(PROBE),always)
TARGET  = openmpk-plus2-probe
BUILD   = build-plus2-probe
BOARD_DEFS = -DBOARD_PLUS2 -DPROBE_MODE -DPROBE_ALWAYS
else
TARGET  = openmpk-plus2
BUILD   = build-plus2
BOARD_DEFS = -DBOARD_PLUS2 -DPROBE_MODE
endif
LDSCRIPT = ld/app_plus2.ld
else
$(error BOARD must be mini4 or plus2, not '$(BOARD)')
endif
export OPENMPK_BOARD = $(BOARD)
CROSS   = arm-none-eabi-
CC      = $(CROSS)gcc
OBJCOPY = $(CROSS)objcopy
SIZE    = $(CROSS)size
TUSB    = lib/tinyusb/src
AT32    = lib/at32f402_405
VERSION ?= 40.07
FW_BCD  = 0x$(subst .,,$(VERSION))

SRCS = $(wildcard src/*.c) $(wildcard src/ui/*.c) $(wildcard core/*.c) \
       $(TUSB)/tusb.c $(TUSB)/common/tusb_fifo.c $(TUSB)/device/usbd.c \
       $(TUSB)/class/midi/midi_device.c $(TUSB)/class/hid/hid_device.c \
       $(TUSB)/portable/synopsys/dwc2/dcd_dwc2.c $(TUSB)/portable/synopsys/dwc2/dwc2_common.c \
       $(AT32)/cmsis/system_at32f402_405.c \
       $(addprefix $(AT32)/drivers/src/at32f402_405_,crm.c gpio.c dma.c adc.c spi.c tmr.c usart.c misc.c pwc.c)
INC  = -Isrc -Icore -I$(TUSB) -I$(AT32)/cmsis -I$(AT32)/drivers/inc
# AT32F405RCT7: 256 KiB flash, 64-pin (PC0-PC15, PD2, PF4-PF7 are bonded); hardware map section 1
DEFS = -DAT32F405RCT7 -DCFG_TUSB_MCU=OPT_MCU_AT32F402_405 -DFW_VERSION_BCD=$(FW_BCD) $(BOARD_DEFS)
ARCH = -mcpu=cortex-m4 -mthumb -mfloat-abi=soft
CFLAGS = $(ARCH) -Os -g -std=gnu11 -Wall -Wextra -Wno-unused-parameter -ffunction-sections -fdata-sections \
         $(DEFS) -MMD -MP $(INC)
LDFLAGS = $(ARCH) -T $(LDSCRIPT) -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map -Wl,--no-warn-rwx-segments \
          --specs=nano.specs --specs=nosys.specs -nostartfiles
OBJS = $(patsubst %.c,$(BUILD)/%.o,$(SRCS))

# `make` always builds the app package (the app + its version and storage region: no Akai bytes, what a public release
# ships) and, when Akai's stock image is on this computer (tools/fetch_stock.py, or backup/firmware/ in a private
# checkout), the full 256 KiB image the flasher writes. A stock file that is there but not genuine fails the build.
STOCK_STATUS := $(shell cd .. && python3 -I tools/mkimage.py --find-stock >/dev/null 2>&1; echo $$?)
ifeq ($(STOCK_STATUS),1)
all: $(BUILD)/$(TARGET)_app_package.bin
	@echo "no stock image: built the app package only (python3 tools/fetch_stock.py, then make, for the full image)"
else
all: $(BUILD)/$(TARGET)_app_package.bin $(BUILD)/$(TARGET).bin
endif
# vendor code is built with its own warnings off: -Wall -Wextra applies to src/ only
$(BUILD)/lib/%.o: lib/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -w -c $< -o $@
$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/$(TARGET).elf: $(OBJS) $(LDSCRIPT)
	$(CC) $(LDFLAGS) $(OBJS) -o $@
	$(SIZE) $@
$(BUILD)/$(TARGET)_app.bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@
STORAGE_RANGE = $$($(CROSS)nm firmware/$(BUILD)/$(TARGET).elf | awk '$$3 == "__storage_start" { a = $$1 } $$3 == "__storage_end" { b = $$1 } END { print a, b }')
$(BUILD)/$(TARGET)_app_package.bin: $(BUILD)/$(TARGET)_app.bin ../tools/mkimage.py ../tools/mpk4_layout.py
	cd .. && python3 -I tools/mkimage.py firmware/$< firmware/$@ --app-package --version $(VERSION) --storage $(STORAGE_RANGE)
# full 256 KiB image: stock bootloader + staged copy, app, app-valid packet, settings page and trailer
$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET)_app.bin ../tools/mkimage.py ../tools/mpk4_layout.py
	cd .. && python3 -I tools/mkimage.py firmware/$< firmware/$@ --version $(VERSION) --storage $(STORAGE_RANGE)

-include $(OBJS:.o=.d)

# UI engine on the computer: frames of every screen/theme/animation as PNG + frames.js, then a pixel compare with
# the screen lab's renderer (docs/ui/screen-lab/index.html?compare shows them side by side)
# (the harness fills the wheel views from the core's effect catalogue, as the app does)
UI_SRCS = src/gfx.c $(wildcard src/ui/*.c)
ui-host:
	@mkdir -p $(BUILD) test/ui/out
	cc -std=gnu11 -O2 -Wall -Wextra -Isrc -Icore -o $(BUILD)/ui_host test/ui/harness.c $(UI_SRCS) core/wheelfx.c
	$(BUILD)/ui_host test/ui/out
	node test/ui/compare.mjs test/ui/out/frames.js ../docs/ui/screen-lab/index.html
# the same engine playing scripted scenes at 60 fps, raw frames for the site's GIFs (tools/make_media.py)
ANIM_OUT ?= $(BUILD)/anim
ui-anim:
	@mkdir -p $(BUILD) $(ANIM_OUT)
	cc -std=gnu11 -O2 -Wall -Wextra -Isrc -Icore -o $(BUILD)/ui_host test/ui/harness.c $(UI_SRCS) core/wheelfx.c
	$(BUILD)/ui_host --anim $(ANIM_OUT)

# host tests of the hardware-free music core (core/), built with the host compiler; then the app-level tests (the real
# app, MIDI out, tempo and UI on a fake board: test/app/harness.h); then the core is compiled for the target once (no
# code kept) so its RAM budget asserts check the real target sizes. The Plus II also runs its wheels through the real
# input layer with the raw traces measured on the unit (test/inputs/test_wheels.c), and its pads with the hits recorded
# there (test/inputs/test_pads.c)
APP_SRCS = src/app.c src/app_view.c src/app_store.c src/app_voice.c src/app_wheel.c src/app_menu.c src/tempo.c src/midi.c src/gfx.c $(wildcard src/ui/*.c) core/*.c
test:
	@mkdir -p $(BUILD)
	cc -O2 -std=c11 -Wall -Wextra -Icore test/*.c core/*.c -o $(BUILD)/test_core -lm && $(BUILD)/test_core
	cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Itest/app/fake -Itest/app -Isrc -Icore -DFW_VERSION_BCD=$(FW_BCD) $(filter-out -DPROBE_MODE -DPROBE_ALWAYS,$(BOARD_DEFS)) \
	  test/app/*.c $(APP_SRCS) -o $(BUILD)/test_app -lm && $(BUILD)/test_app
ifeq ($(BOARD),plus2)
	cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Itest/app/fake -Isrc -Icore -DBOARD_PLUS2 \
	  test/inputs/test_wheels.c src/inputs.c core/wheelfx.c core/theory.c -o $(BUILD)/test_wheels -lm && $(BUILD)/test_wheels
	cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Itest/app/fake -Isrc -Icore -DBOARD_PLUS2 \
	  test/inputs/test_pads.c src/inputs.c core/wheelfx.c core/theory.c -o $(BUILD)/test_pads -lm && $(BUILD)/test_pads
endif
	$(CC) $(ARCH) -std=gnu11 -Wall -Wextra -Icore -fsyntax-only core/*.c

# probe mode on the host: the real probe loop against a scripted board, its stream decoded by tools/plus2_probe.py
test-probe:
	@mkdir -p $(BUILD)
	cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Itest/app/fake -Isrc -Icore -DFW_VERSION_BCD=$(FW_BCD) -DBOARD_PLUS2 -DPROBE_MODE \
	  test/probe/test_probe.c src/probe.c src/gfx.c -o $(BUILD)/test_probe -lm && $(BUILD)/test_probe $(BUILD)/probe_stream.bin
	python3 -I ../tools/plus2_probe.py check-stream $(BUILD)/probe_stream.bin
	cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Itest/app/fake -Isrc -Icore -DFW_VERSION_BCD=$(FW_BCD) -DBOARD_PLUS2 -DPROBE_MODE \
	  -DSTALL_TEST test/probe/test_probe.c src/probe.c src/gfx.c -o $(BUILD)/test_probe_stall -lm && $(BUILD)/test_probe_stall

clean:
	rm -rf $(BUILD)
.PHONY: all test clean ui-host ui-anim
