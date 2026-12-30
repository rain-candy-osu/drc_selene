#!/usr/bin/env python3
"""A full backup of a pad's flash over Wi-Fi, no soldering. Only reads: nothing on the pad is changed.

    WUP_PORT=tcp:192.168.1.50 python3 tools/backup.py FOLDER        (Developer Mode on: Settings > System)

FOLDER gets flash.bin (the 32 MiB as they are) and stock.bin (the same with Nintendo's start-up put back in the bank
the pad boots: what a restore writes). Every 64 KB is read twice and compared. Run it again to go on after an
interruption. Keep both private: they hold Nintendo's firmware and your pad's own data. The power chip's EEPROM (the
pairing) is not in it; installs never write it. Turn Developer Mode off afterwards."""
import hashlib, os, struct, sys, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import mkflash
from mkinstaller import LVC_CRC

SIZE, CHUNK = 32 << 20, 0x10000
BANKS = (0x100000, 0x500000)


def lvc_at(img, bank):
    """where firmware 7677's LVC_ is in this bank, or None"""
    off, size, name = struct.unpack_from('<II4s', img, bank + 32)
    ok = img[bank + 8:bank + 12] == b'INDX' and name == b'LVC_' and size == mkflash.LVC_SIZE and off + size <= 0x400000
    return bank + off if ok else None


def stock(img):
    """-> (the image with the hook out of the bank that boots, what each bank holds)"""
    out, say, at = bytearray(img), [], [lvc_at(img, b) for b in BANKS]
    lvc = [img[a:a + mkflash.LVC_SIZE] if a else None for a in at]
    clean = [c is not None and zlib.crc32(c) == LVC_CRC for c in lvc]
    hook = mkflash.arm_b(mkflash.EARLY_SITE, mkflash.EARLY_ADDR)
    for i in (0, 1):
        hooked = lvc[i] is not None and lvc[i][mkflash.EARLY_SITE:mkflash.EARLY_SITE + 4] == hook
        say.append('Nintendo 7677, untouched' if clean[i] else 'Nintendo 7677 with our hook' if hooked else 'something else (or empty)')
        if hooked:                                     # the whole section from a clean bank; without one, the start-up's instruction
            if clean[1 - i]: out[at[i]:at[i] + mkflash.LVC_SIZE] = lvc[1 - i]
            else: out[at[i] + mkflash.EARLY_SITE:at[i] + mkflash.EARLY_SITE + 4] = mkflash.EARLY_INSN
    return bytes(out), say


def read_twice(m, addr):
    for _ in range(4):
        a = m.flash(addr, CHUNK, progress=False)
        if a == m.flash(addr, CHUNK, progress=False): return a
    sys.exit('\n0x%07x: the reads keep differing. Stop using the pad while it is read, then run this again.' % addr)


def main():
    port = os.environ.get('WUP_PORT', '')
    if len(sys.argv) != 2 or not port.startswith('tcp:'): sys.exit(__doc__)
    from wupmon import WupMon
    d = sys.argv[1]; os.makedirs(d, mode=0o700, exist_ok=True)
    full, part = os.path.join(d, 'flash.bin'), os.path.join(d, 'flash.partial')
    if os.path.exists(full): sys.exit('%s is already there: choose another folder' % full)
    m = WupMon(port)
    with open(part, 'ab') as f:
        f.truncate(f.tell() // CHUNK * CHUNK); f.seek(0, 2)
        for addr in range(f.tell(), SIZE, CHUNK):
            f.write(read_twice(m, addr)); f.flush()
            print('\r  %d of %d MiB' % ((addr + CHUNK) >> 20, SIZE >> 20), end='', flush=True)
    print()
    img = open(part, 'rb').read()
    if len(img) != SIZE or img[:SIZE // 2] == img[SIZE // 2:]: sys.exit('not a good read: delete %s and try again' % part)
    st, say = stock(img)
    boots = 1 if img[mkflash.SELECTOR] == 1 else 0
    for i in (0, 1): print('bank %d: %s%s' % (i + 1, say[i], '   <- boots' if i == boots else ''))
    if not say[boots].startswith('Nintendo'): sys.exit('the bank that boots is not one this knows: kept as %s, not to be restored from' % part)
    open(os.path.join(d, 'stock.bin'), 'wb').write(st)
    os.replace(part, full)
    for n, b in (('flash.bin', img), ('stock.bin', st)): print('%s  %s' % (hashlib.sha256(b).hexdigest(), n))
    print('BACKUP OK: copy %s somewhere safe, and turn Developer Mode off.' % d)


if __name__ == '__main__':
    main()
