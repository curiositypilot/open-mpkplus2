/* OPEN MPK4: the UI engine. Renders the screen lab's six screens, the status strip, footer, track and knob popups,
 * mod-wheel meter and theme textures from a read-only view model (ui_model.h). Time is an argument, never read.
 *
 * Framebuffer: ONE 160 x 80 buffer (25 600 B) with a DMA handshake, not two. Call ui_frame() only while the LCD DMA
 * is idle (!lcd_busy()), then lcd_flush() if it returns true; the DMA then owns the buffer until it finishes.
 * Why: the RAM budget for screen + UI is 52 KiB. Two buffers (51 200 B) leave 2 KiB, less than the afterglow state
 * the phosphor themes need (2 bits per pixel = 3 200 B), so double buffering cannot hold the approved look. One
 * buffer + 3 200 B glow + ~40 B state = 28.8 KiB and frees 25 KiB for the engine.
 * Frame rate: a frame takes render + DMA in series. DMA of 25 600 B at 13.5 MHz SPI is 15.2 ms; rendering is
 * well under 2.6 ms (see firmware/test/ui: worst screen measured on the host, scaled to 216 MHz), so the period
 * stays under the 17.8 ms of the measured 56 fps. The CPU is free for MIDI and the engine while the DMA runs. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ui_model.h"

#define UI_STATUS_H 8        /* rows of the status strip (the beat dots, tempo and clock state), the first sent to the LCD */

void ui_init(void);
/* Advance the UI's own motion (popup timing, value chasing) to `now` (ms) and draw a frame into fb.
 * Returns false when the theme's frame-rate cap says no new frame is due (nothing was drawn). */
bool ui_frame(const ui_model_t *m, uint32_t now, uint16_t *fb);

/* Boot animation (ui_boot.c), drawn by ui_frame while m->boot.on, t = now - m->boot.t0 ms into it: dots assemble the
 * logo, a playhead sweeps it, it dissolves into the live screen. Over after UI_BOOT_MS (the app then clears boot.on). */
#define UI_BOOT_MS 1200
/* the sweep's light, 0..256, at the point num/den of the way across the logo, t ms into the animation: the pads light
 * from the same wave as the logo's dots, so screen and pads move together */
int ui_boot_light(uint32_t t, int num, int den);
