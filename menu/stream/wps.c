/* Wi-Fi Protected Setup, a GamePad's side (the "enrollee"), as a Wii U wants it: the PIN is the four symbols (spade 0,
 * heart 1, diamond 2, club 3) and then 5678, and the key derivation key is turned left by 3 bytes. Otherwise the
 * standard: EAP over Ethernet frames, M1 to M8, each message signed with a key from a Diffie-Hellman exchange (1536
 * bits), each half of the PIN shown by both sides to be known before the network's key is sent.
 *
 * From the standard, Vanilla's changes to hostap (github.com/vanilla-wiiu/drc-hostap) and what Nintendo's firmware 7677
 * sent a test console in the emulator (emulator/tools/pairing_console.py); M1 says of the pad what Nintendo's says. */
#include <string.h>
#include "bearssl.h"
#include "wps.h"
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
/* BearSSL's big numbers (its src/inner.h: 31-bit words, the first one the length) */
extern void br_i31_decode(u32 *x, const void *src, size_t len);
extern u32 br_i31_decode_mod(u32 *x, const void *src, size_t len, const u32 *m);
extern void br_i31_encode(void *dst, size_t len, const u32 *x);
extern u32 br_i31_ninv31(u32 x);
extern u32 br_i31_modpow_opt(u32 *x, const unsigned char *e, size_t elen, const u32 *m, u32 m0i, u32 *tmp, size_t twlen);

#define PK 192
static const u8 prime[PK] = {                          /* RFC 3526's 1536-bit group (5), generator 2 */
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xc9,0x0f,0xda,0xa2,0x21,0x68,0xc2,0x34,0xc4,0xc6,0x62,0x8b,0x80,0xdc,0x1c,0xd1,
    0x29,0x02,0x4e,0x08,0x8a,0x67,0xcc,0x74,0x02,0x0b,0xbe,0xa6,0x3b,0x13,0x9b,0x22,0x51,0x4a,0x08,0x79,0x8e,0x34,0x04,0xdd,
    0xef,0x95,0x19,0xb3,0xcd,0x3a,0x43,0x1b,0x30,0x2b,0x0a,0x6d,0xf2,0x5f,0x14,0x37,0x4f,0xe1,0x35,0x6d,0x6d,0x51,0xc2,0x45,
    0xe4,0x85,0xb5,0x76,0x62,0x5e,0x7e,0xc6,0xf4,0x4c,0x42,0xe9,0xa6,0x37,0xed,0x6b,0x0b,0xff,0x5c,0xb6,0xf4,0x06,0xb7,0xed,
    0xee,0x38,0x6b,0xfb,0x5a,0x89,0x9f,0xa5,0xae,0x9f,0x24,0x11,0x7c,0x4b,0x1f,0xe6,0x49,0x28,0x66,0x51,0xec,0xe4,0x5b,0x3d,
    0xc2,0x00,0x7c,0xb8,0xa1,0x63,0xbf,0x05,0x98,0xda,0x48,0x36,0x1c,0x55,0xd3,0x9a,0x69,0x16,0x3f,0xa8,0xfd,0x24,0xcf,0x5f,
    0x83,0x65,0x5d,0x23,0xdc,0xa3,0xad,0x96,0x1c,0x62,0xf3,0x56,0x20,0x85,0x52,0xbb,0x9e,0xd5,0x29,0x07,0x70,0x96,0x96,0x6d,
    0x67,0x0c,0x35,0x4e,0x4a,0xbc,0x98,0x04,0xf1,0x74,0x6c,0x08,0xca,0x23,0x73,0x27,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff };

enum { AUTHENTICATOR = 0x1005, CONFIG_ERROR = 0x1009, CREDENTIAL = 0x100e, AUTH_TYPE = 0x1003, CIPHER = 0x100f, E_HASH1 = 0x1014, E_HASH2,
       E_SNONCE1, E_SNONCE2, SEALED, E_NONCE = 0x101a, KEY_WRAP_AUTH = 0x101e, MAC = 0x1020, TYPE = 0x1022, NET_KEY = 0x1027, PUBKEY = 0x1032,
       R_NONCE = 0x1039, R_HASH1 = 0x103d, R_HASH2, R_SNONCE1, R_SNONCE2, SSID = 0x1045, VERSION = 0x104a };
