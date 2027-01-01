#!/usr/bin/env python3
"""A console waiting for a GamePad's symbols, for wup-emu (WIFI_PAIR=1): Wi-Fi Protected Setup's registrar, the PIN being
the four symbols (spade 0, heart 1, diamond 2, club 3) then 5678, and Nintendo's change to it: the key derivation key
turned left by 3 bytes (github.com/vanilla-wiiu/drc-hostap). Tested against Nintendo's own firmware 7677.

    python3 tools/pairing_console.py 0123 [--once]

It gives out a made-up network and key. Frames come and go whole over UDP (../src/net.c), port 50888."""
import hashlib, hmac, os, socket, struct, sys
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

P = int('FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B'
        '302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7EDEE386BFB5A899FA5AE9F24117C4B1FE6'
        '49286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F83655D23DCA3AD961C62F356208552BB9ED529077096966D'
        '670C354E4ABC9804F1746C08CA237327FFFFFFFFFFFFFFFF', 16)
SSID, KEY = b'WiiU020000000010', b'00112233445566778899aabbccddeeff' * 2
mac = lambda k, *d: hmac.new(k, b''.join(d), hashlib.sha256).digest()
def a(t, v): return struct.pack('>HH', t, len(v)) + v
def parse(d):
    o = {}
    while len(d) >= 4:
        t, n = struct.unpack('>HH', d[:4]); o.setdefault(t, d[4:4 + n]); d = d[4 + n:]
    return o

