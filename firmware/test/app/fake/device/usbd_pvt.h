/* Host stand-in for TinyUSB's endpoint state (test/app): the fake USB port of fake_hw.c. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
bool usbd_edpt_busy(uint8_t rhport, uint8_t ep_addr);
