/* The GamePad as the Wii U's own GamePad: the console's picture and sound here, the controls there. Part of the
 * Streamer (main.c runs it when its argument is "wiiu": Settings > Connect to Wii U).
 *
 * The kernel joins the console's network with our pairing (pair.c) or the one Nintendo's firmware made (WUPK->wifi_console); the pad asks
 * for an address, then talks UDP with 192.168.1.10. A console port is the pad's less 100:
 *   50120 picture in   50121 sound in   50122 controls out   50123 commands   50110 messages ("send a keyframe")
 *
 * The protocol follows Vanilla (https://github.com/vanilla-wiiu/vanilla, lib/gamepad: GPL, no version named, so used
 * here under this project's GPL-3.0-or-later, by its section 9), and the answers Nintendo's firmware 7677 gave a test
 * console in the emulator. The picture is each frame's bare slice data, as the hardware decoder takes it.
 * Not yet: NFC, and the screen's refresh kept in step with the console's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include "wup.h"
#include "wup_hw.h"
#include "wupk.h"
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#ifndef CLOCK
#define CLOCK (*(volatile u32 *)0xf0000408u)                  /* ~1 MHz (main.c) */
#endif
u32 clock_ms(void);                                       /* (main.c) */
int pair_main(void);                                      /* (pair.c) */
extern void (*wup__net_log)(const char *s);

enum { S_VID, S_AUD, S_HID, S_CMD, S_MSG, NSOCK };
static const u16 port[NSOCK] = { 50120, 50121, 50122, 50123, 50110 };
static int sk[NSOCK];
static void send_console(int s, const void *d, u32 n) {
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((u16)(port[s] - 100)), .sin_addr.s_addr = htonl(0xc0a8010a) };
    sendto(sk[s], d, n, MSG_DONTWAIT, (const struct sockaddr *)&a, sizeof a);
}
static void uic(u8 a, u8 b, u8 c, u8 n, int nq, void *in) { const u8 q[4] = { a, b, c, n }; WUPK->uic(q, nq, in, nq == 1 && a == 0x10 ? 1 : n); }

/* what came from the console, shown while there is no picture and when it ends: a photo of it says where it stops */
static struct { u32 rx[NSOCK], whole, begun, keys, lost, late, shown, cmd, odd[6], marked, asked, config, slow, mics, cams; u8 start[16]; } seen;             /* (start: the last frame's first header) */

/* ---- the picture. Packets of a frame come in order; one missing: the frame is dropped and a keyframe asked for.
   The decoder must never run dry, so it starts with HOLD frames ready */
#define HOLD 3
#define FRAME_MAX (150 * 1024)
static struct { u8 *d; u32 n; int key; } fr[HOLD];
static u32 nheld, vseq, asked_ms, video_on; static volatile u32 ask;
static volatile int video_open, want_open;                /* (opened by the main loop: this runs in the network's thread) */
static volatile u32 vts, vts_ms;                          /* the console's last picture time (microseconds), and when it came */
static int building;                                      /* a frame is being put together in fr[nheld] */
static void frame(u8 *d, u32 n, int key) {
    if (video_on) {
        if (!key && wup_video_need_key()) { ask = 1; video_on = 0; return; }
        if (!key) { if (wup_video_frame(d, n, 0)) { ask = 1; video_on = 0; } return; }
        video_on = 0;                                     /* (a keyframe starts the decoder again: held as the first was) */
    }
    if (key && nheld) { u8 *t = fr[0].d; fr[0].d = fr[nheld].d; fr[nheld].d = t; nheld = 0; }
    if (!nheld && !key) { ask = 1; return; }
    fr[nheld].n = n; fr[nheld].key = key;
    if (key) ask = 0;
    if (++nheld < HOLD) return;
    nheld = 0;
    if (!video_open) { want_open = 1; ask = 1; return; }
    for (int i = 0; i < HOLD; i++) if (wup_video_frame(fr[i].d, fr[i].n, fr[i].key)) { ask = 1; return; }
    video_on = 1; ask = 0; seen.shown++;
    gfx_brightness(256);
}
static void video_in(const u8 *p, u32 len) {
    static u32 n; static int key;
    u32 seq = (p[0] & 3u) << 8 | p[1], size = (p[2] & 7u) << 8 | p[3];
    if (size > len - 16) return;
    if (seq != ((vseq + 1) & 1023)) { seen.lost += (seq - vseq - 1) & 1023; building = 0; ask = 1; nheld = 0; video_on = 0; }   /* (between frames too: a whole one lost) */
    vseq = seq;
    if (p[2] & 0x40) { building = 1; n = 0; key = memchr(p + 8, 0x80, 8) != 0; seen.begun += (u32)key; }
    if (!building) return;
    if (n + size > FRAME_MAX) { building = 0; ask = 1; return; }
    memcpy(fr[nheld].d + n, p + 16, size); n += size;
    if (p[2] & 0x10) { building = 0; seen.whole++; seen.keys += (u32)key; frame(fr[nheld].d, n, key); }
}