enum { M1 = 4, M2 = 5, M3 = 7, M4, M5, M6, M7, M8, NACK = 14, DONE };
enum { OP_START = 1, OP_NACK = 3, OP_MSG, OP_DONE };

static struct {
    u8 mac[6], bssid[6], pin[8], x[32], n1[16], n2[16], es[2][16], iv[16];   /* x: the private number */
    u8 pke[PK], pkr[PK], auth[32], wrap[16], psk[2][16], rh[2][32];
    u8 last[1000]; u32 last_n;                         /* the message before: each signature covers it too */
    u8 sent[WPS_FRAME]; u32 sent_n; int sent_id;       /* the last answer, for a question asked again */
    int want, state, why; wps_net_t net;
} w;

typedef struct { const void *d; u32 n; } part;
static void mac_of(const u8 *k, u32 kn, const part *p, int np, u8 out[32]) {
    br_hmac_key_context kc; br_hmac_context c;
    br_hmac_key_init(&kc, &br_sha256_vtable, k, kn); br_hmac_init(&c, &kc, 32);
    for (int i = 0; i < np; i++) br_hmac_update(&c, p[i].d, p[i].n);
    br_hmac_out(&c, out);
}
#define MAC_OF(k, kn, out, ...) do { const part p_[] = { __VA_ARGS__ }; mac_of(k, kn, p_, sizeof p_ / sizeof p_[0], out); } while (0)
static int same(const u8 *a, const u8 *b, u32 n) { u8 d = 0; while (n--) d |= *a++ ^ *b++; return !d; }

static int power(const u8 *base, u32 bn, u8 out[PK]) { /* base ^ x mod the prime */
    static u32 m[2 + PK * 8 / 31], b[2 + PK * 8 / 31], t[6 * (2 + PK * 8 / 31)];
    br_i31_decode(m, prime, PK);
    if (!br_i31_decode_mod(b, base, bn, m)) return -1;
    int ok = br_i31_modpow_opt(b, w.x, sizeof w.x, m, br_i31_ninv31(m[1]), t, sizeof t / sizeof t[0]);
    br_i31_encode(out, PK, b);
    memset(b, 0, sizeof b); memset(t, 0, sizeof t);
    return ok ? 0 : -1;
}

/* ---- attributes: type, length (big endian), value */
static u8 *put(u8 *o, u32 type, const void *v, u32 n) { o[0] = (u8)(type >> 8); o[1] = (u8)type; o[2] = (u8)(n >> 8); o[3] = (u8)n; memcpy(o + 4, v, n); return o + 4 + n; }
static const u8 *get(const u8 *p, u32 n, u32 type, u32 len, u32 *got) {   /* len: what it must be, or 0: any (*got) */
    while (n >= 4) {
        u32 t = (u32)p[0] << 8 | p[1], l = (u32)p[2] << 8 | p[3];
        if (l > n - 4) return NULL;
        if (t == type) { if (got) *got = l; return !len || l == len ? p + 4 : NULL; }
        p += 4 + l; n -= 4 + l;
    }
    return NULL;
}

