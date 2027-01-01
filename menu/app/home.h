/* home: the apps as a row of cards, the selected one large above (the shape of the consoles' homebrew launchers).
   Plain LVGL, so it can be drawn on a computer too. */
#pragma once
#include "lvgl.h"
typedef struct { const char *name, *author, *version, *description; const void *icon; } home_item_t;
#define HOME_MAX 32
/* body: the whole area between the bars. open / focus: their user data is the item's index; open with -1: the App Store
   card, shown alone when there are no apps (empty: the line above it) */
void home_view(lv_obj_t *body, const home_item_t *items, int n, int sel, int light, const char *empty, lv_event_cb_t open, lv_event_cb_t focus);
/* the first screen after the GamePad starts: the Wii U, or the menu (wiiu's user data: menu_stream's "wiiu") */
void start_view(lv_obj_t *body, int light, lv_event_cb_t wiiu, lv_event_cb_t menu);