/* packets in their order: one that comes early waits for those before it, up to 12 ms or WIN packets */
#define WIN 32
#define PKT (16 + 2048)                                   /* (their size has 11 bits) */
static u8 *wait_d; static u16 wait_n[WIN]; static u32 vnext, hole_ms; static int nwait, vstarted;
static void video_next(void) {                            /* the next in order, there or given up */
    u32 i = vnext % WIN;
    if (wait_n[i]) { video_in(wait_d + i * PKT, wait_n[i]); wait_n[i] = 0; nwait--; }
    vnext = (vnext + 1) & 1023;
}
static void video_wait(u32 now) {                         /* what can go on does; a hole too old is given up */
    while (nwait) {
        if (!wait_n[vnext % WIN]) {
            if (!hole_ms) hole_ms = now ? now : 1;
            if (now - hole_ms < 12) return;
        }
        while (!wait_n[vnext % WIN]) video_next();
        video_next(); hole_ms = 0;
    }
    hole_ms = 0;
}
static void video(const u8 *p, u32 len, u32 now) {
    static int back;
    if (len < 16 || len > PKT) return;
    vts = (u32)p[4] << 24 | (u32)p[5] << 16 | (u32)p[6] << 8 | p[7]; vts_ms = now;
    if (p[2] & 0x40) memcpy(seen.start, p, 16);
    if (memchr(p + 8, 0x80, 8)) seen.marked++;
    u32 seq = (p[0] & 3u) << 8 | p[1];
    if (!vstarted) { vstarted = 1; vnext = seq; vseq = seq - 1; }
    u32 d = (seq - vnext) & 1023;
    if (d >= 512) {                                       /* behind: too late, or (many in a row) counted anew */
        seen.late++;
        if (++back < 16) return;
        while (nwait) video_next();
        vnext = seq; d = 0;
    }
    back = 0;
    for (; d >= WIN; d--) video_next();
    u32 i = seq % WIN;
    if (!wait_n[i]) nwait++;
    memcpy(wait_d + i * PKT, p, len); wait_n[i] = (u16)len;
    video_wait(now);
}

static volatile u32 last_rx;
static void video_net(u32 from, const u8 *p, u32 len) {   /* (wup_net_direct) */
    u32 now = *WUPK->ms;
    if (!p) { video_wait(now); return; }
    if (from != 0xc0a8010a) return;
    last_rx = now;
    video(p, len, now);
    seen.rx[S_VID]++;
}

/* ---- sound (48 kHz stereo) and the motor */
static void audio(const u8 *p, u32 len) {
    static int motor;
    if (len < 8 || p[0] & 4) return;                      /* (bit 2: the picture's format, not sound) */
    u32 n = (u32)p[2] << 8 | p[3];
    if (n > len - 8) return;
    if (motor != (p[0] >> 3 & 1)) { motor ^= 1; wup_rumble(motor); }
    static int16_t s[1024];
    if (n > sizeof s) return;
    memcpy(s, p + 8, n);
    if (!(p[0] & 0x10) && wup_audio_queued() < 48000 / 10) wup_audio_queue(s, (int)(n / 4));
}