/* ---- our messages */
static u8 *head(u8 *o, u8 type) { static const u8 v = 0x10; o = put(o, VERSION, &v, 1); return put(o, TYPE, &type, 1); }
static u8 *m1(u8 *o) {
    static const u8 uuid[16] = { 0x22, 0x21, 2, 3, 4, 5, 6, 7, 8, 9, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f };
    static const struct { u16 type; u8 n; const char *v; } about[] = {
        { 0x1004, 2, "\0\x3f" }, { 0x1010, 2, "\0\x0f" }, { 0x100d, 1, "\1" }, { 0x1008, 2, "\0\x8c" }, { 0x1044, 1, "\1" }, { 0x1021, 8, "Broadcom" },
        { 0x1023, 19, "WPS Wireless Client" }, { 0x1024, 4, "1234" }, { 0x1042, 4, "5678" }, { 0x1054, 8, "\0\1\xa4\xc0\xe1\xf4\0\1" },
        { 0x1011, 15, "Broadcom Client" }, { 0x103c, 1, "\2" }, { 0x1002, 2, "\0\0" }, { 0x1012, 2, "\0\0" }, { 0x1009, 2, "\0\0" },
        { 0x102d, 4, "\x80\0\0\0" } };
    static const u8 two = 2;
    if (power(&two, 1, w.pke)) { w.state = WPS_FAILED; return o; }
    o = head(o, M1); o = put(o, 0x1047, uuid, 16); o = put(o, MAC, w.mac, 6); o = put(o, E_NONCE, w.n1, 16); o = put(o, PUBKEY, w.pke, PK);
    for (u32 i = 0; i < sizeof about / sizeof about[0]; i++) o = put(o, about[i].type, about[i].v, about[i].n);
    return o;
}
static u8 *sealed(u8 *o, u32 type, const u8 *secret) { /* one secret, signed and encrypted */
    u8 b[16 + 48], h[32]; br_aes_ct_cbcenc_keys k;
    u8 *e = put(b + 16, type, secret, 16);
    MAC_OF(w.auth, 32, h, { b + 16, (u32)(e - b - 16) });
    e = put(e, KEY_WRAP_AUTH, h, 8);
    u32 n = (u32)(e - b - 16), pad = 16 - n % 16;
    memset(e, (int)pad, pad); n += pad;
    br_aes_ct_cbcenc_init(&k, w.wrap, 16);
    memcpy(b, w.iv, 16);
    u8 iv[16]; memcpy(iv, w.iv, 16);
    br_aes_ct_cbcenc_run(&k, iv, b + 16, n);
    MAC_OF(w.auth, 32, h, { w.iv, 16 }, { w.es[0], 16 }); memcpy(w.iv, h, 16);   /* (the next one's) */
    return put(o, SEALED, b, 16 + n);
}
static u32 signed_(u8 *msg, u8 *o) {                   /* covers the message before and this one -> its length */
    u8 h[32];
    MAC_OF(w.auth, 32, h, { w.last, w.last_n }, { msg, (u32)(o - msg) });
    return (u32)(put(o, AUTHENTICATOR, h, 8) - msg);
}
static u32 refusal(u8 *msg, u8 error) {
    u8 e[2] = { 0, error }, *o = head(msg, NACK);
    o = put(o, E_NONCE, w.n1, 16); o = put(o, R_NONCE, w.n2, 16);
    return (u32)(put(o, CONFIG_ERROR, e, 2) - msg);
}

