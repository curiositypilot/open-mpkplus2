/* OPEN MPK4 app-level host tests: the real app (src/app*.c, midi.c, tempo.c, the UI and the music core) on a fake
 * board. Time is simulated: h_run() advances g_ms / g_ticks and runs main-loop passes the way main.c does. Inputs are
 * injected as the input layer's events; USB and DIN output is logged per message, with a USB FIFO of the real size
 * drained by a host that can stall, and a DIN queue drained at 31250 baud. Flash is a RAM model counting sectors. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "inputs.h"

enum { OUT_USB_ = 1, OUT_DIN_ = 2 };
typedef struct { uint32_t ms, t, dl; uint8_t out, n, b[3]; } mmsg_t;   /* ms: logged (DIN: last byte out); t: tick
                                                                     written (USB) or first byte out (DIN); dl: tick
                                                                     the USB host got it (0 = not yet) */
typedef struct { uint32_t t; uint8_t b; } dbyte_t;             /* a DIN byte and the tick it started on */
#define DLOG_MAX 400000
extern dbyte_t DLOG[DLOG_MAX];
extern int ndlog;
#define FLASH_LOG_MAX 100000
extern uint32_t flash_on_log[FLASH_LOG_MAX];   /* ticks the beat flash came on */
extern int nflash;
#define LCD_LOG_MAX 100000
extern uint32_t lcd_flushes[LCD_LOG_MAX];
extern int nlcd;
#define MLOG_MAX 200000
extern mmsg_t MLOG[MLOG_MAX];
extern int nmlog;

/* the receivers, from every note message as it leaves: sounding per output (0 USB, 1 DIN), channel and note; a
 * note-on for a note sounding (a duplicate) and a note-off for one not sounding (an orphan) counted */
extern uint8_t h_sounding[2][16][128];
extern int h_dups, h_orphans;

typedef struct { uint32_t ms; uint8_t n, b[64]; } sysex_t;   /* SysEx written to USB (the debug stream) */
#define SXLOG_MAX 4096
extern sysex_t SXLOG[SXLOG_MAX];
extern int nsxlog;

extern bool usb_host_reading;            /* false: the host stalls (the USB FIFO only fills) */
extern uint32_t usb_fifo_drops, din_drops;
extern uint32_t flash_sectors_written, flash_writes, flash_erases, flash_dirty, flash_free, erase_ticks;
extern uint32_t passes_per_ms;           /* main-loop passes per simulated ms (default 4) */

void h_power(bool wipe);                  /* power-up; wipe = empty flash (as after a firmware update) */
void h_boot(bool wipe);                   /* power-up, then the boot animation plays out (UI_BOOT_MS) */
extern uint8_t led_level[], led_flash[];   /* last level set per LED, and its level while the beat flash is on; pad p's
                                               red, green, blue: LEDs 3p .. 3p + 2; PLAY: LED_PLAY_ */
#define LED_PLAY_ 30
void h_run(uint32_t ms);                  /* passes_per_ms main-loop passes per ms; the 50 kHz tick between them */
void h_key(int k, bool down);             /* velocity 100 */
void h_btn(int b, bool down);
void h_press(int b);                      /* down, 30 ms, up, 30 ms */
void h_pad(int p, bool down);             /* velocity 100 */
void h_pad_v(int p, bool down, int vel);
void h_release_all(void);                 /* every key, pad and button still down let go */
void h_knob(int k, int ticks, int ms_per_tick);   /* a turn: `ticks` input-layer ticks, one every ms_per_tick */
void h_enc(int d);
void h_wheel(int w, int v);
void h_usb_in(uint8_t b);                 /* a byte from the USB host (MIDI in) */
uint32_t h_ms(void);
