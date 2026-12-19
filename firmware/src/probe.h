/* OPEN MPK4, Plus II port: probe mode, the raw data grabber for bring-up (docs/plus2-tuning.md).
 *
 * It uses the board layer and nothing else of the firmware: no app, no input decoding, no storage, no flash writes.
 * It streams what the hardware reads, as it reads it, over USB-MIDI SysEx, and shows the last change on the screen:
 *   matrix row bytes on change, every ADC channel x mux position on change, the encoder pins, the pedal pin,
 *   and twice a second a full snapshot. tools/plus2_probe.py records and decodes the stream.
 *
 * Ways in (built only with PROBE_MODE, which `make BOARD=plus2` sets):
 *   - hold any key or button while plugging in USB (SHIFT + UNDO together is Akai's update mode, not this)
 *   - the SysEx F0 7D 50 32 7F F7 while the firmware runs (tools/plus2_probe.py enter)
 *   - a PROBE_ALWAYS build (`make BOARD=plus2 PROBE=always`): probe mode on every power-on, the first image to flash
 * The way out is to unplug. It is never entered through a reset: a software reset lands in Akai's update mode.
 * Entered at power-on it runs before wdt_start(): no watchdog, so a hang stays on the screen instead of resetting in
 * a loop. Entered by SysEx the watchdog already runs and the loop feeds it.
 *
 * Stream, device to host: F0 7D 50 32 <type> <fields> F7, every field in 7-bit groups, most significant first.
 * ts = g_ticks, 20 us units, 5 groups; for MATRIX it is the tick of the scan that saw the change.
 *   01 HELLO    ts(5) protocol(1) board(1: 1 Mini IV, 2 Plus II) rows(1) adc channels(1) mux positions(1)
 *               version major(1) minor(1) messages dropped(3) matrix events dropped(2)      once a second
 *   02 MATRIX   ts(5) row(1) bits(2) changed(2)          bits: 1 = closed, bit n = sense line n
 *   03 ADC      ts(5) channel(1) mux(1) value(2)         12-bit, sent when it moved by the threshold or more
 *   04 ENC      ts(5) pins(1: B << 1 | A) count(2)       count: detents, 14-bit two's complement
 *   05 PEDAL    ts(5) level(1)                           pin level, 1 = open (pull-up)
 *   06 ADCSNAP  ts(5) then value(2) for every channel x mux position, channel first      twice a second
 *   07 MXSNAP   ts(5) then bits(2) for every row                                         twice a second
 * Host to device: F0 7D 50 32 <cmd> ... F7
 *   10 LED n level      light LED n (chain bit, or the pin LEDs after the chain) at 0..32; n = 7F: all of them
 *   12 THRESH hi lo     ADC change threshold (default 24 counts)
 *   7F                  enter probe mode (from the running firmware)
 * Akai's F0 47 <dev> <product> 74 ... F7 still resets into the update mode, as in the app. */
#pragma once
#include <stdbool.h>

#define PROBE_SYSEX_ID0 0x50         /* 'P' */
#define PROBE_SYSEX_ID1 0x32         /* '2' */
#define PROBE_CMD_ENTER 0x7F

bool probe_wanted(void);             /* at power-on, after board_init(): a key or button is held (or PROBE_ALWAYS) */
void probe_request(void);            /* from the running firmware: enter at the next main-loop pass */
bool probe_requested(void);
void probe_run(bool usb_up);         /* never returns. usb_up: usb_init() has already run */