/* ---- the console's messages */
static int keys(void) {
    static const char label[] = "Wi-Fi Easy and Secure Key Derivation";
    static const u8 bits[4] = { 0, 0, 2, 0x80 };
    u8 s[PK], h[32], kdk[32]; br_sha256_context c;
    if (power(w.pkr, PK, s)) return -1;
    br_sha256_init(&c); br_sha256_update(&c, s, PK); br_sha256_out(&c, h);
    memset(s, 0, sizeof s);
    MAC_OF(h, 32, kdk, { w.n1, 16 }, { w.mac, 6 }, { w.n2, 16 });
    memcpy(h, kdk + 3, 29); memcpy(h + 29, kdk, 3);    /* (Nintendo's) */
    for (u8 i = 1; i <= 2; i++) {
        u8 n[4] = { 0, 0, 0, i }, k[32];
        MAC_OF(h, 32, k, { n, 4 }, { label, sizeof label - 1 }, { bits, 4 });
        if (i == 1) memcpy(w.auth, k, 32); else memcpy(w.wrap, k, 16);
    }
    for (int i = 0; i < 2; i++) { MAC_OF(w.auth, 32, h, { w.pin + 4 * i, 4 }); memcpy(w.psk[i], h, 16); }
    return 0;
}
static void half(int i, const u8 *nonce, u8 out[32]) { MAC_OF(w.auth, 32, out, { nonce, 16 }, { w.psk[i], 16 }, { w.pke, PK }, { w.pkr, PK }); }
static int open_(const u8 *m, u32 n, u8 *b, u32 max) { /* what is sealed in it -> its length without the signature, or -1 */
    u32 l; const u8 *s = get(m, n, SEALED, 0, &l); br_aes_ct_cbcdec_keys k; u8 iv[16], h[32];
    if (!s || l < 48 || l % 16 || l - 16 > max) return -1;
    memcpy(iv, s, 16); l -= 16; memcpy(b, s + 16, l);
    br_aes_ct_cbcdec_init(&k, w.wrap, 16); br_aes_ct_cbcdec_run(&k, iv, b, l);
    u32 pad = b[l - 1];
    if (!pad || pad > 16 || l < pad + 12) return -1;
    l -= pad + 12;
    MAC_OF(w.auth, 32, h, { b, l });
    return b[l] == KEY_WRAP_AUTH >> 8 && b[l + 1] == (KEY_WRAP_AUTH & 255) && !b[l + 2] && b[l + 3] == 8 && same(b + l + 4, h, 8) ? (int)l : -1;
}
static int network(const u8 *p, u32 n) {               /* M8's credential */
    u32 cn, sn, kn; const u8 *c = get(p, n, CREDENTIAL, 0, &cn), *s, *k, *a, *e;
    if (!c || !(s = get(c, cn, SSID, 0, &sn)) || !(k = get(c, cn, NET_KEY, 0, &kn)) || !(a = get(c, cn, AUTH_TYPE, 2, 0)) || !(e = get(c, cn, CIPHER, 2, 0))) return -1;
    if (!sn || sn > 32 || kn < 8 || kn > 64 || !(a[1] & 0x20) || !(e[1] & 8)) return -1;   /* (WPA2 with a key, AES: the only kind the pad joins) */
    memcpy(w.net.ssid, s, sn); w.net.ssid_len = sn; memcpy(w.net.key, k, kn); w.net.key_len = kn;
    return 0;
}
/* a message -> ours in msg: its length, *op its kind */
static u32 answer(const u8 *m, u32 n, u8 *msg, int *op) {
    u8 b[400], h[32]; int l; u8 *o;
    const u8 *t = get(m, n, TYPE, 1, 0), *a;
    if (!t) return 0;
    if (*t == NACK) { a = get(m, n, CONFIG_ERROR, 2, 0); w.state = a && a[1] == 18 ? WPS_REFUSED : WPS_FAILED; w.why = 1; *op = OP_NACK; return refusal(msg, 0); }
    *op = OP_MSG;
    if (*t != w.want || n > sizeof w.last) goto bad;
    if (!(a = get(m, n, E_NONCE, 16, 0)) || !same(a, w.n1, 16)) goto bad;
    if (*t == M2) {
        u32 pn; const u8 *r = get(m, n, R_NONCE, 16, 0), *p = get(m, n, PUBKEY, 0, &pn);
        if (!r || !p || !pn || pn > PK) goto bad;
        memcpy(w.n2, r, 16); memset(w.pkr, 0, PK); memcpy(w.pkr + PK - pn, p, pn);
        if (keys()) goto bad;
    }
    /* its signature, the last attribute: over our message before it and all of it but this */
    if (n < 12 || get(m, n, AUTHENTICATOR, 8, 0) != m + n - 8) goto bad;
    MAC_OF(w.auth, 32, h, { w.last, w.last_n }, { m, n - 12 });
    if (!same(h, m + n - 8, 8)) goto bad;
    memcpy(w.last, m, n); w.last_n = n;
    o = msg;
    switch (*t) {
    case M2:
        o = head(o, M3); o = put(o, R_NONCE, w.n2, 16);
        for (int i = 0; i < 2; i++) { half(i, w.es[i], h); o = put(o, E_HASH1 + (u32)i, h, 32); }
        w.want = M4; break;
    case M4: case M6: {
        int i = *t == M6;
        if (!i) for (int j = 0; j < 2; j++) { if (!(a = get(m, n, R_HASH1 + (u32)j, 32, 0))) goto bad; memcpy(w.rh[j], a, 32); }
        if ((l = open_(m, n, b, sizeof b)) < 0 || !(a = get(b, (u32)l, R_SNONCE1 + (u32)i, 16, 0))) goto bad;
        half(i, a, h);
        if (!same(h, w.rh[i], 32)) { w.state = WPS_REFUSED; *op = OP_NACK; return refusal(msg, 18); }   /* it does not know our symbols */
        o = head(o, i ? M7 : M5); o = put(o, R_NONCE, w.n2, 16); o = sealed(o, E_SNONCE1 + (u32)i, w.es[i]);
        w.want = i ? M8 : M6; break; }
    case M8:
        l = open_(m, n, b, sizeof b);
        if (l < 0 || network(b, (u32)l)) { memset(b, 0, sizeof b); goto bad; }
        memset(b, 0, sizeof b);
        o = head(o, DONE); o = put(o, E_NONCE, w.n1, 16); o = put(o, R_NONCE, w.n2, 16);
        w.state = WPS_DONE; *op = OP_DONE;
        return (u32)(o - msg);
    }
    n = signed_(msg, o);
    memcpy(w.last, msg, n); w.last_n = n;
    return n;
bad:
    w.state = WPS_FAILED; w.why = 2; *op = OP_NACK;
    return refusal(msg, 0);
}

