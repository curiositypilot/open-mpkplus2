/* OPEN MPK4 application linker script for the MPK mini Plus II (make BOARD=plus2): AT32F405-family MCU, 256 KiB flash,
 * behind the Akai bootloader. The Plus II counterpart of app.ld: the same sections and the same storage rules, with
 * the Plus II flash layout (docs/hardware/plus2-hardware-map.md section 10, tools/mpk4_layout.py board 'plus2').
 * 0x08000000-0x08000FFF  first-stage loader          (copied verbatim by mkimage, never written by us)
 * 0x08001000-0x08006FFF  Akai bootloader             (copied verbatim by mkimage, never written by us)
 * 0x08007000-0x0800CFFF  staged bootloader copy      (copied verbatim by mkimage)
 * 0x0800D000-0x0802AFFF  application                 (this script; the bootloader jumps to *(0x0800D004))
 * 0x0802B000-0x080367FF  STORAGE: our slots (storage.c). Inside the range the bootloader erases on every update
 *                        (C1: 0x7000-0x3EFFF); mkimage ships it erased
 * 0x08036800-0x08036FFF  sector holding the app-valid bytes 0x36FFE/F (mkimage copies the packet from stock)
 * 0x08037000-0x0803EFFF  stock app-data pages, unused by us (erased)
 * 0x0803F000-0x0803FFFF  settings backup, settings page + trailer (serials, wheel calibration): never written by us
 * The storage sits BELOW the app-valid sector, so nothing this firmware erases or programs is at or above 0x36800:
 * the app-valid bytes and the settings pages cannot be reached by a storage write (flash_op() refuses any address
 * outside [__storage_start, __storage_end)). 23 sectors of storage against the Mini IV's 25. */
MEMORY
{
  FLASH   (rx) : ORIGIN = 0x0800D000, LENGTH = 0x0802B000 - 0x0800D000
  STORAGE (r)  : ORIGIN = 0x0802B000, LENGTH = 0x08036800 - 0x0802B000
  RAM    (rwx) : ORIGIN = 0x20000000, LENGTH = 96K
}
_estack = ORIGIN(RAM) + LENGTH(RAM);
_stack_size = 0x1000;
PROVIDE(end = _ebss);

/* the only flash storage.c may erase or program; flash_op() refuses everything outside [start, end) */
__storage_start = ORIGIN(STORAGE);
__storage_end = ORIGIN(STORAGE) + LENGTH(STORAGE);
__sector = 0x800;                                  /* erase unit */
__boot_end = 0x0800D000;                           /* first stage + bootloader + staged copy */
__valid_sector = 0x08036800;                       /* the sector holding the app-valid bytes 0x36FFE/F */
__protected = 0x0803F000;                          /* settings backup + settings page, to the end of flash */
__erase_lo = 0x08007000;                           /* C1 erases [0x7000, 0x3F000) on every update */
__erase_hi = 0x0803F000;
ASSERT(__storage_start % __sector == 0 && __storage_end % __sector == 0, "storage must be whole 2 KiB sectors")
ASSERT(__storage_end > __storage_start, "storage is empty")
ASSERT(__storage_start >= __boot_end, "storage overlaps the bootloader or its staged copy (0x0000-0xCFFF)")
ASSERT(__storage_end <= __valid_sector,
       "Plus II: storage must end below the app-valid sector 0x36800 (nothing at or above it is ever written)")
ASSERT(__storage_end <= __protected, "storage overlaps the settings backup / settings page 0x3F000-0x3FFFF")
ASSERT(__storage_start >= __erase_lo && __storage_end <= __erase_hi,
       "storage outside the range every update erases (C1, 0x7000-0x3EFFF)")
ASSERT(__storage_start >= ORIGIN(FLASH) + LENGTH(FLASH) || __storage_end <= ORIGIN(FLASH),
       "storage overlaps the application")
ASSERT(ORIGIN(FLASH) + LENGTH(FLASH) <= __valid_sector, "the application must end below the app-valid sector")

ENTRY(Reset_Handler)
SECTIONS
{
  .isr_vector : { . = ALIGN(4); KEEP(*(.isr_vector)) } > FLASH
  .text : { *(.text*) *(.rodata*) KEEP(*(.init)) KEEP(*(.fini)) . = ALIGN(4); } > FLASH
  .ARM.exidx : { *(.ARM.exidx*) } > FLASH
  _sidata = LOADADDR(.data);
  .data : {
    . = ALIGN(4); _sdata = .;
    __ramfunc_start = .; *(.ramfunc*) . = ALIGN(4); __ramfunc_end = .;
    *(.data*) . = ALIGN(4); _edata = .;
  } > RAM AT > FLASH
  .bss (NOLOAD) : { . = ALIGN(4); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
  ._stack (NOLOAD) : { . = ALIGN(8); . = . + _stack_size; } > RAM
  ASSERT(ADDR(.isr_vector) == 0x0800D000, "vector table must be at 0x0800D000")
  ASSERT(_ebss + _stack_size <= _estack, "RAM overflow")
  __app_end = LOADADDR(.data) + SIZEOF(.data);
  ASSERT(__app_end <= __storage_start || ORIGIN(FLASH) >= __storage_end, "the application's bytes reach the storage")
}
