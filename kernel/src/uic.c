/* The UIC: the Renesas microcontroller that owns the buttons, sticks, touch, sensors, battery and power, on the SPI
 * bus (spi.c; chip select 0xF00050FC). Commands (as LVC sends them): 0x07 input report (128 bytes), 0x0B UIC version
 * (4), 0x10 battery 0..6, 0x12 xx LCD power, 0x13 the SoC is up, 0x03 AH AL N read EEPROM, 0x01 xx restart in
 * mode xx (0x04: power off). */
#include "os.h"

#define UIC_CS 0xf00050fcu

u8 uic_report[128];

/* in LVC's steps (0x115f4): the command byte, 60 us (its timer 0: 30 ticks at 500 kHz, LVC 0x13754), the rest of the
   command, 60 us (spi_recv's flush), the reply. Sent in one burst, a command longer than a byte (03 AH AL N, an EEPROM
   read) lost its address on a pad, and every reply after it came out of step: no buttons, a wrong battery level
   (2026-11-30). One-byte commands (07 the input report, 10 the battery) were never affected */
int uic_cmd(const u8 *out, int nout, u8 *in, int nin) {
    spi_begin(UIC_CS);
    delay_us(60);                                         /* (the gap too when another task had the bus just before) */
    int err = nout > 0 ? spi_send(out, 1) : 0;
    if (!err && nout > 1) { delay_us(60); err = spi_send(out + 1, (u32)nout - 1); }
    if (!err && nin > 0) err = spi_recv(in, (u32)nin);
    spi_end(UIC_CS);
    delay_us(60);                                         /* (LVC: its timer again before the next command) */
    return err;
}

/* the input report: 128 bytes. On the pad (2026-11-19): byte 0 is constant (0x28), byte 1 counts, byte 127 is the
   complement of byte 0 (the check); sticks at 6..13 (12 bits, around 0x800), volume at 14, as the stock firmware reads them */
int uic_poll(void) {
    static const u8 c = 0x07;
    u8 r[128];
    if (uic_cmd(&c, 1, r, 128)) return -1;
    if ((u8)(r[0] ^ 0xff) != r[127]) return -2;          /* (the first reply after start-up is all zeros) */
    memcpy(uic_report, r, 128);
    return 0;
}

/* the HOME button's light: 08 LED LEVEL (LED 0 is HOME; 0..255), as the UART flasher sets it (wuptool's UIC_SetLED).
   It belongs to the UIC, which keeps it through power-off: so the kernel turns it off at start-up, when an app ends,
   and at power-off. Nintendo's firmware leaves it off unless it has something to tell */
void uic_home_led(int level) {
    u8 c[3] = { 0x08, 0x00, (u8)(level < 0 ? 0 : level > 255 ? 255 : level) };
    uic_cmd(c, 3, NULL, 0);
}

/* the power light's blue and red (LEDs 1 and 2: wuptool.py's list). The UIC doesn't light the blue by itself under this
   kernel, so the input task sends what is lit again every second. An "off" for one colour puts out the other one too
   (seen on a pad: a steady blue only flashed with "red off" sent after it), so the offs go first. The UIC keeps the
   light through power-off, as for the HOME light. The two never light at once (the last one sent wins), so for purple
   they swap, slowly: a command every 4 ms (a solid purple) is the suspect for a pad whose chip stopped giving
   readings until its battery was pulled (2027-01-01) */
static u8 power_light[2];                             /* blue, red */
static void light_send(int i) { u8 c[3] = { 0x08, (u8)(1 + i), power_light[i] }; uic_cmd(c, 3, NULL, 0); }
void uic_light_refresh(void) {
    for (int i = 0; i < 2; i++) if (power_light[i]) light_send(i);
}
void uic_power_light(int blue, int red) {
    power_light[0] = blue ? 255 : 0; power_light[1] = red ? 255 : 0;
    for (int i = 0; i < 2; i++) if (!power_light[i]) light_send(i);
    uic_light_refresh();
}
void uic_light_tick(void) {                            /* every 4 ms: input.c */
    static u32 t;
    t++;
    if (power_light[0] && power_light[1]) { if (!(t % 125)) light_send((int)(t / 125 & 1)); }   /* (every 0.5 s) */
    else if (!(t % 250)) uic_light_refresh();
}

/* LCD power: LVC sends 12 00 with the panel's "display off", 12 01 after its "display on" */
void uic_lcd_power(int on) {
    u8 c[2] = { 0x12, (u8)(on ? 1 : 0) };
    uic_cmd(c, 2, NULL, 0);
}
