/* Pairing with a Wii U: Wi-Fi Protected Setup with a PIN, the GamePad's side (wps.c). No radio and no clock in here. */
#pragma once
#include <stdint.h>
#define WPS_FRAME 1600                                  /* the longest frame */
typedef struct { uint8_t ssid[32], key[64]; uint32_t ssid_len, key_len; } wps_net_t;
enum { WPS_REFUSED = -2, WPS_FAILED = -1, WPS_GOING = 0, WPS_DONE = 1 };   /* (refused: the symbols were wrong) */
/* symbols: four of 0..3; rnd: 80 random bytes */
void wps_begin(const uint8_t *mac, const uint8_t *bssid, const uint8_t *symbols, const uint8_t *rnd);
int wps_hello(uint8_t *out);                            /* the frame that starts it -> its length */
int wps_frame(const uint8_t *in, uint32_t n, uint8_t *out);   /* a frame from the console -> the answer's length, or 0 */
int wps_state(wps_net_t *net);                          /* WPS_DONE: the network in *net */
/* for the screen when it fails: -> the message awaited (2, 4, 6, 8; 0: none of ours sent yet); *why: 0 still waiting,
 * 1 the console ended it, 2 its message didn't check out, 3 it came in pieces */
int wps_step(int *why);
void wps_end(void);                                     /* everything secret wiped */
