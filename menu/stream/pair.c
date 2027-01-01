/* Pairing with a Wii U (the Streamer run with "pair"): the four symbols the TV shows are tapped in, the console is looked
 * for, and Wi-Fi Protected Setup (wps.c) gets its network's name and key, which the kernel keeps (WUPK->wifi_pairing).
 * Nintendo's own pairing, in the power chip, is never touched. The radio is used as Nintendo's firmware 7677 used it with
 * a test console in the emulator. */
#include <stdio.h>
#include <string.h>
#include "wup.h"
#include "wupk.h"
#include "bearssl.h"
#include "wps.h"
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#define CLOCK (*(volatile u32 *)0xf0000408u)            /* ~1 MHz */
#define BACK RGB(0x10, 0x12, 0x16)
#define GREY RGB(0xa0, 0xa6, 0xae)
#define WHITE RGB(255, 255, 255)
#define PINK RGB(0xf6, 0x4f, 0x8f)
u32 clock_ms(void);                                     /* (main.c) */
int wiiu_main(void);                                    /* (wiiu.c) */

static char detail[80];                                 /* how far a failed exchange got, for a report */
static int best, way;                                  /* way: which kind of join (WAYS) is being tried */
static void note(int step, int why, int frames) {       /* the attempt that got furthest stays */
    static const char *const end[] = { "no answer", "the console ended it", "its message didn't check out", "its message came in pieces" };
    if (step < best) return;
    u32 r = WUPK->wifi_why();                           /* (the radio's last complaint: event.status) */
    best = step; snprintf(detail, sizeof detail, "Step %d of 8, %s, %d received, radio %u.%u, way %d", step, end[why], frames, (unsigned)(r >> 16), (unsigned)(r & 0xffff), way + 1);
}
static int held_b(void) { return (wup_buttons() & (WUP_B | WUP_TV)) != 0; }
/* a message; with yes, A's word: waits -> 1 for A, 0 for B. Without: shown, and returns at once */
static int tell(const char *title, const char *line, const char *yes) {
    gfx_fill(0, 0, GFX_W, GFX_H, BACK);
    gfx_text_c(&font_title, GFX_W / 2, 210, title, WHITE);
    gfx_text_c(&font_label, GFX_W / 2, 254, line, GREY);
    char s[64]; snprintf(s, sizeof s, yes ? "A: %s    B: back" : "B: cancel", yes);
    gfx_text_c(&font_label, GFX_W / 2, 320, s, GREY);
    if (detail[0]) gfx_text_c(&font_label, GFX_W / 2, 380, detail, GREY);
    gfx_present_all(); gfx_brightness(256);
    if (!yes) return 0;
    while (wup_buttons() & (WUP_A | WUP_B)) wup_sleep(16);
    for (;;) { if (wup_buttons() & WUP_A) return 1; if (held_b()) return 0; wup_sleep(16); }
}