/* ---- the frames: Ethernet, 802.1X, EAP */
static u32 wrap(u8 *out, u8 kind, u32 n) {             /* n bytes at out + 18 */
    memcpy(out, w.bssid, 6); memcpy(out + 6, w.mac, 6);
    out[12] = 0x88; out[13] = 0x8e; out[14] = 1; out[15] = kind; out[16] = (u8)(n >> 8); out[17] = (u8)n;
    return 18 + n;
}
int wps_hello(u8 *out) { return (int)wrap(out, 1, 0); }
/* shortcut: a message cut in pieces is not put together, when a console is found to send M2 or M8 over ~1400 bytes */
int wps_frame(const u8 *in, u32 n, u8 *out) {
    static const char me[] = "WFA-SimpleConfig-Enrollee-1-0";
    static const u8 wsc[8] = { 254, 0, 0x37, 0x2a, 0, 0, 0, 1 };
    if (n < 22 || in[12] != 0x88 || in[13] != 0x8e || in[15] || !same(in + 6, w.bssid, 6)) return 0;
    const u8 *e = in + 18; u32 l = (u32)e[2] << 8 | e[3], k = 0; u8 *o = out + 18;
    if (l > n - 18 || l < 4) return 0;
    if (e[0] == 4 && w.state == WPS_GOING) { w.state = WPS_FAILED; w.why = 1; }   /* (it gave up; after "done" this is the normal end) */
    if (e[0] != 1 || l < 5) return 0;
    if (e[1] == w.sent_id) { memcpy(out, w.sent, w.sent_n); return (int)w.sent_n; }
    if (w.state != WPS_GOING) return 0;
    if (e[4] == 1) { o[4] = 1; memcpy(o + 5, me, sizeof me - 1); k = 1 + sizeof me - 1; }
    else if (l >= 14 && same(e + 4, wsc, 8)) {
        int op = OP_MSG; u32 skip = e[13] & 1 ? 2 : 0;
        if (l < 14 + skip) return 0;
        if (e[13] & 2) { w.state = WPS_FAILED; w.why = 3; return 0; }
        u8 *msg = o + 14;
        if (e[12] == OP_START && !w.last_n) { k = (u32)(m1(msg) - msg); memcpy(w.last, msg, k); w.last_n = k; w.want = M2; }
        else if (e[12] == OP_MSG || e[12] == OP_NACK) k = answer(e + 14 + skip, l - 14 - skip, msg, &op);
        if (!k) return 0;
        memcpy(o + 4, wsc, 8); o[12] = (u8)op; o[13] = 0; k += 10;
    } else { o[4] = 3; o[5] = 254; k = 2; }             /* (another method: ours is this one) */
    k += 4; o[0] = 2; o[1] = e[1]; o[2] = (u8)(k >> 8); o[3] = (u8)k;
    w.sent_n = wrap(out, 0, k); w.sent_id = e[1]; memcpy(w.sent, out, w.sent_n);
    return (int)w.sent_n;
}
void wps_begin(const u8 *mac, const u8 *bssid, const u8 *symbols, const u8 *rnd) {
    wps_end();
    memcpy(w.mac, mac, 6); memcpy(w.bssid, bssid, 6);
    for (int i = 0; i < 4; i++) { w.pin[i] = (u8)('0' + symbols[i]); w.pin[4 + i] = (u8)('5' + i); }
    /* each from all the randomness, its own way */
    u8 h[32], i = 0, *to[] = { w.x, w.n1, w.es[0], w.es[1], w.iv };
    for (; i < 5; i++) { MAC_OF(rnd, 80, h, { &i, 1 }); memcpy(to[i], h, i ? 16 : 32); }
    w.sent_id = -1;
}
int wps_state(wps_net_t *net) { if (net && w.state == WPS_DONE) *net = w.net; return w.state; }
int wps_step(int *why) {
    static const u8 number[] = { [M2] = 2, [M4] = 4, [M6] = 6, [M8] = 8 };
    *why = w.why; return number[w.want];
}
void wps_end(void) { memset(&w, 0, sizeof w); w.sent_id = -1; }
