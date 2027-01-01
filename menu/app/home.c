#include "home.h"
#include "wup_lvgl.h"                              /* (WUP_SYMBOL_GLOBE) */

#define PINK 0xe8538f
#define PINK_DARK 0x7a2a4e
#define CARD_W 132
#define CARD_H 136

static home_item_t list[HOME_MAX];                 /* (a copy: the panel is filled again as the selection moves) */
static int count;
static const char *empty_line;
static lv_obj_t *big, *name, *meta, *desc;

static lv_obj_t *box(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static void picture(lv_obj_t *parent, const void *icon, const char *symbol, int scale) {
    lv_obj_t *o;
    if (icon) {
        o = lv_image_create(parent); lv_image_set_src(o, icon);
        lv_image_set_scale(o, (uint32_t)(256 * scale));
        lv_obj_set_size(o, 64 * scale, 64 * scale); lv_image_set_inner_align(o, LV_IMAGE_ALIGN_CENTER);
    } else {
        o = lv_label_create(parent); lv_label_set_text(o, symbol);
        lv_obj_set_style_text_font(o, &inter_32, 0); lv_obj_set_style_text_opa(o, LV_OPA_60, 0);
    }
    lv_obj_center(o);
}
static void line(lv_obj_t *l, const char *text) {   /* (an empty line takes no room) */
    lv_label_set_text(l, text);
    if (text[0]) lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
}
/* (the panel is deleted before the cards: a card focused while the screen goes must not fill it) */
static void on_gone(lv_event_t *e) { if (lv_event_get_target_obj(e) == big) big = NULL; }
static void fill(int i) {
    if (!big) return;
    lv_obj_clean(big);
    if (!count) {
        picture(big, NULL, LV_SYMBOL_PLUS, 2);
        line(name, empty_line); line(meta, ""); line(desc, "Press + for the App Store.");
        return;
    }
    const home_item_t *a = &list[i];
    char m[96];
    lv_snprintf(m, sizeof m, "%s%s%s%s", a->author[0] ? "Author: " : "", a->author,
                a->version[0] ? (a->author[0] ? "\nVersion: " : "Version: ") : "", a->version);
    picture(big, a->icon, LV_SYMBOL_FILE, 2);
    line(name, a->name); line(meta, m); line(desc, a->description);
}
static void on_key(lv_event_t *e) {                 /* (up and down move by themselves: left and right here) */
    uint32_t k = lv_event_get_key(e);
    if (k == LV_KEY_RIGHT) lv_group_focus_next(lv_group_get_default());
    else if (k == LV_KEY_LEFT) lv_group_focus_prev(lv_group_get_default());
}
static void on_card(lv_event_t *e) { fill((int)(intptr_t)lv_event_get_user_data(e)); }

static void look(lv_obj_t *c, int light) {          /* a card's colours, and how it shows that it is selected */
    lv_obj_set_style_radius(c, 10, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(light ? 0xffffff : 0x25272b), 0); lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(c, lv_color_hex(light ? 0x202124 : 0xf2f2f2), 0);
    static const lv_style_selector_t on[] = { LV_STATE_FOCUSED, LV_STATE_FOCUS_KEY };
    for (int k = 0; k < 2; k++) {
        lv_obj_set_style_outline_width(c, 5, on[k]); lv_obj_set_style_outline_color(c, lv_color_hex(0x35d0e0), on[k]);
        lv_obj_set_style_outline_opa(c, LV_OPA_COVER, on[k]); lv_obj_set_style_translate_y(c, -6, on[k]);
    }
    lv_obj_set_style_opa(c, LV_OPA_70, LV_STATE_PRESSED);
}
static void card(lv_obj_t *strip, int i, const char *text, const void *icon, const char *symbol, int light,
                 lv_event_cb_t open, lv_event_cb_t focus) {
    lv_obj_t *c = lv_button_create(strip);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, CARD_W, CARD_H); look(c, light);
    lv_obj_t *slot = box(c); lv_obj_set_size(slot, 80, 80); lv_obj_align(slot, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_remove_flag(slot, LV_OBJ_FLAG_CLICKABLE);
    picture(slot, icon, symbol, 1);
    lv_obj_t *t = lv_label_create(c);
    lv_label_set_text(t, text); lv_obj_set_style_text_font(t, &inter_16, 0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT); lv_obj_set_size(t, CARD_W - 16, 20);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0); lv_obj_align(t, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_add_event_cb(c, open, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(c, on_key, LV_EVENT_KEY, NULL);
    if (i >= 0) {
        lv_obj_add_event_cb(c, on_card, LV_EVENT_FOCUSED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(c, focus, LV_EVENT_FOCUSED, (void *)(intptr_t)i);
    }
    lv_group_add_obj(lv_group_get_default(), c);
}

void home_view(lv_obj_t *body, const home_item_t *items, int n, int sel, int light, const char *empty, lv_event_cb_t open, lv_event_cb_t focus) {
    count = n < HOME_MAX ? n : HOME_MAX;
    for (int i = 0; i < count; i++) list[i] = items[i];
    empty_line = empty;
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, 0, 0); lv_obj_set_style_pad_row(body, 0, 0);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *top = box(body);
    lv_obj_set_width(top, LV_PCT(100)); lv_obj_set_flex_grow(top, 1);
    lv_obj_set_style_pad_hor(top, 56, 0); lv_obj_set_style_pad_column(top, 36, 0);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW); lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    big = box(top); lv_obj_add_event_cb(big, on_gone, LV_EVENT_DELETE, NULL); lv_obj_set_size(big, 144, 144); lv_obj_set_style_radius(big, 16, 0);
    lv_obj_set_style_bg_color(big, lv_color_hex(0x808080), 0); lv_obj_set_style_bg_opa(big, LV_OPA_10, 0);
    lv_obj_t *text = box(top); lv_obj_set_height(text, LV_SIZE_CONTENT); lv_obj_set_flex_grow(text, 1);
    lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(text, 8, 0);
    name = lv_label_create(text); lv_obj_set_width(name, LV_PCT(100)); lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(name, &inter_32, 0); lv_obj_set_height(name, 40);
    meta = lv_label_create(text); lv_obj_set_style_text_font(meta, &inter_16, 0); lv_obj_set_style_text_opa(meta, LV_OPA_60, 0);
    desc = lv_label_create(text); lv_obj_set_width(desc, LV_PCT(100)); lv_label_set_long_mode(desc, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(desc, &inter_16, 0);

    lv_obj_t *wave = box(body); lv_obj_set_size(wave, LV_PCT(100), 6);
    lv_obj_set_style_bg_color(wave, lv_color_hex(0x35d0e0), 0); lv_obj_set_style_bg_opa(wave, LV_OPA_COVER, 0);
    lv_obj_t *strip = box(body); lv_obj_set_size(strip, LV_PCT(100), 180);
    lv_obj_set_style_bg_color(strip, lv_color_hex(light ? PINK : PINK_DARK), 0); lv_obj_set_style_bg_opa(strip, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(strip, 32, 0); lv_obj_set_style_pad_column(strip, 16, 0);
    lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW); lv_obj_set_flex_align(strip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(strip, LV_OBJ_FLAG_SCROLLABLE); lv_obj_set_scroll_dir(strip, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(strip, LV_SCROLLBAR_MODE_OFF);
    for (int i = 0; i < count; i++) card(strip, i, list[i].name, list[i].icon, LV_SYMBOL_FILE, light, open, focus);
    if (!count) card(strip, -1, "App Store", NULL, LV_SYMBOL_PLUS, light, open, focus);
    fill(sel >= 0 && sel < count ? sel : 0);
    lv_obj_update_layout(body);
}

void start_view(lv_obj_t *body, int light, lv_event_cb_t wiiu, lv_event_cb_t menu) {
    static const struct { const char *symbol, *name, *about; } it[2] = {
        { WUP_SYMBOL_GLOBE, "Connect to Wii U", "Use this as your Wii U's GamePad" }, { LV_SYMBOL_HOME, "Homebrew Menu", "Apps, App Store and settings" } };
    lv_obj_set_style_pad_all(body, 0, 0); lv_obj_set_style_pad_column(body, 32, 0);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(body, lv_color_hex(light ? PINK : PINK_DARK), 0); lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW); lv_obj_set_flex_align(body, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *c = lv_button_create(body);
        lv_obj_remove_style_all(c); lv_obj_set_size(c, 340, 230); look(c, light);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN); lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(c, 14, 0);
        lv_obj_t *t = lv_label_create(c); lv_label_set_text(t, it[i].symbol); lv_obj_set_style_text_font(t, &inter_32, 0); lv_obj_set_style_text_color(t, lv_color_hex(PINK), 0);
        t = lv_label_create(c); lv_label_set_text(t, it[i].name); lv_obj_set_style_text_font(t, &inter_32, 0);
        t = lv_label_create(c); lv_label_set_text(t, it[i].about); lv_obj_set_style_text_font(t, &inter_16, 0); lv_obj_set_style_text_opa(t, LV_OPA_60, 0);
        lv_obj_add_event_cb(c, i ? menu : wiiu, LV_EVENT_CLICKED, "wiiu");
        lv_obj_add_event_cb(c, on_key, LV_EVENT_KEY, NULL);
        lv_group_add_obj(lv_group_get_default(), c);
    }
    lv_obj_update_layout(body);
}
