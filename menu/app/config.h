#pragma once
/* The menu's saved settings. The Wi-Fi key is the derived WPA2 PMK, never the password. */
typedef struct {
    unsigned char light : 1, sound_off : 1, bright10 : 1, wifi_region : 2, pad_region : 3;   /* (one byte: the record's size is fixed, the loader checks it) */
    /* wifi_region: 0 automatic, 1 Europe (2.7.0's Europe bit), 2 United States */
    /* pad_region: the region the Wii U is told: 0 the GamePad's own, 1 Japan, 2 America, 3 Europe */
    unsigned char autoboot, wifi_saved, ssid_len;
    char ssid[33]; char country[3];
    unsigned char pmk[32];
    unsigned char secured, debug_off, share_off;      /* share_off: file sharing off */
    unsigned char brightness;                         /* bright10: the screen in tens of percent, 1..10; else an older menu's
                                                         level 1..5 (0: never set: the pad's own level) */
} config_t;
int config_load(config_t *c);        /* 1 = a valid record was found */
int config_save(const config_t *c);  /* 0 = written and verified */
void config_started(const config_t *c);  /* this start went well (for Autoboot: config.c) */
int config_next_stock(void);         /* Nintendo's firmware at the next start, Autoboot or not; until the menu runs again */
int config_erase(void);              /* both records gone: the next start has the defaults (0 = done) */