/* ---- the symbols: spade 0, heart 1, diamond 2, club 3, in Nintendo's order on the screen */
static const u8 order[4] = { 0, 2, 1, 3 };
static void tri(int x1, int y1, int x2, int y2, int x3, int y3, px_t c) {
    const int p[6] = { x1 * 16, y1 * 16, x2 * 16, y2 * 16, x3 * 16, y3 * 16 }; gfx_poly(0, 0, p, 3, c);
}
static void symbol(int which, int x, int y, int r, px_t c) {   /* centred on x, y; about 2r high */
    int q = r * 11 / 20, h = r * 9 / 20;
    if (which == 2) { tri(x - r * 3 / 4, y, x, y - r, x + r * 3 / 4, y, c); tri(x - r * 3 / 4, y, x, y + r, x + r * 3 / 4, y, c); return; }
    if (which == 1) { gfx_circle(x - h, y - r / 3, q, c, 256); gfx_circle(x + h, y - r / 3, q, c, 256); tri(x - r * 19 / 20, y - r / 10, x, y + r, x + r * 19 / 20, y - r / 10, c); return; }
    if (which == 0) { gfx_circle(x - h, y + r / 4, q, c, 256); gfx_circle(x + h, y + r / 4, q, c, 256); tri(x - r * 19 / 20, y + r / 10, x, y - r, x + r * 19 / 20, y + r / 10, c); }
    else { int d = r * 9 / 20; gfx_circle(x, y - r / 2, d, c, 256); gfx_circle(x - r / 2, y + r / 5, d, c, 256); gfx_circle(x + r / 2, y + r / 5, d, c, 256); gfx_circle(x, y, r / 4, c, 256); }
    tri(x - r * 2 / 5, y + r, x, y, x + r * 2 / 5, y + r, c);      /* (the stem) */
}
#define KEY_Y 300
#define KEY_W 110
static int key_x(int i) { return GFX_W / 2 - 2 * (KEY_W + 16) - 32 + i * (KEY_W + 16); }   /* (the fifth: back) */
static void enter_draw(const u8 *in, int n, int sel) {
    gfx_fill(0, 0, GFX_W, GFX_H, BACK);
    gfx_text_c(&font_title, GFX_W / 2, 74, "Pair with Wii U", WHITE);
    gfx_text_c(&font_label, GFX_W / 2, 116, "Press SYNC on the Wii U, then tap the symbols the TV shows.", GREY);
    for (int i = 0; i < 4; i++) {
        int x = GFX_W / 2 - 150 + i * 100;
        gfx_rrect(x - 40, 160, 80, 80, 14, RGB(0x1e, 0x22, 0x28), 256);
        if (i < n) symbol(in[i], x, 200, 24, WHITE);
    }
    for (int i = 0; i < 5; i++) {
        int x = key_x(i);
        gfx_rrect(x, KEY_Y, KEY_W, KEY_W, 18, i == sel ? PINK : RGB(0x2c, 0x31, 0x38), 256);
        if (i < 4) symbol(order[i], x + KEY_W / 2, KEY_Y + KEY_W / 2, 32, WHITE);
        else { tri(x + 28, KEY_Y + 55, x + 58, KEY_Y + 30, x + 58, KEY_Y + 80, WHITE); gfx_fill(x + 56, KEY_Y + 46, 28, 18, WHITE); }
    }
    gfx_text_c(&font_label, GFX_W / 2, 455, "B: back", GREY);
    gfx_present_all(); gfx_brightness(256);
}
static int enter(u8 in[4]) {                             /* -> 1, or 0: back */
    int n = 0, sel = 0, finger = 0, old = -1;
    enter_draw(in, n, sel);
    while (wup_buttons() || wup_touch(0, 0)) wup_sleep(16);
    while (n < 4) {
        int x, y, t = wup_touch(&x, &y), pick = -1; unsigned p = wup_pressed();
        if (t && !finger && y >= KEY_Y && y < KEY_Y + KEY_W) for (int i = 0; i < 5; i++) if (x >= key_x(i) && x < key_x(i) + KEY_W) pick = sel = i;
        finger = t;
        if (p & WUP_B) return 0;
        if ((p & WUP_LEFT) && sel > 0) sel--;
        if ((p & WUP_RIGHT) && sel < 4) sel++;
        if (p & WUP_A) pick = sel;
        if (pick >= 0 && pick < 4) in[n++] = order[pick];
        if (pick == 4 && n) n--;
        if (sel != old || pick >= 0) { old = sel; enter_draw(in, n, sel); }
        wup_sleep(8);
    }
    wup_sleep(250);                                     /* (the last one seen) */
    return 1;
}

