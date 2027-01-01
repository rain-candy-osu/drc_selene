/* The input: the UIC's 128-byte report (buttons, sticks, touch, motion, battery flags), read every 4 ms by a task of
 * its own, as Nintendo's input task did; libwup reads input_report as it read Nintendo's copy (0x178D38). */
#include "os.h"

u8 input_report[128] __attribute__((aligned(4)));
volatile u32 input_seq;

/* The Power button (report byte 4, bit 1), held a second: the pad off, the screen first, as the stock firmware does. Only
   after it has been seen up: it may still be held from switching the pad on */
/* no good report for 0.1 s: let go of everything, or the last one's held button repeats for ever. The charging bit
   and the volume stay */
static void input_release(void) {
    input_report[2] = input_report[3] = input_report[80] = 0; input_report[4] &= 0x40;
    for (int i = 6; i < 14; i += 2) { input_report[i] = 0; input_report[i + 1] = 8; }   /* (sticks centred) */
    memset(input_report + 36, 0, 40);                     /* (no touch) */
    input_seq++;
}
/* the chip's reply, taken. Seen on a pad: valid replies that count up, but sticks, buttons, charging and sensors all
   zero (until its battery was out). Zero on a stick reads as pushed all the way, and no real stick is there on all four
   axes: everything is let go then */
static int input_take(void) {                            /* 1: nothing in it */
    memcpy(input_report, uic_report, 128); input_seq++;
    for (int i = 6; i < 14; i++) if (input_report[i]) return 0;
    input_release();
    return 1;
}
/* mode 11: the chip wants the pad off (Nintendo's firmware answers with 01 04 at once). Only with its readings blank
   for 0.5 s too, as a stuck pad had them: a pad that works is never turned off for it. after: blank replies in a row */
static int input_off_wanted(int after) {
    static const u8 ask = 0x05; u8 mode = 0;
    return after && !(after % 125) && !uic_cmd(&ask, 1, &mode, 1) && mode == 11;
}
static void input_task(void *unused) {
    (void)unused;
    int armed = 0, held = 0, bad = 0, blank = 0;
    for (;;) {
        if (uic_poll()) { if (bad < 25 && ++bad == 25) input_release(); }
        else {
            bad = 0;
            blank = input_take() ? blank + 1 : 0;
            if (input_off_wanted(blank)) power_off();
            audio_volume(input_report[14]);                  /* the volume slider, in every app, as the stock firmware
                                                               does (the codec is written only when it moves) */
            int down = (input_report[4] & 0x02) != 0;
            if (!down) { armed = 1; held = 0; }
            else if (armed && ++held == 250) power_off();     /* (held 1 s, as stock: measured in wup-emu, which
                                                                 ignores 0.9 s and turns off at 1 s, still held) */
        }
        uic_light_tick();
        sched_sleep(4);
    }
}
void input_start(void) {
    if (!uic_poll()) input_take();                        /* (the buttons held at power-on, at once) */
    task_start(input_task, NULL, NULL, 4096, 4, "input");
}
