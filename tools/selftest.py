#!/usr/bin/env python3
"""Offline self-test of the MPK4 image gates, image builder and flash plan. Touches no device.

  python3 -I tools/selftest.py [--stock STOCK.bin]   (default: mpk4_layout.find_stock(); without one the checks that
                                                    need Akai's stock image are skipped)
  python3 -I tools/selftest.py --board plus2         the same checks with the MPK mini Plus II layout and device
                                                    gates, plus the wrong-board refusals (scripts/build-both.sh
                                                    runs both boards)

Checks that the stock image passes, that the layout table matches the bootloader's own code, that
every kind of tampered image is refused, that mkimage builds images that pass and refuses bad apps, and
that the flash plan keeps the device recoverable at every step.
"""
import argparse, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mpk4_layout as L  # noqa: E402
import mkimage  # noqa: E402
import mpk4_flash  # noqa: E402

FAILS = []

# what differs per board in the checks below; the mini4 column is upstream's numbers, unchanged
CASES = {
    'mini4': dict(stock_ver='v1.41', boot_byte=0x100, stage_byte=0x6100, sysex='f047005d740000f7',
                  above_valid=(0x39000, 0x3F000), valid_sector=(0x38000, 0x39000), staged=(0xB000, 0xC800),
                  stock_ports=['MPK mini IV MIDI Port', 'MPK mini IV DAW Port', 'MPK mini IV Plugin Port',
                               'MPK mini IV Software Control Port', 'IAC Driver Bus 1'],
                  ours='OPEN MPK4', fw_builds=[('build', 'openmpk4')], other='plus2', other_pid=0x0003),
    'plus2': dict(stock_ver='v1.14', boot_byte=0x1100, stage_byte=0x7100, sysex='f0470003740000f7',
                  above_valid=(0x37000, 0x3F000), valid_sector=(0x36000, 0x37000), staged=(0xC000, 0xD800),
                  stock_ports=['MPK mini Plus II MIDI Port', 'MPK mini Plus II DAW Port', 'IAC Driver Bus 1'],
                  ours='OPEN MPK P2',
                  fw_builds=[('build-plus2', 'openmpk-plus2'), ('build-plus2-probe', 'openmpk-plus2-probe')],
                  other='mini4', other_pid=0x005D),
}
B = CASES['mini4']


def check(name, cond, detail=''):
    print(f'  {"ok " if cond else "FAIL"} {name}' + (f'  ({detail})' if detail and not cond else ''))
    if not cond: FAILS.append(name)


def tampered(stock, fn, fix_checksum=True):
    b = bytearray(stock); fn(b)
    if fix_checksum: b[L.CHECKSUM:] = struct.pack('>H', L.sum16(b[:L.CHECKSUM]))
    return bytes(b)


def refused(img, needle, **kw):
    errs = L.validate(img, **kw)
    return any(needle in e for e in errs), errs


