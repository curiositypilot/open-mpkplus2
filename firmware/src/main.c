/* OPEN MPK4: main loop. Flash is written only by storage.c, and only inside the region ld/app.ld gives it. */
#include "board.h"
#include "inputs.h"
#include "midi.h"
#include "app.h"
#include "diag.h"
#include "storage.h"
#include "probe.h"

void usb_init(void);

int main(void)
{
    bool hext = clock_init();
    board_init();
#ifdef PROBE_MODE
    if (probe_wanted()) probe_run(false);        /* raw data grabber (probe.h); never returns, unplug to leave */
#endif
    inputs_init();
    app_init(hext);
    usb_init();
    wdt_start();
    for (;;) {
        wdt_feed();
        midi_poll_in();
#ifdef PROBE_MODE
        if (probe_requested()) probe_run(true);  /* asked for by SysEx (probe.h); never returns */
#endif
        inputs_poll();
        app_poll();                              /* runs tud_task through the engine's MIDI flush (midi.h) */
        uint32_t c1 = cycles();
        storage_poll(app_quiet());               /* a sector erase only when nothing would be heard */
        diag_storage_time(cycles_us(cycles() - c1));
    }
}