/* ---- the microphone, while the console asks for it: 512 bytes of 16 kHz mono each 16 ms, the sound's own header
   (Vanilla's: format 6, mono, a 10-bit count, the length) */
static int mic_want, mic_is;                              /* asked for; recording */
static void mic(void) {
    static int16_t in[3 * 256]; static int have; static u16 count;
    if (mic_want != mic_is) { if (mic_want) wup_mic_open(); else wup_mic_close(); mic_is = mic_want; have = 0; }
    if (!mic_is) return;
    int n = wup_mic_read(in + have, 3 * 256 - have);
    if (n > 0) have += n;
    if (have < 3 * 256) return;
    static u8 m[8 + 512] __attribute__((aligned(4)));
    int16_t *o = (int16_t *)(m + 8);
    for (int i = 0; i < 256; i++) o[i] = (int16_t)((in[3 * i] + in[3 * i + 1] + in[3 * i + 2]) / 3);   /* shortcut: a crude filter from 48 kHz, a proper one if voices sound harsh */
    m[0] = (u8)(0xd0 | (count >> 8 & 3)); m[1] = (u8)count; m[2] = 512 >> 8; m[3] = 0;
    send_console(S_AUD, m, sizeof m);
    count++; seen.mics++; have = 0;
}

/* ---- the camera, while the console asks for it: 640 x 480 from the hardware encoder, as it comes (bare slice data,
   the first after a start a keyframe), in packets like the console's own picture, to its picture port (the layout as
   Barista's, read from a real pad). Every frame needs the one before: none is dropped here, the next is read only
   when the last is out, and the encoder starts over by itself if that takes too long.
   shortcut: our sensor runs ~59 frames a second, a real pad sends ~30; halve it in kernel/src/camera.c if the console
   stumbles */
#define CAM_PART 1400
static int cam_want, cam_is;                              /* asked for; encoding */
static void cam(u32 now) {
    static u8 f[0x10000] __attribute__((aligned(4))), m[16 + CAM_PART] __attribute__((aligned(4)));
    static u32 len, pos, run, ts; static u16 seq; static int key;
    if (!cam_want || !video_open) { if (cam_is) { wup_camera_encode_close(); cam_is = 0; } return; }   /* (the encoder needs the decoder) */
    if (!cam_is) { if (wup_camera_encode_open()) return; cam_is = 1; len = 0; run = ~0u; }
    if (!len) {
        int n = wup_camera_encode_read(f, sizeof f);
        if (n <= 0) return;
        u32 r = wup_camera_encode_starts(); key = r != run; run = r;
        len = (u32)n; pos = 0; ts = vts + (now - vts_ms) * 1000;
    }
    for (int parts = 0; len && parts < 4 && wup_net_tx_room() > 6; parts++) {
        u32 k = len - pos < CAM_PART ? len - pos : CAM_PART, end = pos + k == len;
        m[0] = (u8)(0xf0 | (seq >> 8 & 3)); m[1] = (u8)seq;
        m[2] = (u8)((pos ? 0 : 0x40) | (end ? 0x30 : 0) | 8 | k >> 8); m[3] = (u8)k;   /* (frame begins, ends; a time) */
        m[4] = (u8)(ts >> 24); m[5] = (u8)(ts >> 16); m[6] = (u8)(ts >> 8); m[7] = (u8)ts;
        memset(m + 8, 0, 8);
        u8 *o = m + 8; if (key) *o++ = 0x80; *o = 0x82;   /* (keyframe; frame rate 59.94) */
        memcpy(m + 16, f + pos, k);
        send_console(S_VID, m, 16 + k);
        seq++; pos += k;
        if (end) { len = 0; seen.cams++; }
    }
}

/* ---- commands: {type 0 ask, 1 taken, 2 answer, 3 answer taken; what; length; number} (u16, little endian), then for
   "what" 0: 7E 01 ids[3] flags service method error[2] length[2] (big endian), data */
