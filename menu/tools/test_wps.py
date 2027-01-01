#!/usr/bin/env python3
"""Pairing (../stream/wps.c) on the computer, against the test console Nintendo's own firmware pairs with
(../../emulator/tools/pairing_console.py): the right symbols, wrong ones, and damaged frames.   python3 tools/test_wps.py"""
import contextlib, glob, io, os, random, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'emulator', 'tools')); import pairing_console as pc
BEAR = os.path.join(ROOT, 'libwup', 'third_party', 'bearssl')
MAIN = r'''
#include <stdio.h>
#include <string.h>
#include "wps.h"
static void show(const unsigned char *p, int n) { for (int i = 0; i < n; i++) printf("%02x", p[i]); }
int main(int c, char **v) {
    static unsigned char in[4096], out[WPS_FRAME], rnd[80], sym[4]; static char line[9000]; wps_net_t net;
    const unsigned char mac[6] = { 0, 0x19, 0xfd, 1, 2, 3 }, ap[6] = { 2, 0, 0, 0, 0, 0x10 };
    (void)c; for (int i = 0; i < 4; i++) sym[i] = v[1][i] - '0';
    for (int i = 0; i < 80; i++) { unsigned x; sscanf(v[2] + 2 * i, "%2x", &x); rnd[i] = x; }
    wps_begin(mac, ap, sym, rnd); show(out, wps_hello(out)); printf(" 0\n"); fflush(stdout);
    while (fgets(line, sizeof line, stdin)) {
        int n = strcspn(line, "\n") / 2; for (int i = 0; i < n; i++) { unsigned x; sscanf(line + 2 * i, "%2x", &x); in[i] = x; }
        show(out, wps_frame(in, n, out)); printf(" %d", wps_state(&net));
        if (wps_state(0) == 1) { printf(" "); show(net.ssid, net.ssid_len); printf(" "); show(net.key, net.key_len); }
        printf("\n"); fflush(stdout);
    }
    { int why, m = wps_step(&why); printf("%d %d\n", m, why); }
}
'''
def build(d):
    open(d + '/main.c', 'w').write(MAIN)
    src = [s for p in ('int/i31_*', 'int/i32_*', 'hash/sha2small', 'hash/dig_*', 'mac/hmac', 'symcipher/aes_ct', 'symcipher/aes_ct_enc', 'symcipher/aes_ct_dec',
           'symcipher/aes_ct_cbc*', 'codec/*') for s in glob.glob(os.path.join(BEAR, 'src', p + '.c'))]
    subprocess.run(['cc', '-O2', '-g', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-fno-sanitize-recover', '-I', BEAR + '/inc', '-I', BEAR + '/src', '-I', HERE + '/../stream',
                    d + '/main.c', HERE + '/../stream/wps.c', '-o', d + '/t'] + src, check=True)
def pair(exe, pad, console, hurt=None, again=False):
    """-> (the pad's state, its network), the console's end. hurt(i, frame): the console's i-th frame changed"""
    p = subprocess.Popen([exe, pad, random.randbytes(80).hex()], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    con = pc.Console(console); got = p.stdout.readline().split(' '); i = 0
    with contextlib.redirect_stdout(io.StringIO()):
        while got[0]:
            r = con.frame(bytes.fromhex(got[0]))
            if not r: break
            if hurt: r = hurt(i, r)
            i += 1
            got = None
            for _ in range(2 if again else 1):          # (again: as if our answer had been lost)
                p.stdin.write(r.hex() + '\n'); p.stdin.flush(); now = p.stdout.readline().strip('\n').split(' ')
                assert got is None or got[0] == now[0], 'a question asked again got another answer'
                got = now
    global END
    p.stdin.close(); END = p.stdout.read().split(); assert p.wait() == 0
    return got, con.done
def main():
    with tempfile.TemporaryDirectory() as d:
        build(d); exe = d + '/t'; want = [pc.SSID.hex(), pc.KEY.hex()]
        for s in ('0123', '3210', '0000', '3333'):
            for again in (0, 1):
                got, con = pair(exe, s, s, again=again); assert got[1] == '1' and got[2:] == want and con == 1 and END == ['8', '0'], (s, got, con, END)
        for a, b in (('0123', '0132'), ('0000', '3000')):
            got, con = pair(exe, a, b); assert got[1] == '-2' and con == 0 and END[0] in ('4', '6'), (a, b, got, con, END)
        for frame in range(2, 6):                       # M2, M4, M6, M8 with one bit changed (the message: the envelope before it has bits that mean nothing): never a network
            for _ in range(25):
                def hurt(i, f):
                    if i != frame: return f
                    at = random.randrange(32, len(f)); return f[:at] + bytes([f[at] ^ 1 << random.randrange(8)]) + f[at + 1:]
                got, con = pair(exe, '0123', '0123', hurt); assert got[1] != '1', (frame, got)
        pair(exe, '0123', '0123', lambda i, f: f[:18] + b'\x04' + f[19:] if i == 3 else f)   # the console gives up in place of M4
        assert END == ['4', '1'], END
        for _ in range(150):                            # nonsense and cut frames: no crash
            pair(exe, '0123', '0123', lambda i, f: f[:random.randrange(len(f))] if random.random() < .3 else f[:18] + random.randbytes(len(f) - 18) if random.random() < .2 else f)
    print('pairing: ok')
if __name__ == '__main__': main()
