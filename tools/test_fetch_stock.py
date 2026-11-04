#!/usr/bin/env python3
"""Offline tests of tools/fetch_stock.py: no network, no device.

  python3 -I tools/test_fetch_stock.py [--fixtures DIR]

Synthetic installers (xar + gzip cpio, built here) cover the container handling and every refusal. Tests that need
Akai's files skip when they are absent: the stock image (mpk4_layout.find_stock()), and the real installer pieces
(DIR, default backup/firmware/sic-*/xar-parts/ in this checkout: toc.xml and FirmwareContent.pkg/Payload, as the
range download fetches them).
"""
import argparse, glob, gzip, hashlib, os, struct, sys, tempfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mpk4_layout as L  # noqa: E402
import fetch_stock as F  # noqa: E402

FAILS, SKIPS = [], []


def check(name, cond, detail=''):
    print(f'  {"ok " if cond else "FAIL"} {name}' + (f'  ({detail})' if detail and not cond else ''))
    if not cond: FAILS.append(name)


def skip(name, why):
    print(f'  skip {name}: {why}'); SKIPS.append(name)


def refused(fn, needle):
    try:
        fn()
    except F.FetchError as e:
        return needle in str(e), str(e)
    return False, 'was accepted'


def cpio_odc(files):
    out = b''
    for i, (name, data) in enumerate(list(files.items()) + [('TRAILER!!!', b'')]):
        n = name.encode() + b'\0'
        mode = 0o100644 if name != 'TRAILER!!!' else 0
        out += (b'070707' + b'%06o' % 0 + b'%06o' % i + b'%06o' % mode + b'%06o' % 0 * 4 + b'%011o' % 0 +
                b'%06o' % len(n) + b'%011o' % len(data)) + n + data
    return out


def cpio_newc(files):
    pad = lambda b: b + b'\0' * (-len(b) % 4)
    out = b''
    for i, (name, data) in enumerate(list(files.items()) + [('TRAILER!!!', b'')]):
        n = name.encode() + b'\0'
        mode = 0o100644 if name != 'TRAILER!!!' else 0
        fields = [i, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(n), 0]
        out += pad(b'070701' + b''.join(b'%08X' % v for v in fields) + n) + pad(data)
    return out