static u8 eeprom[0x300], uic_ver[4];                       /* (read once: the console asks for them over and over) */
int wiiu_region;                                          /* set in the menu: 0 the pad's own, 1 Japan, 2 America, 3 Europe */
static int bye;                                           /* the console said to turn off */
static u16 crc16(const u8 *p, u32 n) {
    u32 c = 0xffff;
    while (n--) { c ^= *p++; for (int i = 0; i < 8; i++) c = c & 1 ? c >> 1 ^ 0x8408 : c >> 1; }
    return (u16)c;
}
static void command(const u8 *p, u32 len) {
    static u8 r[20 + 4 + sizeof eeprom];
    u32 n = 0;
    if (len < 8) return;
    u32 size = p[4] | (u32)p[5] << 8;
    if (size > len - 8 || (p[0] != 0 && p[0] != 2) || p[1]) return;
    memcpy(r, p, 8); r[0]++; r[4] = r[5] = 0;             /* taken */
    send_console(S_CMD, r, 8);
    if (p[0]) return;
    const u8 *q = p + 8;
    if (p[2] == 0 && !p[3]) {
        if (size < 12) return;
        const u8 *a = q + 12; u32 an = size - 12, err = 0; u8 *o = r + 20;
        seen.cmd = (u32)q[6] << 8 | q[7];
        switch (seen.cmd) {
        case 0x000: { static const u8 v[8] = { 0x19, 0x0c, 0x01, 0x17, 0x19, 0x0c, 0x01, 0x17 }; memcpy(o, v, n = 8); break; }   /* firmware 7677 */
        case 0x00a: { static const u8 v[4] = { 0x04, 0x17, 0x02, 0x00 }; memset(o, 0, 4); if (an && !a[0]) memcpy(o, v, 4); n = 4; break; }
        case 0x404: {                                     /* board (mass production), chip (ES3), firmware, power chip ... */
            static const u8 v[28] = { 0, 0, 0, 11, 0, 0, 0, 0x40, 0x19, 0x0c, 0x01, 0x17, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0xc0, 0x22, 0x1f, 0, 0, 0x1c, 0x58 };
            memcpy(o, v, n = 28); memcpy(o + 12, uic_ver, 4); break;
        }
        case 0x405: case 0x40b: o[0] = 0; n = 1; break;
        case 0x408: break;                                /* (written and read back before the camera is opened) */
        case 0x409: { static const u8 v[4] = { 0x00, 0x02, 0x07, 0xde }; memcpy(o, v, n = 4); break; }
        case 0x40a: err = 5; break;
        case 0x41a: if (q[5] == 0x42) bye = 1; return;
        case 0x506: seen.config++; memcpy(o, uic_ver, 4); memcpy(o + 4, eeprom, sizeof eeprom); n = 4 + sizeof eeprom;
            if (wiiu_region >= 1 && wiiu_region <= 3) {   /* (the answer only: the pad's own chip keeps its region) */
                o[4 + 0x103] = (u8)(wiiu_region - 1);
                u16 c = crc16(o + 4 + 0x103, 1); o[4 + 0x104] = (u8)c; o[4 + 0x105] = (u8)(c >> 8);
            }
            break;
        case 0x50c: if (an < 4 || a[1] < 2 || a[1] + 2u > an || crc16(a + 2, a[1] - 2u) != (a[a[1]] | a[a[1] + 1] << 8)) err = 5; break;   /* (a setting for the pad: taken, not
                                                             stored: the pad's own settings are the menu's) */
        case 0x518: break;
        case 0x501: case 0x508: case 0x50a: case 0x516: if (!an) err = 5; break;   /* (not known either: yes to any data) */
        case 0x51d: if (an < 32) err = 5; break;          /* (what it sets is not known: Nintendo's says yes to 32 bytes) */
        default: err = 4;
            for (int i = 0; i < 6 && seen.odd[i] != seen.cmd; i++) if (!seen.odd[i]) { seen.odd[i] = seen.cmd; break; }
        }
        memcpy(r + 8, q, 12);
        r[11] = err ? 8 : 0; r[12] = 0;
        r[13] = (u8)((q[5] & 0x3c) << 3 | (q[5] >> 3 & 0xfc) | 1);
        r[16] = 0; r[17] = (u8)err; r[18] = (u8)(n >> 8); r[19] = (u8)n;
        n += 12;
    } else if (p[2] == 1 && !p[3]) {                      /* the microphone and camera (on or off: the microphone q[4], the camera q[16]) */
        if (size >= 5) mic_want = q[4] != 0;
        if (size >= 18) cam_want = q[16] != 0;
        static const u8 v[16] = { 0, 0x16, 0, 0x19, 0, 0, 0, 0, 0x80, 0, 0x40 };
        memcpy(r + 8, v, n = 16);
        r[8 + 13] = (u8)cam_want;                         /* (the pad says the camera is on while it runs) */
    } else if (p[2] != 2 || p[3]) return;                 /* (2: the time) */
    r[0] = 2; r[4] = (u8)n; r[5] = (u8)(n >> 8);
    send_console(S_CMD, r, 8 + n);
}

