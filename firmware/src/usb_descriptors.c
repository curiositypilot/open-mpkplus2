/* OPEN MPK4: USB descriptors. Same IDs and interface layout as the stock app (hardware map section 11) so the tools
 * find the unit: IF0 vendor HID (the flasher's C4 mode probe), IF1/IF2 class-compliant USB-MIDI, one cable. */
#include "tusb.h"
#include "board.h"

enum { STR_LANG, STR_MANUFACTURER, STR_PRODUCT, STR_SERIAL, STR_PORT };
static const tusb_desc_device_t dev = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x09E8, .idProduct = 0x005D, .bcdDevice = FW_VERSION_BCD,
    .iManufacturer = STR_MANUFACTURER, .iProduct = STR_PRODUCT, .iSerialNumber = STR_SERIAL, .bNumConfigurations = 1 };
uint8_t const *tud_descriptor_device_cb(void) { return (uint8_t const *)&dev; }

/* the stock (and OPENMPK3) vendor HID report descriptor: page 0xFFA0, 32-byte IN and OUT reports, no report ID */
static const uint8_t hid_report[] = {
    0x06, 0xA0, 0xFF, 0x09, 0x01, 0xA1, 0x01, 0x09, 0x02, 0xA1, 0x00, 0x06, 0xA1, 0xFF, 0x09, 0x03, 0x09, 0x04,
    0x15, 0x18, 0x25, 0x7F, 0x35, 0x00, 0x45, 0xFF, 0x75, 0x08, 0x95, 0x20, 0x81, 0x02, 0x09, 0x05, 0x09, 0x06,
    0x15, 0x80, 0x25, 0x7F, 0x35, 0x00, 0x45, 0xFF, 0x75, 0x08, 0x95, 0x20, 0x91, 0x02, 0xC0, 0xC0 };
uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance) { (void)instance; return hid_report; }

enum { ITF_HID = 0, ITF_MIDI, ITF_MIDI_STREAMING, ITF_TOTAL };
#define MIDI_LEN (TUD_MIDI_DESC_HEAD_LEN + TUD_MIDI_DESC_JACK_LEN + TUD_MIDI_DESC_EP_LEN(1) * 2)
#define CFG_LEN  (TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN + MIDI_LEN)
static const uint8_t cfg[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_TOTAL, 0, CFG_LEN, 0x00, 100),
    TUD_HID_INOUT_DESCRIPTOR(ITF_HID, 0, HID_ITF_PROTOCOL_NONE, sizeof hid_report, 0x01, 0x81, 32, 1),
    /* the jacks carry a name, like stock, so hosts call the port "<product> MIDI Port" */
    TUD_MIDI_DESC_HEAD(ITF_MIDI, 0, 1),
    TUD_MIDI_DESC_JACK_DESC(1, STR_PORT),
    TUD_MIDI_DESC_EP(USB_MIDI_EP_OUT, 64, 1), TUD_MIDI_JACKID_IN_EMB(1),
    TUD_MIDI_DESC_EP(USB_MIDI_EP_IN, 64, 1), TUD_MIDI_JACKID_OUT_EMB(1),
};
TU_VERIFY_STATIC(sizeof cfg == CFG_LEN, "configuration length");
uint8_t const *tud_descriptor_configuration_cb(uint8_t i) { (void)i; return cfg; }

uint16_t const *tud_descriptor_string_cb(uint8_t idx, uint16_t langid)
{
    (void)langid;
    static uint16_t buf[33];
    char sn[17];
    const char *s;
    switch (idx) {
    case STR_LANG: buf[1] = 0x0409; buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | 4); return buf;
    case STR_MANUFACTURER: s = "OPEN MPK4"; break;
    case STR_PRODUCT: s = "OPEN MPK4"; break;
    case STR_SERIAL: unit_serial(sn); s = sn; break;       /* the unit's own serial, as stock */
    case STR_PORT: s = "MIDI Port"; break;
    default: return NULL;
    }
    uint8_t n = 0;
    for (; s[n] && n < 32; n++) buf[1 + n] = (uint8_t)s[n];
    buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return buf;
}

/* HID: the stock app answers only the mode probe 55 4F C4 with 55 49 E4 ("app running"); so do we */
void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t type, uint8_t const *b, uint16_t n)
{
    (void)report_id; (void)type;
    if (n >= 3 && b[0] == 0x55 && b[1] == 0x4F && b[2] == 0xC4) {
        uint8_t r[32] = { 0x55, 0x49, 0xE4 };
        tud_hid_n_report(instance, 0, r, sizeof r);
    }
}
uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t type, uint8_t *b, uint16_t n)
{
    (void)instance; (void)report_id; (void)type; (void)b; (void)n;
    return 0;
}