/* ---- the radio */
static u8 io[8192 + 64] __attribute__((aligned(32)));
static int ioctl(u32 cmd, const void *d, u32 dn, u32 n, int set) { memset(io, 0, n); if (d) memcpy(io, d, dn); return WUPK->wifi_ioctl(cmd, io, n, set); }
static int set32(u32 cmd, u32 v) { int e = -1; for (int i = 0; i < 4 && e; i++) { e = ioctl(cmd, &v, 4, 4, 1); if (e) wup_sleep(200); } return e; }
typedef struct { u8 ssid[32], bssid[6]; u32 n; int rssi; } console_t;
static int pairing_now(const u8 *ie, u32 n) {           /* its beacon: Nintendo's setup element, a PIN awaited (1041 "selected registrar") */
    for (u32 o = 0; o + 2 <= n && o + 2 + ie[o + 1] <= n; o += 2 + ie[o + 1]) {
        const u8 *e = ie + o + 2; u32 l = ie[o + 1];
        if (ie[o] != 221 || l < 4 || memcmp(e, "\xa4\xc0\xe1\xf4", 4)) continue;
        for (u32 a = 4; a + 4 <= l; a += 4 + ((u32)e[a + 2] << 8 | e[a + 3]))
            if (e[a] == 0x10 && e[a + 1] == 0x41 && a + 4 < l && e[a + 4]) return 1;
    }
    return 0;
}
static int look(console_t *c, int max) {                 /* consoles waiting for a GamePad, the nearest first */
    u8 p[68]; int n = 0, e;
    memset(p, 0, sizeof p); memset(p + 36, 0xff, 6); p[42] = 2; memset(p + 44, 0xff, 16);
    if (ioctl(50, p, sizeof p, sizeof p, 1)) { wup_sleep(500); return 0; }
    for (int t = 0; t < 40; t++) { wup_sleep(100); if (held_b()) return 0; }
    for (int t = 0; ; t++) {
        const u32 room = 8192;
        e = ioctl(51, &room, 4, 8192, 0);
        if (e != -25 || t > 30) break;                  /* (still scanning) */
        wup_sleep(200);
    }
    if (e) return 0;
    u32 len, count; memcpy(&len, io, 4); memcpy(&count, io + 8, 4);
    if (len > 8192) len = 8192;
    for (u32 o = 12; count-- && o + 124 <= len && n < max; ) {
        const u8 *b = io + o; u32 l, il; memcpy(&l, b + 4, 4); memcpy(&il, b + 120, 4);
        u32 at = b[116] | (u32)b[117] << 8;
        if (l < 124 || l > len - o) break;
        if (b[18] && b[18] <= 32 && at <= l && il <= l - at && pairing_now(b + at, il)) {
            console_t k; memcpy(k.ssid, b + 19, 32); k.n = b[18]; memcpy(k.bssid, b + 8, 6); k.rssi = (int16_t)(b[78] | b[79] << 8);
            int j = n++; for (; j && c[j - 1].rssi < k.rssi; j--) c[j] = c[j - 1];
            c[j] = k;
        }
        o += l;
    }
    return n;
}
static u8 box[WPS_FRAME]; static volatile u32 box_n;     /* a frame from the radio's task; the console sends the next after our answer */
static void rx(const u8 *e, uint32_t n) { if (!box_n && n >= 18 && n <= sizeof box && e[12] == 0x88 && e[13] == 0x8e) { memcpy(box, e, n); __asm__ volatile("" ::: "memory"); box_n = n; } }
static void noise(u8 out[80]) {                          /* the sensors' last bits and the clock around sleeps */
    br_sha256_context c; br_sha256_init(&c);
    for (int i = 0; i < 64; i++) {
        u8 r[128]; for (int k = 0; k < 128; k++) r[k] = wup_input_report()[k];
        u32 t = CLOCK; br_sha256_update(&c, r, sizeof r); br_sha256_update(&c, &t, 4); br_sha256_update(&c, (const void *)WUPK->mac, 6);
        wup_sleep(5);
    }
    for (u8 i = 0; i < 3; i++) { u8 h[32]; br_sha256_context d = c; br_sha256_update(&d, &i, 1); br_sha256_out(&d, h); memcpy(out + 32 * i, h, i == 2 ? 16 : 32); }
}
/* The first is what Nintendo's firmware does with a test console in the emulator. A real console turned that one down
 * (the join never happened), so the others are tried in turn: by name only, as the join that connects does, and with
 * other ciphers announced. */