/* ---- the controls: the power chip's report as it is, but its first two bytes a count and the battery's level in it.
   The TV button stays here (held a second: the way out) */
static void controls(u32 now) {
    static u16 seen, count; static u32 sent, sent_us, batt_ms; static u8 batt;
    const volatile u8 *in = wup_input_report();
    u16 seq = (u16)(in[0] | in[1] << 8);
    if ((seq == seen && now - sent < 50) || CLOCK - sent_us < 5400) return;   /* (Nintendo's: 180 a second) */
    seen = seq; sent = now; sent_us = CLOCK;
    if (!batt_ms || now - batt_ms > 10000) { batt_ms = now ? now : 1; uic(0x10, 0, 0, 0, 1, &batt); }
    u8 m[128];
    for (int i = 0; i < 128; i++) m[i] = in[i];
    count++; m[0] = (u8)count; m[1] = (u8)(count >> 8);
    m[80] &= (u8)~0x20; m[83] = batt;
    send_console(S_HID, m, sizeof m);
}

static void say(const char *title, const char *sub) {
    gfx_fill(0, 0, GFX_W, GFX_H, RGB(0x10, 0x12, 0x16));
    gfx_text_c(&font_title, GFX_W / 2, 220, title, RGB(255, 255, 255));
    gfx_text_c(&font_label, GFX_W / 2, 264, sub, RGB(0xa0, 0xa6, 0xae));
    gfx_present_all(); gfx_brightness(256);
}
static void details(const char *title, const char *sub) {
    static char s[7][400]; int n = 0;
    snprintf(s[0], sizeof s[0], "Picture %u, %u lost, %u late, %u frames, %u of %u key, %u starts", (unsigned)seen.rx[S_VID], (unsigned)seen.lost, (unsigned)seen.late, (unsigned)seen.whole, (unsigned)seen.keys, (unsigned)seen.begun, (unsigned)seen.shown);
    snprintf(s[1], sizeof s[1], "Sound %u, commands %u (last %x), Wi-Fi %d/%x, radio lost %u", (unsigned)seen.rx[S_AUD], (unsigned)seen.rx[S_CMD], (unsigned)seen.cmd, WUPK->wifi_state(), (unsigned)WUPK->wifi_why(), (unsigned)WUPK->wifi_rx_lost());
    snprintf(s[2], sizeof s[2], "Asked %u, key packets %u, config %u, slowest %u ms, mic %u, cam %u", (unsigned)seen.asked, (unsigned)seen.marked, (unsigned)seen.config, (unsigned)seen.slow, (unsigned)seen.mics, (unsigned)seen.cams);
    for (int i = 0; i < 16; i++) n += snprintf(s[3] + n, sizeof s[3] - (size_t)n, "%02x%s", seen.start[i], i % 4 == 3 ? " " : "");
    n = snprintf(s[4], sizeof s[4], "Unknown:"); for (int i = 0; i < 6 && seen.odd[i]; i++) n += snprintf(s[4] + n, sizeof s[4] - (size_t)n, " %x", (unsigned)seen.odd[i]);
    wup_net_stats(s[5], sizeof s[5]);                     /* (two lines of it: frames, then lwIP's buffers) */
    s[6][0] = 0;
    char *cut = strstr(s[5], " pool_err"), *end = strstr(s[5], " heap_err"); if (end) *end = 0;
    if (cut) { strcpy(s[6], cut + 1); *cut = 0; }
    if ((cut = strstr(s[5], " txq_max"))) *cut = 0;
    gfx_fill(0, 0, GFX_W, GFX_H, RGB(0x10, 0x12, 0x16));
    gfx_text_c(&font_title, GFX_W / 2, 150, title, RGB(255, 255, 255));
    gfx_text_c(&font_label, GFX_W / 2, 194, sub, RGB(0xa0, 0xa6, 0xae));
    for (int i = 0; i < 7; i++) gfx_text_c(&font_label, GFX_W / 2, 240 + 34 * i, s[i], RGB(0xa0, 0xa6, 0xae));
    gfx_present_all(); gfx_brightness(256);
}
/* drawn by a less urgent thread: it takes up to 60 ms, and commands and controls would wait for it */
static int readout_thread = -1; static volatile int readout_on;
static void readout(void *arg) {
    (void)arg;
    while (readout_on) {
        details("Connected to the Wii U", "Waiting for the picture. Hold TV to leave");
        for (int i = 0; i < 50 && readout_on; i++) wup_thread_sleep(20);
    }
}
static void readout_stop(void) {
    readout_on = 0;
    if (readout_thread >= 0) wup_thread_join(readout_thread, 2000);
    readout_thread = -1;
}
static int way_out(void) {                                /* TV held for a second */
    static u32 since; u32 now = clock_ms();
    if (!(wup_buttons() & WUP_TV)) since = 0; else if (!since) since = now ? now : 1;
    return since && now - since > 1000;
}
static int cancelled(void) { return (wup_buttons() & WUP_B) || way_out(); }
static void stop_with(const char *title, const char *sub) {   /* shown until B */
    say(title, sub);
    while (wup_buttons() & WUP_B) wup_sleep(16);
    while (!cancelled() && !(wup_buttons() & WUP_SYNC)) wup_sleep(16);
    if (wup_buttons() & WUP_SYNC) pair_main();
}