def synthetic_app(size=0x4000, sp=0x20010000):
    """A vector table plus filler shaped like a real app linked at this board's APP (content never executes).

    The reset stub loads the table's SP into MSP, which is what validate() requires: a 0x1000 link shift points the
    vector at the NOP filler instead, and is refused.
    """
    app = bytearray(b'\x00\xbf' * (size // 2))          # Thumb NOPs
    struct.pack_into('<II', app, 0, sp, L.BASE + L.APP + 0x200 | 1)
    if size >= 0x210:
        # ldr r0, [pc, #8]; msr msp, r0; the literal at +0xC is the table SP
        struct.pack_into('<HHH', app, 0x200, 0x4802, 0xF380, 0x8808)
        struct.pack_into('<I', app, 0x20C, sp)
    return bytes(app)


def stock_checks(stock):
    print('stock image')
    check('stock passes every gate', L.validate(stock) == [], L.validate(stock))
    check('stock checksum matches trailer', struct.unpack_from('>H', stock, L.CHECKSUM)[0] == L.sum16(stock[:L.CHECKSUM]))
    check('stock bootloader is a known one', L.KNOWN_STOCK_BOOT.get(L.boot_hash(stock)) == B['stock_ver'])
    for k, (got, want) in L.derive_from_bootloader(stock).items():
        check(f'bootloader code confirms {k} = {want:#010x}', got == want, f'code says {got:#010x}')

    print('tampered images are refused')
    cases = [
        ('bootloader byte changed', lambda b: b.__setitem__(B['boot_byte'], b[B['boot_byte']] ^ 1), 'genuine Akai bootloader'),
        ('staged copy byte changed', lambda b: b.__setitem__(B['stage_byte'], b[B['stage_byte']] ^ 1), 'staged slot'),
        ('staged marker changed', lambda b: b.__setitem__(L.STAGE_MARKER, 0x07), 'staged slot'),
        ('both halves replaced consistently', lambda b: (b.__setitem__(B['boot_byte'], b[B['boot_byte']] ^ 1),
                                                         b.__setitem__(B['stage_byte'], b[B['stage_byte']] ^ 1)), 'genuine Akai'),
        ('trailer PID changed', lambda b: b.__setitem__(L.VIDPID + 3, 0x49), 'VID/PID'),
        ('trailer VID changed', lambda b: b.__setitem__(L.VIDPID, 0x00), 'VID/PID'),
        ('version erased', lambda b: b.__setitem__(L.VERSION[1], 0xFF), 'version bytes'),
        ('app-valid byte erased', lambda b: b.__setitem__(L.APP_VALID[1], 0xFF), 'app-valid'),
        ('app SP outside SRAM', lambda b: struct.pack_into('<I', b, L.APP, 0x30000000), 'initial SP'),
        ('app reset vector even', lambda b: struct.pack_into('<I', b, L.APP + 4, L.BASE + L.APP + 0x200), 'reset vector'),
        ('app reset vector into bootloader', lambda b: struct.pack_into('<I', b, L.APP + 4, L.BASE + 0x51BD), 'reset vector'),
    ]
    if L.BOOT[0]:                                       # Plus II: a first-stage loader sits below the bootloader
        cases.append(('first-stage loader byte changed', lambda b: b.__setitem__(0x100, b[0x100] ^ 1), 'genuine Akai bootloader'))
    for name, fn, needle in cases:
        ok, errs = refused(tampered(stock, fn), needle)
        check(name, ok, errs)
    ok, errs = refused(tampered(stock, lambda b: b.__setitem__(0x20000, b[0x20000] ^ 1), fix_checksum=False), 'checksum')
    check('payload byte changed without fixing the checksum', ok, errs)
    other_layout = 0x03 if stock[L.LAYOUT_BYTE] != 0x03 else 0x02
    ok, errs = refused(tampered(stock, lambda b: b.__setitem__(L.LAYOUT_BYTE, other_layout)), 'layout byte',
                       allow_layout=stock[L.LAYOUT_BYTE])
    check('layout byte changed (would wipe user settings)', ok, errs)
    check('wrong size refused', L.validate(stock[:-16]) != [])

    print('mkimage')
    img = mkimage.build(stock, synthetic_app(), (0x02, 0x00))
    check('built image passes every gate', L.validate(img, allow_layout=stock[L.LAYOUT_BYTE]) == [])
    check('boot + staged copy byte-identical to stock', img[:L.STAGE[1]] == stock[:L.STAGE[1]])
    check('settings page keeps the stock serial/calibration header',
          img[L.LAST_PAGE:L.LAST_PAGE + L.PRESERVE_ALWAYS] == stock[L.LAST_PAGE:L.LAST_PAGE + L.PRESERVE_ALWAYS])
    check('version bytes set', img[L.VERSION[0]:L.VERSION[1] + 1] == b'\x02\x00')
    check('app-valid bytes not 0xFF', 0xFF not in img[L.APP_VALID[0]:L.APP_VALID[1] + 1])
    d0 = mkimage.data_range()[0]
    check('data pages erased by default', img[d0:L.PROTECTED[0]] == b'\xff' * (L.PROTECTED[0] - d0))
    rebuilt = mkimage.build(stock, stock[L.APP:L.APP_VALID[0] & ~(L.PKT - 1)],
                            (stock[L.VERSION[0]], stock[L.VERSION[1]]),
                            stock[mkimage.data_range()[0]:mkimage.data_range()[1]])
    same = [i for i in range(L.IMG_SIZE) if rebuilt[i] != stock[i]]
    check('stock app + data repacked reproduces the stock image', not same, f'{len(same)} bytes differ')
    for name, app, ver in [
        ('app too big', synthetic_app(size=(L.APP_VALID[0] & ~(L.PKT - 1)) - L.APP + 16), (2, 0)),
        ('app linked at the wrong address', bytes(struct.pack('<II', 0x20010000, 0x08008201)) + bytes(0x100), (2, 0)),
        ('app with SP outside SRAM', bytes(struct.pack('<II', 0x10000000, L.BASE + L.APP + 0x101)) + bytes(0x100), (2, 0)),
    ]:
        try:
            mkimage.build(stock, app, ver); check(name + ' refused', False, 'was accepted')
        except ValueError:
            check(name + ' refused', True)
    shifted = bytearray(synthetic_app())
    struct.pack_into('<I', shifted, 4, struct.unpack_from('<I', shifted, 4)[0] + 0x1000)
    try:
        mkimage.build(stock, bytes(shifted), (2, 0)); check('a 0x1000 link shift refused', False, 'was accepted')
    except ValueError as e:
        check('a 0x1000 link shift refused', 'different address' in str(e), str(e))
    try:
        mkimage.build(stock, synthetic_app(size=L.FW_STORAGE[0] - L.APP + 16), (2, 0), storage=L.FW_STORAGE)
        check('app reaching into the storage refused', False, 'was accepted')
    except ValueError:
        check('app reaching into the storage refused', True)
    img2 = mkimage.build(stock, synthetic_app(), (2, 0), storage=L.FW_STORAGE)
    check('storage region ships erased',
          img2[L.FW_STORAGE[0]:L.FW_STORAGE[1]] == b'\xff' * (L.FW_STORAGE[1] - L.FW_STORAGE[0]))

    print('flash plan')
    for label, im in (('stock', stock), ('built', img)):
        plan = L.flash_plan(im)
        tail = [o for o in plan if o >= L.LAST_PAGE]
        check(f'{label}: nothing below 0x{L.WRITE_MIN:05X} or in the protected page',
              all(o >= L.WRITE_MIN and not L.PROTECTED[0] <= o < L.PROTECTED[1] for o in plan))
        check(f'{label}: every staged last-page packet sent, commit packet last of them',
              sorted(tail) == list(range(L.LAST_PAGE, L.IMG_SIZE, L.PKT)) and tail[-1] == L.TAIL_PKT)
        check(f'{label}: app-valid packet is the very last write', plan[-1] == L.APP_VALID[0] & ~(L.PKT - 1))
        check(f'{label}: each packet once', len(plan) == len(set(plan)))
        skipped = [o for o in range(L.ERASE[0], L.PROTECTED[0], L.PKT) if o not in plan]
        check(f'{label}: only all-0xFF packets skipped', all(im[o:o + L.PKT] == b'\xff' * L.PKT for o in skipped))
        body = [o for o in plan[:-1] if o < L.LAST_PAGE]
        check(f'{label}: direct writes ascend (staged slot marker lands after the rest of the slot)', body == sorted(body))


def app_package_checks(stock):
    print('app package (app + version + storage, no Akai bytes)')
    app, ver, storage = synthetic_app(), (0x40, 0x07), L.FW_STORAGE
    pkg = L.pack_app(app, ver, storage)
    check('package round-trips', L.is_app_package(pkg) and L.unpack_app(pkg) == (app, ver, storage))
    check('a plain app binary is not taken for a package', not L.is_app_package(app))
    fs = L.footer_len(pkg)
    for name, bad, needle in [
        ('a damaged app byte', bytes([pkg[0x40] ^ 1]).join([pkg[:0x40], pkg[0x41:]]), 'sha256'),
        ('a truncated app', pkg[:0x100] + pkg[-fs:], 'truncated'),
        ('an unknown format', pkg[:-fs + 12] + b'\x09' + pkg[-fs + 13:], 'format')]:
        try:
            L.unpack_app(bad); check(f'package with {name} refused', False, 'was accepted')
        except ValueError as e:
            check(f'package with {name} refused', needle in str(e), e)
    me, other = L.BOARD, 'plus2' if L.BOARD == 'mini4' else 'mini4'
    L.use_board(other)
    try:
        foreign = L.pack_app(app, ver, L.FW_STORAGE)
        try:
            L.unpack_app(pkg); check(f'{me} package refused by {other}', False, 'was accepted')
        except ValueError as e:
            check(f'{me} package refused by {other}', 'not this board' in str(e), str(e))
    finally:
        L.use_board(me)
    try:
        L.unpack_app(foreign); check(f'{other} package refused by {me}', False, 'was accepted')
    except ValueError as e:
        check(f'{other} package refused by {me}', 'not this board' in str(e), str(e))
    if stock is None:
        print('  skipped: no stock image (assembling a package into a full image)')
        return
    img = mkimage.build(stock, app, ver, storage=storage)
    check('flasher assembles a package into the image mkimage builds from the same app',
          mpk4_flash.load_image_bytes(pkg, stock) == img)
    check('flasher takes "stock" as the stock image itself', mpk4_flash.load_image_bytes(None, stock) == stock)
    try:
        mpk4_flash.load_image_bytes(foreign, stock)
        check(f'flasher refuses a {other} package', False, 'was accepted')
    except SystemExit as e:
        check(f'flasher refuses a {other} package', 'not this board' in str(e.code), str(e.code))
    bad = bytearray(img)
    struct.pack_into('<I', bad, L.APP + 4, struct.unpack_from('<I', bad, L.APP + 4)[0] + 0x1000)
    bad[L.CHECKSUM:] = struct.pack('>H', L.sum16(bad[:L.CHECKSUM]))
    try:
        mpk4_flash.load_image_bytes(bytes(bad), stock)
        check('flasher refuses a full image linked 0x1000 off', False, 'was accepted')
    except SystemExit as e:
        check('flasher refuses a full image linked 0x1000 off', 'different address' in str(e.code), str(e.code))


class FakeHid:
    """Stands in for mpk4_flash.Dev: answers C4 with a canned reply and records every packet it is sent."""
    def __init__(self, reply): self.reply, self.sent, self.h = reply, [], self
    def xfer(self, pkt, timeout_ms=0): self.sent.append(bytes(pkt)); return self.reply
    def close(self): pass


def other_board_checks(stock, root):
    """Checks a second board adds: its firmware images, and that nothing meant for one board passes for the other."""
    me, other = L.BOARD, B['other']
    print(f'{L.MODEL}: wrong device, wrong mode, wrong image (fakes, no USB)')
    good = {'vendor_id': L.VID, 'product_id': L.PID, 'usage_page': 0xFFA0, 'interface_number': 0, 'path': b'a'}
    for name, devs in [
            (f'the other board (PID {B["other_pid"]:04x}) refused', [dict(good, product_id=B['other_pid'])]),
            ('another Akai product on the same PID (by its USB name) refused', [dict(good, product_string='MPK mini')]),
            ('both boards plugged in: only this board is picked, the other never',
             None)]:
        if devs is None:
            pick = mpk4_flash.select_hid([dict(good, product_id=B['other_pid'], path=b'x'), good])
            check(name, pick is good); continue
        try:
            mpk4_flash.select_hid(devs); check(name, False, 'was accepted')
        except SystemExit:
            check(name, True)
    for nm in L.PRODUCT_NAMES:
        check(f'unit named "{nm}" accepted', mpk4_flash.select_hid([dict(good, product_string=nm)])['product_string'] == nm)
    check('unit whose name the host does not report accepted (PID + HID usage page decide)',
          mpk4_flash.select_hid([dict(good, product_string='')]) is not None)
    # update mode keeps the USB ID of normal use: the C4 reply alone says which mode it is
    boot = FakeHid(b'UI' + bytes([0xF4, 0x01, 0x14]) + bytes(26) + b'\x01')
    app = FakeHid(b'UI' + bytes([0xE4]) + bytes(29))
    odd = FakeHid(b'UI' + bytes([0x00]) + bytes(29))
    check('C4 reply F4: bootloader, with the installed version', mpk4_flash.probe(boot) == ('bootloader', '01.14'))
    check('C4 reply E4: the app is running (same USB ID), not the bootloader', mpk4_flash.probe(app) == ('app', None))
    check('any other C4 reply: unknown, never taken for the bootloader', mpk4_flash.probe(odd)[0] == 'unknown')
    class Mute(FakeHid):
        def xfer(self, pkt, timeout_ms=0): self.sent.append(bytes(pkt)); raise TimeoutError('no reply from device')
    mute = Mute(b'')
    check('no C4 reply at all: silent, never taken for the bootloader', mpk4_flash.probe(mute) == ('silent', None))
    check('the mode probe sends C4 only (no erase, no write)',
          all(d.sent == [L.command(0xC4)] for d in (boot, app, odd, mute)))
    try:
        mpk4_flash.pick_midi_port(CASES[other]['stock_ports'] + [CASES[other]['ours']])
        check('the other board\'s MIDI ports refused', False, 'was accepted')
    except SystemExit:
        check('the other board\'s MIDI ports refused', True)

    def other_files():
        """(label, bytes) of the other board's stock image and built firmware, read with that board selected."""
        out = []
        L.use_board(other)
        try:
            try:
                found = L.find_stock()
            except L.StockError:
                found = None
            if found: out.append((f'{L.MODEL} stock image', found[1]))
            for folder, name in CASES[other]['fw_builds']:
                p = os.path.join(root, 'firmware', folder, name + '.bin')
                if os.path.exists(p): out.append((f'{L.MODEL} firmware image {name}.bin', open(p, 'rb').read()))
                p = os.path.join(root, 'firmware', folder, name + '_app_package.bin')
                if os.path.exists(p): out.append((f'{L.MODEL} app package {name}_app_package.bin', open(p, 'rb').read()))
        finally:
            L.use_board(me)
        return out

    print(f'{L.MODEL}: images')
    theirs = other_files()
    if not theirs: print(f'  skipped: no {CASES[other]["ours"]} stock image or build to try against these gates')
    for label, data in theirs:
        if L.is_app_package(data):
            if stock is None: continue
            try:
                mpk4_flash.load_image_bytes(data, stock); check(f'{label} refused by the flasher', False, 'was accepted')
            except SystemExit:
                check(f'{label} refused by the flasher', True)
        else:
            errs = L.validate(data, allow_layout=stock[L.LAYOUT_BYTE] if stock else None)
            check(f'{label} refused by the image gates', errs != [], 'passed every gate')
    if stock is None:
        print('  skip firmware image gates: no stock image'); return
    for folder, name in B['fw_builds']:
        fw = os.path.join(root, 'firmware', folder, name + '.bin')
        if not os.path.exists(fw):
            print(f'  skip {name}.bin: not built (make BOARD={me} in firmware/, scripts/build-both.sh builds all)'); continue
        img = open(fw, 'rb').read()
        errs = L.validate(img, allow_layout=stock[L.LAYOUT_BYTE])
        check(f'{name}.bin passes every flasher gate', errs == [], errs)
        check(f'{name}.bin version is outside Akai\'s 01.xx series', img[L.VERSION[0]] != stock[L.VERSION[0]])
        check(f'{name}.bin: bootloader, staged copy, app-valid packet and settings pages are the stock bytes',
              img[:L.APP] == stock[:L.APP] and
              img[L.APP_VALID[0] & ~(L.PKT - 1):L.APP_VALID[1] + 1] == stock[L.APP_VALID[0] & ~(L.PKT - 1):L.APP_VALID[1] + 1]
              and img[L.PROTECTED[0]:L.LAST_PAGE + L.PRESERVE_ALWAYS] == stock[L.PROTECTED[0]:L.LAST_PAGE + L.PRESERVE_ALWAYS])
        sp, rv = struct.unpack_from('<II', img, L.APP)
        check(f'{name}.bin: reset vector inside the app region, below the storage',
              L.BASE + L.APP < rv < L.BASE + L.FW_STORAGE[0] and rv & 1, f'{rv:#010x}')
        check(f'{name}.bin: storage region and everything up to the app-valid packet ships erased',
              set(img[L.FW_STORAGE[0]:L.APP_VALID[0] & ~(L.PKT - 1)]) == {0xFF})
        plan = L.flash_plan(img)
        check(f'{name}.bin flash plan: nothing below 0x{L.WRITE_MIN:05X}, nothing in the protected page, app-valid last',
              all(o >= L.WRITE_MIN and not L.PROTECTED[0] <= o < L.PROTECTED[1] for o in plan)
              and plan[-1] == L.APP_VALID[0] & ~(L.PKT - 1))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--stock', help='the stock image (default: mpk4_layout.find_stock())')
    L.add_board_arg(ap)
    a = ap.parse_args()
    L.use_board(a.board)
    global B
    B = CASES[a.board]
    if a.board != 'mini4':
        print(f'board: {a.board} ({L.MODEL}, USB {L.VID:04X}:{L.PID:04X}, app at 0x{L.BASE + L.APP:08X})')
    try:
        found = L.find_stock(a.stock)
    except L.StockError as e:
        check('stock image found is the genuine one', False, e)
        found = None
    stock = found[1] if found else None
    if stock is not None:
        print(f'stock image: {found[0]}')
        stock_checks(stock)
    elif not FAILS:
        print('skipped: no stock image (stock gates, mkimage, flash plan; tools/fetch_stock.py gets it)')
    print('storage region rules (firmware/ld/app.ld ASSERTs, mpk4_layout.storage_errors)')
    app_end = L.APP + 0x14000
    slo, shi = L.FW_STORAGE
    check('a region between the app and the app-valid sector passes', L.storage_errors(slo, shi, app_end) == [])
    check('a region above the app-valid sector, below the settings pages, passes',
          L.storage_errors(*B['above_valid'], app_end) == [])
    for name, lo, hi, needle in [
        ('half sector', slo + 0x400, shi, 'whole'),
        ('the app-valid sector', *B['valid_sector'], 'app-valid'),
        ('the settings pages', 0x3E000, 0x3F800, 'settings'),
        ('the staged bootloader copy', *B['staged'], 'bootloader'),
        ('the application', app_end - 0x800, shi, 'application'),
        ('empty', 0x30000, 0x30000, 'empty')]:
        errs = L.storage_errors(lo, hi, app_end)
        check(f'region over {name} refused', any(needle in e for e in errs), errs)
    try:
        mkimage.parse_version('FF.00'); check('version 0xFF refused', False)
    except ValueError:
        check('version 0xFF refused', True)
    app_package_checks(stock)
    print('packets')
    p = L.c2_packet(0x38FF0, bytes(range(16)))
    check('C2 packet layout', p[:7] == bytes.fromhex('554fc200038ff0') and p[8] == (0x38FF0 >> 4) & 0x3F
          and p[9:25] == bytes(range(16)) and p[30:32] == struct.pack('>H', sum(range(16))))
    check('SysEx update-mode entry bytes', L.SYSEX_ENTER_UPDATE.hex() == B['sysex'])

    print('device selection (fake enumerations, no USB)')
    good = {'vendor_id': L.VID, 'product_id': L.PID, 'usage_page': 0xFFA0, 'interface_number': 0, 'path': b'a'}
    check(f'{L.MODEL} HID interface selected', mpk4_flash.select_hid([good]) is good)
    for name, devs in [('mk3 (PID 0049) refused', [dict(good, product_id=0x0049)]),
                       ('no device refused', []),
                       ('MIDI-only interface refused', [dict(good, usage_page=0x0001, interface_number=2)]),
                       ('two units refused', [good, dict(good, path=b'b', serial_number='X')])]:
        try:
            mpk4_flash.select_hid(devs); check(name, False, 'was accepted')
        except SystemExit:
            check(name, True)

    print('MIDI port selection (fake port lists)')
    stock_ports, ours = B['stock_ports'], B['ours']
    check('stock firmware: its MIDI Port picked', mpk4_flash.pick_midi_port(stock_ports) == stock_ports[0])
    check(f'{ours} firmware: its port picked', mpk4_flash.pick_midi_port([f'{ours} MIDI Port', 'IAC Driver Bus 1'])
          == f'{ours} MIDI Port')
    check(f'{ours} firmware, host without jack names: picked', mpk4_flash.pick_midi_port([ours]) == ours)
    for name, ports in [('no unit refused', ['IAC Driver Bus 1']),
                        ('two units refused', [stock_ports[0], f'{ours} MIDI Port'])]:
        try:
            mpk4_flash.pick_midi_port(ports); check(name, False, 'was accepted')
        except SystemExit:
            check(name, True)

    print('OPEN MPK4 firmware')
    root = os.path.join(HERE, '..')
    lab = open(os.path.join(root, 'docs/ui/screen-lab/index.html')).read()
    glyphs = {k.strip("'"): v for k, v in re.findall(r"(\w|'[^']')\s*:\s*'([01]{15})'",
                                                     re.search(r'const F = \{(.*?)\};', lab, re.S).group(1))}
    want = [sum(1 << i for i, b in enumerate(glyphs.get(chr(c)) or glyphs.get(chr(c).upper()) or '') if b == '1')
            for c in range(0x20, 0x7F)]
    gfx = open(os.path.join(root, 'firmware', 'src', 'gfx.c')).read()
    got = [int(x, 16) for x in re.findall(r'0x([0-9A-F]{4})', re.search(r'FONT3x5\[95\] = \{(.*?)\};', gfx, re.S).group(1))]
    check('gfx.c 3x5 font is the screen lab font, glyph for glyph', got == want,
          f'differs at {[chr(0x20 + i) for i, (a, b) in enumerate(zip(got, want)) if a != b]}')
    # the clock listener's figures, on a made-up 120 BPM run: one tick 14 ms late, clicks 0.5 ms behind their beats
    import mpk4_clock
    per = 60 / 120 / 24
    ev = [(0.0, 0xFA, 0, 0)] + [(0.001 + k * per + (0.014 if k == 50 else 0), 0xF8, 0, 0) for k in range(480)]
    ev += [(0.001 + b * 24 * per + 0.0005, 0x99, 76, 100) for b in range(20)]
    ev.sort(key=lambda e: e[0])
    r = mpk4_clock.analyse(ev)
    check('clock listener: tempo, the late tick, the gap, the click offset',
          abs(r['bpm'] - 120) < 0.01 and 13.5 < r['late_ms'][1] < 14.5 and abs(r['gap_ms'][1] - (per * 1000 + 14)) < 0.1
          and abs(r['click_ms'][0] - 0.5) < 0.01 and r['transport'][0][1] == 'Start', r)
    import mpk4_inputs
    cnames = re.findall(r'"([^"]*)"', re.search(r'BTN_NAMES\[N_BUTTONS\] = \{(.*?)\};',
                        open(os.path.join(root, 'firmware', 'src', 'inputs.c')).read(), re.S).group(1))
    check('listener button names = firmware button names', cnames == mpk4_inputs.BTN_NAMES)
    mh = open(os.path.join(root, 'firmware', 'src', 'midi.h')).read()
    ctypes = {int(v, 16) for v in re.findall(r'DBG_(?!CMD_)\w+ = (0x[0-9A-F]{2})', mh)}
    check('listener knows every debug type the firmware defines', ctypes == set(mpk4_inputs.TYPES))
    ccmds = {k.lower(): int(v, 16) for k, v in re.findall(r'DBG_CMD_STORAGE_(\w+) = (0x[0-9A-F]{2})', mh)}
    check('listener storage commands = firmware command bytes', ccmds == mpk4_inputs.STORAGE_CMDS, ccmds)
    sh = open(os.path.join(root, 'firmware', 'src', 'storage.h')).read()
    enum = re.search(r'typedef enum \{(.*?)\} storage_result_t;', sh, re.S).group(1)
    codes = sorted(-int(v) for v in re.findall(r'STORAGE_\w+ = (-?\d+)', enum))
    check('listener has a name for every storage result (0..n from storage.h, then midi.h\'s read-back mismatch)',
          codes == list(range(len(codes))) and len(mpk4_inputs.STORAGE_RESULTS) == len(codes) + 1, codes)
    widths_c = {int(t, 16): sum(int(x) for x in re.findall(r'\((\d+)', body))
                for t, body in re.findall(r'DBG_\w+ = (0x[0-9A-F]{2}),\s*/\*(.*?)\*/', mh, re.S)}
    check('listener field widths match the firmware (7-bit groups per message)',
          all(widths_c[t] == sum(w) for t, (_, w) in mpk4_inputs.TYPES.items()),
          {t: (widths_c[t], sum(w)) for t, (_, w) in mpk4_inputs.TYPES.items() if widths_c[t] != sum(w)})
    check('listener decodes a key event', mpk4_inputs.describe(0x11, mpk4_inputs.fields([12, 60, 1, 100, 2, 64, 0],
          mpk4_inputs.TYPES[0x11][1])).startswith('key 12 (C4, note 60) ON velocity 100, contact time 6.40 ms'))
    wsrc = open(os.path.join(root, 'firmware', 'core', 'wheelfx.c')).read()
    cfx = re.findall(r'\[WFX_\w+\]\s*=\s*\{\s*"(\w+)"', wsrc)
    check('listener wheel effect names = firmware catalogue (wheelfx.c WFX, in order)', cfx == mpk4_inputs.WFX_NAMES, cfx)
    st = mpk4_inputs.describe(0x02, mpk4_inputs.fields([0, 0, 9] + [0] * 26 + [2, 3, 90, 0, 0, 5], mpk4_inputs.TYPES[0x02][1]))
    old = mpk4_inputs.describe(0x02, mpk4_inputs.fields([0, 0, 9] + [0] * 26, mpk4_inputs.TYPES[0x02][1]))
    check('listener decodes STATUS with the wheel state (and a 40.06 STATUS without it)',
          st.endswith('track 3 wheel SHIMMER at 90/127; note fixes 5') and old.startswith('up 9 s') and 'track' not in old, (st, old))
    check('listener decodes WHEELFX', mpk4_inputs.describe(0x1B, [1, 7]) == 'track 2 wheel effect DENSITY')
    import mpk4_notecheck
    r = mpk4_notecheck.analyse([
        '       5 WHEELFX  track 1 wheel effect DENSITY',
        '    1000 STATUS   up 1 s, ...; track 1 wheel DENSITY at 90/127; note fixes 0',
        '    1001 MIDI     MIDI note on  ch 1 C4 (60) velocity 100', '    1002 MIDI     MIDI note on  ch 1 C4 (60) velocity 100',
        '    1003 MIDI     MIDI note off ch 1 C4 (60)', '    1004 MIDI     MIDI note off ch 1 C4 (60)',
        '    1005 MIDI     MIDI note off ch 1 D4 (62)',
        '    2000 STATUS   up 2 s, ...; track 1 wheel DENSITY at 0/127; note fixes 0',
        '    2001 MIDI     MIDI note off ch 1 E4 (64)'])
    check('note check: duplicates and orphans put down to the effect playing (or the wheel at rest)',
          r['dups'] == 1 and r['orphans'] == 2 and dict(r['by_effect']) == {'DENSITY': [1, 1], 'wheel at rest': [0, 1]} and
          not r['open'] and r['first'] == 5 and r['last'] == 2001, (r['dups'], r['orphans'], dict(r['by_effect'])))
    fw = os.path.join(root, 'firmware', 'build', 'openmpk4.bin')
    if a.board != 'mini4':
        other_board_checks(stock, root)
    elif stock is None:
        print('  skip firmware image gates: no stock image')
    elif os.path.exists(fw):
        img = open(fw, 'rb').read()
        check('firmware image passes every flasher gate', L.validate(img, allow_layout=stock[L.LAYOUT_BYTE]) == [],
              L.validate(img, allow_layout=stock[L.LAYOUT_BYTE]))
        check('firmware image version is outside Akai\'s 01.xx series',
              img[L.VERSION[0]] != stock[L.VERSION[0]], f'version {img[L.VERSION[0]]:02X}.{img[L.VERSION[1]]:02X}')
    else:
        print('  skip firmware image gates: firmware/build/openmpk4.bin not built (run make in firmware/)')

    print(f'\n{"ALL PASSED" if not FAILS else f"{len(FAILS)} FAILED"}')
    sys.exit(1 if FAILS else 0)


if __name__ == '__main__':
    main()
