#!/usr/bin/env python3
"""The Wii U link (../stream/wiiu.c) on the computer: pictures put together from packets, with packets lost, and the
answers to the console's commands against what Nintendo's firmware 7677 said.   python3 tools/test_wiiu.py"""
import os, subprocess, tempfile
SRC = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'stream', 'wiiu.c')
STUB = r'''
#include <stdint.h>
#include <stdio.h>
#define GFX_W 854
#define CLOCK 0u
#define GFX_H 480
#define RGB(r,g,b) 0
#define WUP_B 1
#define WUP_TV 2
#define WUP_A 4
#define WUP_Y 8
#define WUP_SYNC 16
enum { font_title, font_label };
typedef struct { int (*uic)(const uint8_t *, int, uint8_t *, int); int (*wifi_console)(int); int (*wifi_state)(void); const uint8_t *mac; uint32_t (*wifi_why)(void), (*wifi_rx_lost)(void); const volatile uint32_t *ms; void (*red_led)(int); int (*wifi_pairing)(const uint8_t *, uint32_t, const uint8_t *, uint32_t); void (*power_off)(void); } wupk_t;
extern const wupk_t *WUPK;
#define N(t, f, a) static inline t f a { return (t)0; }
N(int, wup_audio_queued, (void)) N(int, wup_audio_open, (void)) N(int, wup_audio_queue, (const int16_t *s, int n)) N(int, wup_rumble, (int on))
N(unsigned, wup_buttons, (void)) N(int, wup_sleep, (int ms)) N(int, wup_log, (const char *s)) N(int, wup_video_close, (void))
N(int, wup_net_start, (const uint8_t *m)) N(int, wup_net_dhcp, (void)) N(int, wup_net_stats, (char *o, int n)) N(int, wup_net_direct, (unsigned p, void (*f)(uint32_t a, const uint8_t *d, uint32_t n))) N(int, wup_thread_start, (void (*f)(void *), void *a, unsigned n, int p)) N(int, wup_thread_join, (int t, int ms)) N(int, wup_thread_sleep, (int ms)) N(uint32_t, wup_net_ip, (void)) N(const volatile uint8_t *, wup_input_report, (void))
#define gfx_fill(...) (void)0
#define gfx_text_c(...) (void)0
#define gfx_present_all() (void)0
#define gfx_brightness(l) (void)0
int wup_video_open(void), wup_video_need_key(void), wup_video_frame(const void *d, unsigned n, int key);
int wup_mic_open(void), wup_mic_read(int16_t *out, int max); void wup_mic_close(void);
int wup_camera_encode_open(void), wup_camera_encode_read(void *f, int max), wup_net_tx_room(void); unsigned wup_camera_encode_starts(void); void wup_camera_encode_close(void), wup_camera_encode_restart(void);
'''
TEST = r'''
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
static uint8_t said[4096]; static int nsaid;
static long keep(int fd, const void *d, size_t n, int fl, const void *to, unsigned tl) { (void)fd; (void)fl; (void)to; (void)tl; assert(nsaid + n <= sizeof said); __builtin_memcpy(said + nsaid, d, n); nsaid += (int)n; return (long)n; }
#include <sys/socket.h>
#define sendto keep
#include "%s"
static int uic_stub(const u8 *q, int nq, u8 *in, int n) { (void)nq; memset(in, 0, (size_t)n); if (q[0] == 0x0b) { in[0] = 0x28; in[3] = 0x58; } return 0; }
static const wupk_t k = { uic_stub, 0, 0, 0 };
const wupk_t *WUPK = &k; void (*wup__net_log)(const char *); u32 clock_ms(void) { return 0; } int pair_main(void) { return 0; }
static int got[64], ngot, need;
static int recording, heard;
static int filming, camn;
int wup_camera_encode_open(void) { filming = 1; return 0; }
void wup_camera_encode_close(void) { filming = 0; }
void wup_camera_encode_restart(void) {}
unsigned wup_camera_encode_starts(void) { return 1; }
int wup_camera_encode_read(void *f, int max) { assert(filming && max >= 3000); memset(f, camn++, 3000); return 3000; }
int wup_net_tx_room(void) { return 16; }
int wup_mic_open(void) { recording = 1; return 0; }
void wup_mic_close(void) { recording = 0; }
int wup_mic_read(int16_t *o, int max) { assert(recording); int n = max < 500 ? max : 500; for (int i = 0; i < n; i++, heard++) o[i] = (int16_t)(heard * 2); return n; }
int wup_video_open(void) { return 0; }
int wup_video_need_key(void) { return need; }
int wup_video_frame(const void *d, unsigned n, int key) { const u8 *p = d; assert(n == 3000); for (int i = 0; i < 3000; i++) assert(p[i] == (u8)(p[0] + i * 13)); got[ngot++] = p[0] | key << 8; return 0; }
static u32 sq = 1020;                                     /* (the count wraps in the first frames) */
static u32 now = 1; static int swap; static u8 held[16 + 2047];
static void send_frame(int id, int key, int lose) {       /* lose: a bit per packet */
    for (int i = 0; i < 3; i++, sq = (sq + 1) & 1023) {
        u8 b[16 + 2047] = { 0 }; int n = i == 0 ? 2047 : i == 1 ? 753 : 200, at = i == 0 ? 0 : i == 1 ? 2047 : 2800;   /* (2047: the longest) */
        b[0] = (u8)(0xf0 | sq >> 8); b[1] = (u8)sq; b[2] = (u8)((i == 0 ? 0x40 : i == 2 ? 0x10 : 0) | 8 | n >> 8); b[3] = (u8)n; if (key) b[8] = 0x80;
        for (int j = 0; j < n; j++) b[16 + j] = (u8)(id + (at + j) * 13);
        if (lose >> i & 1) continue;
        if (swap && i == 1) { __builtin_memcpy(held, b, sizeof b); continue; }     /* (the 2nd packet after the 3rd) */
        video(b, 16u + (u32)n, now);
        if (swap && i == 2) video(held, 16 + 753, now + 3);
    }
    now += 16; video_wait(now); now += 16; video_wait(now);
}
static void ask_pad(const char *hex, const char *want) {
    u8 q[64]; int n = 0; char out[256] = "";
    for (; hex[2 * n]; n++) { unsigned v; sscanf(hex + 2 * n, "%%2x", &v); q[n] = (u8)v; }
    nsaid = 0; command(q, (u32)n);
    for (int i = 0; i < nsaid && i < 100; i++) sprintf(out + 2 * i, "%%02x", said[i]);
    if (strcmp(out, want)) { printf("asked %%s\n said %%s\n want %%s\n", hex, out, want); fflush(stdout); assert(0); }
}
int main(void) {
    wait_d = malloc(WIN * PKT);
    for (int i = 0; i < HOLD; i++) fr[i].d = malloc(FRAME_MAX);
    for (int i = 0; i < 3; i++) send_frame(i, !i, 0);
    assert(!ngot && ask && want_open); video_open = 1;    /* (the main loop opens the decoder) */
    send_frame(1, 0, 0); assert(!ngot && ask);            /* nothing before a keyframe */
    for (int i = 2; i < 6; i++) send_frame(i, i == 2, 0);
    assert(ngot == 4 && got[0] == (2 | 256) && got[3] == 5 && !ask);
    send_frame(6, 0, 2); send_frame(7, 0, 0); assert(ngot == 4 && ask);          /* a packet lost */
    for (int i = 8; i < 11; i++) send_frame(i, i == 8, 0);
    assert(ngot == 7 && got[4] == (8 | 256) && !ask);
    send_frame(11, 0, 7); send_frame(12, 0, 0); assert(ngot == 7 && ask);        /* a whole frame lost */
    for (int i = 13; i < 16; i++) send_frame(i, i == 13, 0);
    assert(ngot == 10);
    swap = 1; send_frame(16, 0, 0); swap = 0; assert(ngot == 11 && !ask && !seen.late);   /* out of order: put right */
    need = 1; send_frame(16, 0, 0); assert(ngot == 11 && ask); need = 0;         /* the decoder stopped */
    { u8 b[40] = { 0, 0, 0x4f, 0xff }; video(b, sizeof b, now); video(b, 3, now); }     /* a length past the packet */
    /* from Nintendo's firmware (the emulator, 2026-12-30) */
    ask_pad("000000000c0001007e0100000040000000000000", "0100000000000100" "02000000140001007e0100000009000000000008190c0117190c0117");
    ask_pad("000000000c0007007e0100000040040a00000000", "0100000000000700" "020000000c0007007e0100080009040a00050000");
    ask_pad("000000000c0008007e0100000040040b00000000", "0100000000000800" "020000000d0008007e0100000009040b0000000100");
    ask_pad("00000000110 00a00" + 99, "");                /* (too short: nothing) */
    ask_pad("0000000011000a007e0100000040050c000000051003031c3d", "0100000000000a00" "020000000c000a007e0100000009050c00000000");
    ask_pad("000000000c000c007e0100000040010100000000", "0100000000000c00" "020000000c000c007e0100080009010100040000");
    ask_pad("000000000d000d007e010000004005160000000100", "0100000000000d00" "020000000c000d007e0100000009051600000000");
    ask_pad("000000000c000e007e0100000040050100000000", "0100000000000e00" "020000000c000e007e0100080009050100050000");
    ask_pad("000001000000110000", "0100010000001100" "020001001000110000160019000000008000400000000000");
    mic(); assert(!recording);                          /* not asked for yet */
    ask_pad("000001000800120000000000010000" "00", "0100010000001200" "020001001000120000160019000000008000400000000000");
    nsaid = 0; mic(); assert(recording && !nsaid);       /* 500 of the 768 samples */
    mic(); assert(nsaid == 520 && said[0] == 0xd0 && said[1] == 0 && said[2] == 2 && said[3] == 0);
    assert(((int16_t *)(said + 8))[0] == 2 && ((int16_t *)(said + 8))[255] == (3 * 255 + 1) * 2);   /* 48 kHz to 16 */
    nsaid = 0; mic(); mic(); assert(nsaid == 520 && said[1] == 1);
    ask_pad("000001000800150000000000000000" "00", "0100010000001500" "020001001000150000160019000000008000400000000000");
    mic(); assert(!recording);
    ask_pad("000002000000130000", "0100020000001300" "0200020000001300");
    ask_pad("02000000000005000000", "0300000000000500");
    ask_pad("00000000ff00050000", "");                    /* a length past the packet */
    for (int r = 0; r <= 3; r++) {                       /* the region told to the console */
        wiiu_region = r; eeprom[0x103] = 1; eeprom[0x104] = eeprom[0x105] = 0x5a; nsaid = 0;
        u8 q[20] = { 0, 0, 0, 0, 12, 0, 0x21, 0, 0x7e, 1, 0, 0, 0, 0x40, 5, 6 }; command(q, sizeof q);
        const u8 *e = said + 8 + 8 + 12 + 4; u16 c = crc16(e + 0x103, 1);
        assert(nsaid == 8 + 8 + 12 + 4 + 0x300 && e[0x103] == (r ? r - 1 : 1) && eeprom[0x103] == 1);
        assert(r ? e[0x104] == (u8)c && e[0x105] == c >> 8 : e[0x104] == 0x5a && e[0x105] == 0x5a);
    }
    wiiu_region = 0;
    ask_pad("000000000c0030007e0100000040040900000000", "0100000000003000" "02000000100030007e01000000090409" "00000004000207de");
    {                                                    /* the camera: on, frames as the console's picture */
        u8 q[8 + 48] = { 0, 0, 1, 0, 48, 0, 0x31, 0 }; q[8 + 16] = 1;
        nsaid = 0; command(q, sizeof q); assert(nsaid == 8 + 8 + 16 && said[16 + 13] == 1);
        video_open = 1; vts = 5000; vts_ms = 10;
        nsaid = 0; cam(12);
        assert(filming && nsaid == 3000 + 3 * 16);
        const u8 *a = said, *c = said + 2 * 1416;
        assert(a[0] == 0xf0 && a[1] == 0 && a[2] == (0x48 | 5) && a[3] == 0x78 && a[6] == 0x1b && a[7] == 0x58 && a[8] == 0x80 && a[9] == 0x82);
        assert(c[1] == 2 && c[2] == 0x38 && c[3] == 200);
        nsaid = 0; cam(12); assert(said[1] == 3 && said[8] == 0x82 && said[9] == 0);   /* the next is no keyframe */
        q[8 + 16] = 0; nsaid = 0; command(q, sizeof q); cam(12); assert(!filming && said[16 + 13] == 0);
    }
    assert(!bye); ask_pad("000000000c0014007e0100000042041a00000000", "0100000000001400"); assert(bye);
    puts("ok: pictures whole and in order, lost and swapped packets, answers as Nintendo's");
    return 0;
}
'''.replace('    ask_pad("00000000110 00a00" + 99, "");                /* (too short: nothing) */\n', '')
with tempfile.TemporaryDirectory() as d:
    for h in ('wup.h', 'wup_hw.h', 'wupk.h'): open(os.path.join(d, h), 'w').write('#pragma once\n#include "stub.h"\n')
    open(os.path.join(d, 'stub.h'), 'w').write('#pragma once\n' + STUB)
    open(os.path.join(d, 't.c'), 'w').write(TEST % SRC)
    subprocess.run(['cc', '-g', '-fsanitize=address,undefined', '-w', '-I', d, '-o', os.path.join(d, 't'), os.path.join(d, 't.c')], check=True)
    subprocess.run([os.path.join(d, 't')], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