int wiiu_main(void) {
    static u8 b[2048] __attribute__((aligned(4)));
    for (int i = 0; i < HOLD; i++) if (!(fr[i].d = malloc(FRAME_MAX))) return 1;
    if (!(wait_d = malloc(WIN * PKT))) return 1;
    say("Connecting to the Wii U", "Press B to cancel");
    int e = WUPK->wifi_console(1);                        /* (the radio starts again as Nintendo's: ~2 s) */
    if (e == -10) {
        say("Not Paired", "This GamePad doesn't know a Wii U yet. A: pair it now. B: back");
        while (wup_buttons()) wup_sleep(16);
        while (!cancelled()) { if (wup_buttons() & (WUP_A | WUP_SYNC)) return pair_main(); wup_sleep(16); }
        return 0;
    }
    if (e) { stop_with("Couldn't Start Wi-Fi", "Turn the GamePad off and on, then try again. B: back"); return 0; }
    for (int i = 0; i < 6; i++) uic(0x03, (u8)(0x11 + i / 2), (u8)(i % 2 * 0x80), 0x80, 4, eeprom + i * 0x80);
    uic(0x0b, 0, 0, 4, 1, uic_ver);

    int net = 0; u32 t0 = clock_ms();
    while (!wup_net_ip()) {
        int s = WUPK->wifi_state();
        if (!net && (wup_buttons() & WUP_SYNC)) return pair_main();
        if (s == 2 && !net) {
            say("Connecting to the Wii U", "Found it. Asking for an address");
            if (wup_net_start(WUPK->mac)) return 1;
            wup__net_log = 0;                             /* (no log lines onto the console's network) */
            wup_net_dhcp(); net = 1; t0 = clock_ms();
        }
        if (s == 4) {
            say("The Wii U Refused the Connection", "A: pair again. Y: use the pairing made in Nintendo's firmware. B: back");
            while (wup_buttons()) wup_sleep(16);
            while (!cancelled()) {
                unsigned p = wup_buttons();
                if (p & (WUP_A | WUP_SYNC)) return pair_main();
                if (p & WUP_Y) { WUPK->wifi_pairing(0, 0, 0, 0); return wiiu_main(); }
                wup_sleep(16);
            }
            return 0;
        }
        if (s == 3 || clock_ms() - t0 > 25000) {
            char m[80]; snprintf(m, sizeof m, "Turn the Wii U on and keep it close by (%x). B: back", (unsigned)WUPK->wifi_why());
            stop_with(net ? "The Wii U Didn't Answer" : "Wii U Not Found", net ? "It gave the GamePad no address. B: back" : m);
            return 0;
        }
        if (cancelled()) return 0;
        wup_sleep(16);
    }
    for (int i = 0; i < NSOCK; i++) {
        struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons(port[i]) };
        sk[i] = socket(AF_INET, SOCK_DGRAM, 0);
        int tos = 0x20;                                   /* (see the kernel's send_now) */
        if (i == S_CMD || i == S_AUD || i == S_VID) setsockopt(sk[i], IPPROTO_IP, IP_TOS, &tos, sizeof tos);
        if (sk[i] < 0 || bind(sk[i], (struct sockaddr *)&me, sizeof me)) return 1;
    }
    wup_audio_open();
    WUPK->red_led(1);                                     /* (purple: the pad is the Wii U's now) */
    say("Connected to the Wii U", "Waiting for the picture. Hold TV to leave");
    wup_log("wiiu: connected\n");
    ask = 1; last_rx = *WUPK->ms;
    int lost = 0; u32 pass = clock_ms();
    wup_net_direct(port[S_VID], video_net);
    readout_on = 1; readout_thread = wup_thread_start(readout, 0, 8192, -1);
    while (!way_out() && !bye && !lost) {
        wup_sleep(1);
        u32 t = clock_ms(); if (t - pass > seen.slow) seen.slow = t - pass;
        pass = t;
        for (int i = 0; i < NSOCK; i++)
            for (int k = 0; k < 64; k++) {
                struct sockaddr_in from; socklen_t fl = sizeof from;
                int n = (int)recvfrom(sk[i], b, sizeof b, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
                if (n <= 0) break;
                if (from.sin_addr.s_addr != htonl(0xc0a8010a)) continue;
                last_rx = *WUPK->ms;
                if (i == S_AUD) audio(b, (u32)n); else if (i == S_CMD) command(b, (u32)n);
                else if (i == S_MSG && b[0] == 1 && cam_is) {   /* (as the pad asks the console for a keyframe) */
                    static u32 at; if (clock_ms() - at > 1000) { at = clock_ms(); wup_camera_encode_restart(); }
                }
                seen.rx[i]++;
            }
        u32 now = clock_ms();
        if (want_open && !video_open) { readout_stop(); gfx_brightness(0); video_open = !wup_video_open(); want_open = 0; }
        controls(now);
        mic();
        cam(now);
        if (ask && now - asked_ms > 100) {
            static const u8 m[4] = { 1 };                 /* (each second one at priority 1: which of them a console heeds is not known) */
            int tos = seen.asked++ & 1 ? 0x20 : 0;
            setsockopt(sk[S_MSG], IPPROTO_IP, IP_TOS, &tos, sizeof tos);
            asked_ms = now; send_console(S_MSG, m, 4);
        }
        if (WUPK->wifi_state() != 2 && (int)(*WUPK->ms - last_rx) > 8000) lost = 1;
    }
    mic_want = 0; mic();                                  /* (off) */
    cam_want = 0; cam(0);
    WUPK->red_led(0);
    wup_net_direct(0, 0);
    readout_stop();
    wup_rumble(0);
    gfx_brightness(0); wup_video_close();                 /* (the screen was the decoder's) */
    if (bye) WUPK->power_off();                           /* (with the console, as the stock firmware does) */
    details(lost ? "Connection Lost" : "Disconnected", "B: back");
    while (wup_buttons() & (WUP_B | WUP_TV)) wup_sleep(16);
    while (!(wup_buttons() & WUP_B)) wup_sleep(16);
    static char st[400]; wup_net_stats(st, sizeof st); wup_log("wiiu: ended: "); wup_log(st); wup_log("\n");
    return 0;
}
