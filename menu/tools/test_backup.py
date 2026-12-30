#!/usr/bin/env python3
"""backup.py against a fake pad (the menu's debug server on this computer): python3 tools/test_backup.py"""
import contextlib, io, os, random, socketserver, struct, sys, tempfile, threading, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import backup, mkflash

rnd = random.Random(1)
clean = bytearray(rnd.randbytes(mkflash.LVC_SIZE))
clean[mkflash.EARLY_SITE:mkflash.EARLY_SITE + 4] = mkflash.EARLY_INSN
backup.LVC_CRC = zlib.crc32(clean)
hooked = bytearray(clean)
hooked[mkflash.EARLY_SITE:mkflash.EARLY_SITE + 4] = mkflash.arm_b(mkflash.EARLY_SITE, mkflash.EARLY_ADDR)
hooked[mkflash.EARLY_ADDR:mkflash.EARLY_ADDR + 700] = b'\x55' * 700


def flash(bank1, bank2, selector):
    f = bytearray(b'\xff' * backup.SIZE)
    f[0x1900000:0x1a00000] = rnd.randbytes(1 << 20)
    f[mkflash.SELECTOR] = selector
    for b, lvc in zip(backup.BANKS, (bank1, bank2)):
        if lvc is None: continue
        f[b + 8:b + 12] = b'INDX'; f[b + 32:b + 44] = struct.pack('<II4s', 0x74, len(lvc), b'LVC_')
        f[b + 0x74:b + 0x74 + len(lvc)] = lvc
    return bytes(f)


class Pad(socketserver.StreamRequestHandler):
    img, zero_once, die_at, writes = b'', None, None, 0
    def handle(self):
        for line in self.rfile:
            w = line.decode().split()
            if not w: continue
            if w[0] == 'ping': self.wfile.write(b'pong\nOK\n'); continue
            if w[0] != 'fr': Pad.writes += 1; self.wfile.write(b'ERR\n'); continue
            a, n = int(w[1], 0), int(w[2])
            if n > 11000: continue                                        # (as a real menu up to 2.11.0: it hangs)
            if Pad.die_at == a: Pad.die_at = None; return
            d = Pad.img[a:a + n]
            if Pad.zero_once == a: Pad.zero_once = None; d = bytes(n)      # (a failed read: zeros with a good CRC, dbgsrv.c)
            self.wfile.write(b'DATA %08x\n' % n + d + b'OK %08x\n' % zlib.crc32(d))


def run(folder):
    sys.argv = ['backup.py', folder]
    with contextlib.redirect_stdout(io.StringIO()) as o: backup.main()
    return o.getvalue()


socketserver.ThreadingTCPServer.allow_reuse_address = True
srv = socketserver.ThreadingTCPServer(('127.0.0.1', 28802), Pad); srv.daemon_threads = True
threading.Thread(target=srv.serve_forever, daemon=True).start()
os.environ['WUP_PORT'] = 'tcp:127.0.0.1'
with tempfile.TemporaryDirectory() as t:
    get = lambda d, n: open(os.path.join(t, d, n), 'rb').read()
    # a Wii U install: the hook in bank 2, bank 1 as it was; a failed read, and the link lost half way
    Pad.img, Pad.zero_once, Pad.die_at = flash(clean, hooked, 1), 0x1900000, 0x1000000
    try: run(os.path.join(t, 'a')); sys.exit('FAIL: a lost link went unnoticed')
    except (Exception, SystemExit) as e: assert not os.path.exists(os.path.join(t, 'a', 'flash.bin')), e
    out = run(os.path.join(t, 'a'))
    assert 'bank 1: Nintendo 7677, untouched\n' in out and 'our hook   <- boots' in out, out
    st = get('a', 'stock.bin'); at = backup.BANKS[1] + 0x74
    assert get('a', 'flash.bin') == Pad.img
    assert st == Pad.img[:at] + bytes(clean) + Pad.img[at + len(clean):]
    # a UART install: the hook in bank 1, bank 2 empty: only the start-up's instruction can be put back
    Pad.img = flash(hooked, None, 0); run(os.path.join(t, 'b'))
    st = get('b', 'stock.bin'); at = backup.BANKS[0] + 0x74 + mkflash.EARLY_SITE
    assert st == Pad.img[:at] + mkflash.EARLY_INSN + Pad.img[at + 4:]
    # an unknown bank boots: refused, no stock.bin
    Pad.img = flash(None, clean, 0)
    try: run(os.path.join(t, 'c')); sys.exit('FAIL: an unknown bank was accepted')
    except SystemExit as e: assert 'not one this knows' in str(e), e
    assert not os.path.exists(os.path.join(t, 'c', 'stock.bin'))
assert Pad.writes == 0
print('ok: backup, resume, failed read, stock image, unknown bank; nothing but reads sent')
