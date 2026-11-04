/* OPEN MPK4: main loop. Flash is written only by storage.c, and only inside the region ld/app.ld gives it. */
#include "board.h"
#include "inputs.h"
#include "midi.h"
#include "app.h"
#include "diag.h"
#include "storage.h"

void usb_init(void);

int main(void)
{
    bool hext = clock_init();
    board_init();
    inputs_init();
    app_init(hext);
    usb_init();
    wdt_start();
    for (;;) {
        wdt_feed();
        midi_poll_in();
        inputs_poll();
        app_poll();                              /* runs tud_task through the engine's MIDI flush (midi.h) */
        uint32_t c1 = cycles();
        storage_poll(app_quiet());               /* a sector erase only when nothing would be heard */
        diag_storage_time(cycles_us(cycles() - c1));
    }
}
