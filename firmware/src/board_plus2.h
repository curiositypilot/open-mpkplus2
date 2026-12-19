/* OPEN MPK4, Plus II port: what differs on the Akai MPK mini Plus II (model AD43). board.h includes this when the
 * build defines BOARD_PLUS2 (make BOARD=plus2); the Mini IV build never sees it. Every number is from Akai's stock
 * 1.14 image; pins, stock addresses and what is still a GUESS: docs/hardware/plus2-hardware-map.md. Nothing here has
 * been checked on a unit yet: probe mode (probe.h, docs/plus2-tuning.md) collects the data that settles the guesses. */
#pragma once
#define BOARD_NAME "PLUS2"

/* ---- matrix: a 4-bit row address on PC13, PC14, PC15, PD2 (bit 0..3), 8 sense lines on PC0-7 (0 = closed).
 * Rows 0-9: keys, two contacts each (even row first contact, odd row second), position (row >> 1) * 8 + column.
 * Rows 10-12: buttons, idx (row - 10) * 8 + column. board.h calls the rows "lines". */
#define MX_LINES 13
#define MX_BTN_LINE0 10
#define MX_KEY(pos) (pos)            /* GUESS: position 0 is the lowest C, no reversal (stock 0x0800D50C) */

/* ---- LEDs: 64-bit shift-register chain (SPI1, active low), enable on PB9, one LED driven by PB7 (index 64).
 * SHIFT and LOOP are chain LEDs here (the Mini IV drives them from pins). */
enum { LED_CHAIN_BITS = 64, LED_GPIO = 64, LED_SHIFT = 0x3D, LED_LOOP = 0x3C, LED_COUNT = 65, LED_MAX = 32, NO_LED = 0xFF };
#define LED_EN_PIN 9                 /* PB9: chain enable ([M] role) */
#define LED_SPI_DIV SPI_MCLK_DIV_128 /* stock SPI1 ctrl1 0xC374 */

/* ---- encoder PC8/PC9, sustain pedal PA6 ---- */
#define ENC_AB_RAW() ((uint8_t)((GPIOC->idt >> 8) & 3))
#define PEDAL_PIN 6

/* ---- CV / gate: GATE out on PA7 (high = on), CV DAC on SPI3 (PC10 SCK, PC12 MOSI, PC11 chip select).
 * This build holds the gate off and the chip select idle and never talks to the DAC: CV comes with a later build. */

/* ---- USB / SysEx identity: stock is 09E8:0003, Akai product byte 0x03 ---- */
#define AKAI_PRODUCT 0x03
#define USB_PID 0x0003
#define USB_NAME "OPEN MPK P2"