def xar(member, member_name='Payload', component='ExampleFirmwareContent.pkg', gzip_member=False, tamper=None):
    """A minimal xar: header, zlib TOC (sha1 at heap 0), one component directory holding `member`."""
    stored = zlib.compress(member) if gzip_member else member
    enc = 'application/x-gzip' if gzip_member else 'application/octet-stream'
    toc = (f'<?xml version="1.0"?><xar><toc><checksum style="sha1"><offset>0</offset><size>20</size></checksum>'
           f'<file id="1"><type>directory</type><name>Other.pkg</name></file>'
           f'<file id="2"><type>directory</type><name>{component}</name><file id="3"><data>'
           f'<length>{len(stored)}</length><offset>20</offset><size>{len(member)}</size><encoding style="{enc}"/>'
           f'<extracted-checksum style="sha1">{hashlib.sha1(member).hexdigest()}</extracted-checksum>'
           f'<archived-checksum style="sha1">{hashlib.sha1(stored).hexdigest()}</archived-checksum>'
           f'</data><type>file</type><name>{member_name}</name></file></file></toc></xar>').encode()
    toc_z = zlib.compress(toc)
    heap = hashlib.sha1(toc_z).digest() + stored
    blob = bytearray(F.XAR_HEADER.pack(b'xar!', 28, 1, len(toc_z), len(toc), 1) + toc_z + heap)
    if tamper: tamper(blob, 28 + len(toc_z))
    return bytes(blob)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--fixtures', help='folder holding toc.xml and FirmwareContent.pkg/Payload from the installer')
    a = ap.parse_args()
    found = L.find_stock()
    stock = found[1] if found else None
    fake = bytes(range(256)) * (L.IMG_SIZE // 256)          # right size, not Akai's image

    print('containers (synthetic)')
    files = {'./Firmware/readme.txt': b'hello', './Firmware/AD41_example.bin': fake}
    for kind, arch in (('odc', cpio_odc), ('newc', cpio_newc)):
        check(f'cpio {kind}: regular files listed with their bytes', F.cpio_files(arch(files)) == files)
    payload = gzip.compress(cpio_odc(files))
    for gz in (False, True):
        check(f'xar member found and checked ({"zlib" if gz else "stored"} member)',
              F.xar_member(F.bytes_reader(xar(payload, gzip_member=gz)), 'FirmwareContent.pkg') == payload)
    ok, e = refused(lambda: F.stock_from(xar(payload)), 'no file in the archive is the pinned stock image')
    check('an installer without the pinned image is refused', ok, e)
    for name, tamper, needle in [
        ('a damaged table of contents', lambda b, h: b.__setitem__(40, b[40] ^ 1), 'table of contents'),
        ('a damaged member byte', lambda b, h: b.__setitem__(h + 30, b[h + 30] ^ 1), 'archived sha1'),
        ('a damaged TOC checksum', lambda b, h: b.__setitem__(h, b[h] ^ 1), 'table of contents sha1')]:
        ok, e = refused(lambda: F.xar_member(F.bytes_reader(xar(payload, tamper=tamper))), needle)
        check(f'xar with {name} refused', ok, e)
    ok, e = refused(lambda: F.xar_member(F.bytes_reader(xar(payload, component='Sounds.pkg'))), 'expected one Payload')
    check('xar without a firmware component refused', ok, e)
    ok, e = refused(lambda: F.xar_member(F.bytes_reader(xar(payload)[:200])), 'truncated')
    check('truncated installer refused', ok, e)
    ok, e = refused(lambda: F.stock_from(fake), 'not the genuine stock image')
    check('a right-sized image that is not Akai\'s refused', ok, e)
    ok, e = refused(lambda: F.stock_from(b'\0' * 100), 'not the genuine stock image')
    check('a short file refused', ok, e)

    print('the stock image (needs it on this computer)')
    if stock is None:
        skip('stock image tests', 'no stock image (python3 tools/fetch_stock.py, or backup/firmware/ in a private checkout)')
    else:
        check('the stock .bin itself accepted', F.stock_from(stock) == stock)
        bad = bytearray(stock); bad[0x20000] ^= 1
        ok, e = refused(lambda: F.stock_from(bytes(bad)), 'sha256')
        check('a stock image with one byte changed refused', ok, e)
        files_s = {'./Firmware/AD41_other.bin': fake, './Firmware/AD41_stock.bin': stock}
        for kind, arch in (('odc', cpio_odc), ('newc', cpio_newc)):
            check(f'synthetic installer ({kind} cpio) yields the stock image',
                  F.stock_from(xar(gzip.compress(arch(files_s)))) == stock)
        with tempfile.TemporaryDirectory() as d:
            old = os.environ.get('OPENMPK4_HOME'); os.environ['OPENMPK4_HOME'] = d
            try:
                path = F.store(stock)
                check('stored in the cache, where the lookup finds it',
                      path == os.path.join(d, L.STOCK_NAME) and open(path, 'rb').read() == stock and
                      L.stock_candidates()[-1] == path)
                ok, e = refused(lambda: F.store(bytes(bad)), 'refusing to store')
                check('a damaged image is never stored', ok, e)
            finally:
                if old is None: del os.environ['OPENMPK4_HOME']
                else: os.environ['OPENMPK4_HOME'] = old

    print('the real installer pieces (needs them on this computer)')
    fx = a.fixtures or next(iter(sorted(glob.glob(os.path.join(HERE, '..', 'backup', 'firmware', 'sic-*', 'xar-parts')))), None)
    toc_p = fx and os.path.join(fx, 'toc.xml')
    pay_p = fx and os.path.join(fx, 'FirmwareContent.pkg', 'Payload')
    if not (fx and os.path.exists(toc_p) and os.path.exists(pay_p)) or stock is None:
        skip('real installer tests', 'installer pieces or stock image not here')
    else:
        real_payload = open(pay_p, 'rb').read()
        check('the real firmware Payload yields the stock image', F.stock_from(real_payload) == stock)
        # the real table of contents in a sparse installer: only the bytes a range download reads exist
        toc_z = zlib.compress(open(toc_p, 'rb').read())
        heap = 28 + len(toc_z)
        import xml.etree.ElementTree as ET
        el = [f for d in ET.fromstring(open(toc_p, 'rb').read()).iter('file')
              if (d.findtext('name') or '').endswith(F.FIRMWARE_MEMBER) for f in d.findall('file')
              if f.findtext('name') == 'Payload'][0].find('data')
        parts = {0: F.XAR_HEADER.pack(b'xar!', 28, 1, len(toc_z), 1, 1), 28: toc_z,
                 heap: hashlib.sha1(toc_z).digest(), heap + int(el.findtext('offset')): real_payload}

        def sparse(off, n):
            if off in parts and len(parts[off]) >= n: return parts[off][:n]
            raise F.FetchError(f'read outside the pieces a range download fetches ({off}+{n})')
        check('real table of contents: the firmware member located, sha1-checked and decoded to the stock image',
              F.stock_from(F.xar_member(sparse)) == stock)

    print(f'\n{"ALL PASSED" if not FAILS else f"{len(FAILS)} FAILED"}' + (f' ({len(SKIPS)} skipped)' if SKIPS else ''))
    return 1 if FAILS else 0


if __name__ == '__main__':
    sys.exit(main())