#define WAYS 4
static const struct { u8 wsec, by_name; } ways[WAYS] = { { 2, 0 }, { 2, 1 }, { 0, 1 }, { 6, 0 } };
static int exchange(const console_t *c, const u8 *symbols, wps_net_t *net) {
    static u8 out[WPS_FRAME]; u8 rnd[80], j[50]; int e, k = 0, s = WPS_FAILED, frames = 0, why = 0;
    /* as Nintendo's: infrastructure, open system, "TKIP" (the network says it is protected), no WPA, this very console */
    if (set32(20, 1) || set32(22, 0) || set32(134, ways[way].wsec) || set32(165, 0)) { note(1, 0, 0); return WPS_FAILED; }
    memset(j, 0, sizeof j); j[0] = (u8)c->n; memcpy(j + 4, c->ssid, c->n); memcpy(j + 36, c->bssid, 6);
    u32 jn = ways[way].by_name ? 36 : sizeof j;
    for (int t = 0; ; t++) {
        if (!(t % 30) && ioctl(26, j, jn, jn, 1)) { note(1, 0, 0); return WPS_FAILED; }   /* (asked again: one look can miss it) */
        wup_sleep(100);
        if (held_b() || t > 70) { note(2, 0, 0); goto out; }
        e = ioctl(23, 0, 0, 8, 0);
        if (!e && !memcmp(io, c->bssid, 6)) break;
    }
    noise(rnd); wps_begin((const u8 *)WUPK->mac, c->bssid, symbols, rnd); memset(rnd, 0, sizeof rnd);
    box_n = 0; WUPK->wifi_hooks(rx, 0);
    k = wps_hello(out); WUPK->wifi_tx(out, (u32)k);
    u32 t0 = clock_ms(), asked = t0; int heard = 0;
    while (clock_ms() - t0 < 40000 && !held_b()) {
        if (box_n) {
            static u8 in[WPS_FRAME]; u32 n = box_n; memcpy(in, box, n); box_n = 0; heard = 1; frames++;
            k = wps_frame(in, n, out); s = wps_state(net);
            if (k) WUPK->wifi_tx(out, (u32)k);
            if (s) break;
        } else if (!heard && clock_ms() - asked > 2000) { asked = clock_ms(); k = wps_hello(out); WUPK->wifi_tx(out, (u32)k); }
        wup_sleep(2);
    }
    if (s == WPS_GOING) s = WPS_FAILED;
    {   /* 3: nothing heard, 4: heard, 5..8: our M1, M3, M5, M7 went out */
        int m = wps_step(&why);
        note(m ? 4 + m / 2 : heard ? 4 : 3, why, frames);
    }
    wup_sleep(300);                                     /* (our last word on its way) */
out:
    WUPK->wifi_hooks(0, 0); wps_end();
    ioctl(52, 0, 0, 4, 1);                              /* (leave) */
    return s;
}

int pair_main(void) {
    static u8 in[4]; static wps_net_t net; static console_t c[4];
    for (;;) {
        detail[0] = 0; best = 0;
        if (!enter(in)) return 0;
        tell("Looking for the Wii U", "Keep the symbols on the TV.", 0);
        int e = WUPK->wifi_console(2), s = WPS_FAILED, found = 0;
        if (e) { if (!tell("Couldn't Start Wi-Fi", "Turn the GamePad off and on if it happens again.", "try again")) return 0; continue; }
        int tries = 0;
        for (u32 t0 = clock_ms(); s == WPS_FAILED && clock_ms() - t0 < 60000 && !held_b(); ) {
            int n = look(c, 4);
            for (int i = 0; i < n && s == WPS_FAILED && !held_b(); i++) { if (!found++) tell("Pairing", "Found it. This takes a few seconds.", 0); way = tries++ % WAYS; s = exchange(&c[i], in, &net); }
        }
        if (s == WPS_DONE) {
            detail[0] = 0;
            e = WUPK->wifi_pairing(net.ssid, net.ssid_len, net.key, net.key_len); memset(&net, 0, sizeof net);
            if (e) { tell("Couldn't Save the Pairing", "The Wii U agreed, but the GamePad couldn't store it.", "OK"); return 0; }
            return tell("Paired", "This GamePad now knows your Wii U.", "connect now") ? wiiu_main() : 0;
        }
        if (held_b()) { while (held_b()) wup_sleep(16); continue; }
        if (!(s == WPS_REFUSED ? tell("Those Symbols Didn't Match", "The Wii U may show new ones now.", "try again")
              : found ? tell("The Pairing Didn't Finish", "Press SYNC on the Wii U again for new symbols.", "try again")
              : tell("Wii U Not Found", "Keep it close by, with the symbols on the TV.", "try again"))) return 0;
    }
}