class Console:
    def __init__(s, symbols): s.pin = symbols.encode() + b'5678'; s.id = 0; s.done = None
    def eap(s, body, code=1):
        s.id = s.id + 1 & 255 if code == 1 else s.id
        return struct.pack('>BBH', code, s.id, 4 + len(body)) + body
    def wsc(s, op, msg=b''): return s.eap(b'\xfe\x00\x37\x2a\x00\x00\x00\x01' + bytes([op, 0]) + msg)
    def msg(s, n, *attrs, sealed=None):
        m = a(0x104a, b'\x10') + a(0x1022, bytes([n])) + b''.join(attrs)
        if sealed is not None:
            sealed += a(0x101e, mac(s.auth, sealed)[:8]); pad = 16 - len(sealed) % 16; iv = os.urandom(16)
            e = Cipher(algorithms.AES(s.wrap), modes.CBC(iv)).encryptor()
            m += a(0x1018, iv + e.update(sealed + bytes([pad]) * pad) + e.finalize())
        if n > 1: m += a(0x1005, mac(s.auth, s.last, m)[:8])
        s.last = m
        return s.wsc(4, m)
    def unseal(s, d):
        e = Cipher(algorithms.AES(s.wrap), modes.CBC(d[:16])).decryptor(); p = e.update(d[16:]) + e.finalize(); p = p[:-p[-1]]
        assert p[-12:-8] == b'\x10\x1e\x00\x08' and mac(s.auth, p[:-12])[:8] == p[-8:], 'the sealed part does not verify'
        return parse(p)
    def half(s, i, nonce): return mac(s.auth, nonce, s.psk[i], s.pke, s.pkr)
    def message(s, m):
        at = parse(m); n = NAMES[at[0x1022][0]]; print('pad: M%d, %d bytes: %s' % (n, len(m), ' '.join('%04x/%d' % (t, len(v)) for t, v in at.items())), flush=True)
        if n != 1:
            assert at[0x1005] == mac(s.auth, s.last, m[:-12])[:8], 'M%d: its authenticator is wrong' % n
            assert at[0x1039] == s.nr, 'M%d: not our nonce' % n
        s.last = m
        if n == 1:
            s.ne, s.pke = at[0x101a], at[0x1032].rjust(192, b'\0'); s.nr = os.urandom(16); x = int.from_bytes(os.urandom(192), 'big') % P
            s.pkr = pow(2, x, P).to_bytes(192, 'big')
            kdk = mac(hashlib.sha256(pow(int.from_bytes(s.pke, 'big'), x, P).to_bytes(192, 'big')).digest(), s.ne, at[0x1020], s.nr)
            kdk = kdk[3:] + kdk[:3]                      # Nintendo's
            k = b''.join(mac(kdk, struct.pack('>I', i), b'Wi-Fi Easy and Secure Key Derivation', struct.pack('>I', 640)) for i in (1, 2, 3))
            s.auth, s.wrap = k[:32], k[32:48]
            s.psk = [mac(s.auth, s.pin[:4])[:16], mac(s.auth, s.pin[4:])[:16]]
            for t in sorted(at):
                if t not in (0x1032, 0x101a): print('   %04x %s' % (t, at[t].hex()))
            return s.msg(5, a(0x101a, s.ne), a(0x1039, s.nr), a(0x1048, bytes(range(16))), a(0x1032, s.pkr), a(0x1004, b'\0\x22'),
                         a(0x1010, b'\0\x0c'), a(0x100d, b'\1'), a(0x1008, b'\0\x84'), a(0x1021, b'Broadcom'), a(0x1023, b'SoftAP'),
                         a(0x1024, b'0'), a(0x1042, b'0'), a(0x1054, bytes.fromhex('0006a4c0e1f40001')), a(0x1011, SSID), a(0x103c, b'\2'),
                         a(0x1002, b'\0\0'), a(0x1009, b'\0\0'), a(0x1012, b'\0\0'), a(0x102d, b'\x80\0\0\0'))
        if n == 3:
            s.eh = at[0x1014], at[0x1015]; s.rs = os.urandom(16), os.urandom(16)
            return s.msg(8, a(0x101a, s.ne), a(0x103d, s.half(0, s.rs[0])), a(0x103e, s.half(1, s.rs[1])), sealed=a(0x103f, s.rs[0]))
        if n == 5:
            if s.half(0, s.unseal(at[0x1018])[0x1016]) != s.eh[0]: return s.nack('wrong symbols')
            return s.msg(10, a(0x101a, s.ne), sealed=a(0x1040, s.rs[1]))
        if n == 7:
            if s.half(1, s.unseal(at[0x1018])[0x1017]) != s.eh[1]: return s.nack('wrong second half')
            cred = a(0x1026, b'\1') + a(0x1045, SSID) + a(0x1003, b'\0\x20') + a(0x100f, b'\0\x08') + a(0x1027, KEY) + a(0x1020, s.bssid)
            return s.msg(12, a(0x101a, s.ne), sealed=a(0x100e, cred))
    def nack(s, why):
        print('console:', why, flush=True); s.done = 0
        return s.wsc(3, a(0x104a, b'\x10') + a(0x1022, b'\x0e') + a(0x101a, s.ne) + a(0x1039, s.nr) + a(0x1009, b'\0\x12'))
    def frame(s, f):
        s.bssid, pad, e = f[:6], f[6:12], f[14:]; r = None
        if e[1] == 1: s.id = 0; r = s.eap(b'\1'); print('pad: start', flush=True)
        elif e[1] == 0 and e[4] == 2:
            d = e[8:4 + struct.unpack('>H', e[2:4])[0]]
            if d[0] == 1: print('pad: I am', d[1:], flush=True); r = s.wsc(1)
            elif d[0] == 254:
                op = d[8]
                if op == 4:
                    n = parse(d[10:])[0x1022][0]; r = s.message(d[10:]) if n in NAMES else None
                elif op == 5: print('pad: done', flush=True); s.done = 1; r = s.eap(b'', 4)
                elif op == 3: print('pad: no', parse(d[10:]).get(0x1009), flush=True); s.done = 0; r = s.eap(b'', 4)
                else: print('pad: op', op, flush=True)
        return r and pad + s.bssid + b'\x88\x8e' + struct.pack('>BBH', 1, 0, len(r)) + r
# the message types on the air: M1 4, M2 5, M3 7, M4 8, M5 9, M6 10, M7 11, M8 12
NAMES = {4: 1, 7: 3, 9: 5, 11: 7}

def main():
    c = Console(sys.argv[1]); k = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); k.bind(('127.0.0.1', 50888))
    print('console: waiting for', sys.argv[1], flush=True)
    while c.done is None or '--once' not in sys.argv:
        f, who = k.recvfrom(4096)
        try: r = c.frame(f)
        except AssertionError as e: print('console: WRONG:', e, flush=True); sys.exit(1)
        if r: k.sendto(r, who)
    print('console: paired' if c.done else 'console: not paired', flush=True); sys.exit(not c.done)
if __name__ == '__main__': main()
