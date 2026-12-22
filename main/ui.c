// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"
#include "lvgl.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

// The SDK's Outfit title face covers Latin-1. The simulator links the same face.
LV_FONT_DECLARE(kui_font_title)
LV_FONT_DECLARE(kui_font_name)

#define INK 0x101419
#define PANEL 0x242b32
#define WHITE 0xf7f7f2
#define MUTED 0xadb9c2
#define AMBER 0xffc653
#define ERROR 0xff9078
#define FONT(size) (&lv_font_montserrat_##size)

enum Page { PAIRING, CONTROL, PROBLEM, OVERVIEW, SCENE_LIST, SCENE_DETAIL, SETTINGS, PALETTE, WELCOME, CONFIRM_FORGET };
enum Tap { TAB = 10, SEARCH = 20, GO, SYNC, CANCEL, SHOW_LIST, OPTIONS, SHOW_COLOR, SHOW_SCENES, PIN, ASK_FORGET, REMOVE,
           SHOW_WHITE, STILL, SAVE_SPEED, RESET_SPEED, ROW = 40, WHITE_PRESET = 50 };
enum { ROWS = 4, SCENE_ROWS = 3, FAVS = KIND_COUNT };
static const char *const titles[] = {"Zones", "Rooms", "Lights", "Favs"};
static const char *const messages[] = {
    [NOT_FOUND]="No Bridge found. Check that both devices are on the same network.", [OFFLINE]="Join Wi-Fi in KodeOS first",
    [UNREACHABLE]="Check the Bridge, Wi-Fi and the Dot's clock.",
    [INVALID]="Unexpected Bridge response", [PRESS_LINK]="Press the Bridge button first",
    [UNAUTHORIZED]="Access revoked. Pair again.", [REJECTED]="Bridge declined the request",
    [EMPTY]="No controllable lights found", [NO_MEMORY]="Response too large",
    [STORAGE]="Could not save settings", [CLOCK_UNSET]="Set the time in KodeOS first",
    [FAVORITES_FULL]="Remove a favourite first (32 maximum)"
};
static struct {
    enum Page page, previous;
    Catalog catalog, scenes;
    int filter, scene, temperature, speed;
    bool scene_changed;
    bool white_mode;
    Tone wheel;
    int index;
    char ids[MAX_BRIDGES][17];
    int count, choice;
    bool busy, dirty, paired;
    Job job;
    Result error;
    lv_obj_t *number;
    int pending;
    uint32_t last_step;
} ui;

static Target *current(void) { return &ui.catalog.items[ui.index]; }

static void start(Job job)
{
    ui.job = job;
    ui.busy = ui.dirty = true;
    ui.error = OK;
    ui.pending = 0;
    submit(job);
}

static bool matches(int i, int filter)
{
    const Target *t = &ui.catalog.items[i];
    return filter == FAVS ? t->favorite : (int)t->kind == filter;
}

static int nth(int filter, int n)
{
    for (int i = 0; i < ui.catalog.count; ++i)
        if (matches(i, filter) && n-- == 0) return i;
    return -1;
}

static int position(int end)
{
    int n = 0;
    for (int i = 0; i < end; ++i) n += matches(i, ui.filter);
    return n;
}

static int total(void) { return position(ui.catalog.count); }

static void select_tab(int filter)
{
    int first = nth(filter, 0);
    if (first < 0) return;
    bool changed = filter != ui.filter;
    if (changed) ui.index = first;
    ui.filter = filter;
    ui.page = total() > 1 ? OVERVIEW : CONTROL;
    if (changed) start((Job){.action=REFRESH});
    ui.dirty = true;
}

static void navigate(int direction)
{
    int n = total();
    ui.index = nth(ui.filter, (position(ui.index) + direction + n) % n);
    ui.dirty = true;
}

static void show_level(int value)
{
    if (ui.number) lv_label_set_text_fmt(ui.number, "%d%%", value);
}

static void send_scene(SceneCommand command)
{
    start((Job){.action=RECALL,.target=ui.scenes.items[ui.scene],.command=command,.speed=ui.speed});
}

static void scene_input(int tap)
{
    const SceneInfo *info = &ui.scenes.items[ui.scene].scene;
    if (tap == BACK || tap == CANCEL) ui.page = SCENE_LIST;
    else if (tap == RESET_SPEED) ui.speed = info->speed;
    else if (tap == STILL) send_scene(SCENE_STATIC);
    else if (tap == POWER && ui.speed != info->speed) send_scene(SCENE_SPEED);
    else if (tap == GO || tap == POWER)
        send_scene(info->playing ? SCENE_STATIC : SCENE_PLAY);
    else if (ui.speed >= 0) {
        if (tap == SAVE_SPEED && ui.speed != info->speed) send_scene(SCENE_SPEED);
        else if (tap == PREV || tap == DARKER) ui.speed = ui.speed >= 5 ? ui.speed-5 : 0;
        else if (tap == NEXT || tap == BRIGHTER) ui.speed = ui.speed <= 95 ? ui.speed+5 : 100;
    }
    ui.dirty = true;
}

static void browse(int tap)
{
    bool scenes = ui.page == SCENE_LIST;
    int count = scenes ? ui.scenes.count : total();
    if (!count) return;
    int pos = scenes ? ui.scene : position(ui.index);
    int rows = scenes ? SCENE_ROWS : ROWS;
    int base = pos / rows * rows;
    if (tap == PREV || tap == NEXT) {
        int pages = (count + rows - 1) / rows;
        pos = ((pos / rows + (tap == NEXT ? 1 : -1) + pages) % pages) * rows;
    } else if (tap == BRIGHTER || tap == DARKER) {
        pos = (pos + count + (tap == DARKER ? 1 : -1)) % count;
    } else if (tap == POWER || (tap >= ROW && tap < ROW + 2 * ROWS)) {
        if (tap != POWER) pos = base + (tap - ROW) % ROWS;
        if (pos >= count) return;
        if (scenes) {
            ui.scene = pos;
            const SceneInfo *info = &ui.scenes.items[pos].scene;
            ui.speed = info->speed;
            if (!info->dynamic) send_scene(SCENE_RECALL);
            else if (tap >= ROW + ROWS) send_scene(info->playing ? SCENE_STATIC : SCENE_PLAY);
            else ui.page = SCENE_DETAIL;
            return;
        }
        ui.index = nth(ui.filter, pos);
        if (tap >= ROW + ROWS)
            start((Job){.action=WRITE, .target=*current(), .brightness=-1});
        else ui.page = CONTROL;
    } else return;
    if (scenes) ui.scene = pos;
    else ui.index = nth(ui.filter, pos);
    ui.dirty = true;
}

static int white_limit(int m)
{
    return clamp_white(m,current()->coolest,current()->warmest);
}

static void open_picker(void)
{
    const Target *t = current();
    ui.page = PALETTE;
    ui.white_mode = t->white && (!t->color || t->tone.mirek > 0);
    ui.wheel = t->tone.hue >= 0 ? t->tone : (Tone){.hue=30,.saturation=85};
    ui.wheel.mirek = 0;
    ui.temperature = white_limit(t->tone.mirek ? t->tone.mirek : 370);
}

static Tone selection(void)
{
    return ui.white_mode ? (Tone){.mirek=ui.temperature} : ui.wheel;
}

static void choose(int tap)
{
    if (tap == POWER || tap == GO) {
        start((Job){.action=COLOR,.target=*current(),.tone=selection()});
    } else if (tap == SHOW_WHITE || tap == SHOW_COLOR) {
        ui.white_mode = tap == SHOW_WHITE;
    } else if (ui.white_mode) {
        static const int whites[] = {370,250,154};
        if (tap >= WHITE_PRESET && tap < WHITE_PRESET+3)
            ui.temperature = white_limit(whites[tap-WHITE_PRESET]);
        else if (tap == PREV || tap == NEXT || tap == BRIGHTER || tap == DARKER)
            ui.temperature = white_limit(ui.temperature + (tap == PREV || tap == DARKER ? 10 : -10));
    } else if (tap == PREV || tap == NEXT) {
        ui.wheel.hue = (ui.wheel.hue + (tap == NEXT ? 10 : 350)) % 360;
    } else if (tap == BRIGHTER || tap == DARKER) {
        int value = ui.wheel.saturation + (tap == BRIGHTER ? 5 : -5);
        ui.wheel.saturation = value < 0 ? 0 : value > 100 ? 100 : value;
    }
}

static void interact(int tap)
{
    if (ui.busy || ui.pending) return;
    if (ui.page == WELCOME) {
        if (tap == GO || tap == POWER) start((Job){.action=ACKNOWLEDGE});
    } else if (ui.page == CONFIRM_FORGET) {
        if (tap == REMOVE) start((Job){.action=FORGET});
        if (tap == CANCEL || tap == BACK) {
            ui.page = ui.previous;
            ui.dirty = true;
        }
    } else if (tap == ASK_FORGET) {
        ui.previous = ui.page;
        ui.page = CONFIRM_FORGET;
        ui.dirty = true;
    } else if (tap == SEARCH) {
        start((Job){.action=SCAN});
    } else if (tap == SYNC) {
        start((Job){.action=REFRESH});
    } else if (ui.page == SCENE_DETAIL) {
        scene_input(tap);
    } else if (ui.page == PALETTE || ui.page == SCENE_LIST || ui.page == SETTINGS) {
        if (tap == BACK || tap == CANCEL) {
            if (ui.page == SCENE_LIST && ui.scene_changed) start((Job){.action=REFRESH});
            ui.page = CONTROL;
        } else if (ui.page == SETTINGS) {
            if (tap == PIN || tap == POWER) start((Job){.action=FAVORITE, .target=*current()});
        } else if (ui.page == SCENE_LIST) {
            browse(tap);
        } else choose(tap);
        ui.dirty = true;
    } else if (ui.page == CONTROL || ui.page == OVERVIEW) {
        if (tap >= TAB && tap <= TAB + FAVS) {
            select_tab(tap - TAB);
        } else if (tap == BACK) {
            if (ui.page == CONTROL) ui.page = OVERVIEW;
            else for (int i = 1; i <= FAVS + 1; ++i) {
                int next = (ui.filter + i) % (FAVS + 1);
                if (nth(next, 0) >= 0) { select_tab(next); break; }
            }
        } else if (ui.page == OVERVIEW) {
            browse(tap);
        } else if (tap == PREV || tap == NEXT) navigate(tap == NEXT ? 1 : -1);
        else if (tap == POWER) start((Job){.action=WRITE, .target=*current(), .brightness=-1});
        else if (tap == SHOW_LIST) ui.page = OVERVIEW;
        else if (tap == OPTIONS) ui.page = SETTINGS;
        else if (tap == SHOW_COLOR) open_picker();
        else if (tap == SHOW_SCENES) start((Job){.action=SCENES, .target=*current()});
        ui.dirty = true;
    } else if ((tap == CANCEL || tap == BACK) && ui.paired && ui.catalog.count) {
        start((Job){.action=REFRESH});
    } else if (ui.page == PAIRING) {
        if (tap == GO || tap == POWER) start((Job){.action=LINK, .choice=ui.choice});
        else if (tap == PREV || tap == NEXT) {
            ui.choice = (ui.choice + (tap == NEXT ? 1 : -1) + ui.count) % ui.count;
            ui.error = OK;
            ui.dirty = true;
        } else if (tap == BACK) start((Job){.action=SCAN});
    } else if (tap == GO || tap == POWER) {
        if (ui.paired && ui.error != UNAUTHORIZED) start((Job){.action=REFRESH});
        else start((Job){.action=SCAN});
    }
}

void ui_key(Key key)
{
    if (ui.busy) return;
    if (ui.page == CONTROL && (key == BRIGHTER || key == DARKER)) {
        if (current()->brightness < 0) return;
        int value = (ui.pending ? ui.pending : current()->brightness) + (key == BRIGHTER ? 5 : -5);
        ui.pending = value < 1 ? 1 : value > 100 ? 100 : value;
        ui.last_step = lv_tick_get();
        ui.dirty = true;
    } else interact(key);
}

void ui_answer(Answer a)
{
    ui.busy = false;
    ui.dirty = true;
    ui.error = a.result;
    ui.paired = a.paired;
    if (ui.job.action == ACKNOWLEDGE) {
        if (a.result == OK) start((Job){.action=LOAD});
        else ui.page = WELCOME;
    } else if (a.notice || (ui.job.action == FORGET && a.result == OK)) {
        free(ui.catalog.items);
        free(ui.scenes.items);
        memset(&ui,0,sizeof ui);
        ui.page = WELCOME;
        ui.dirty = true;
    } else if (a.result != OK) {
        ui.page = a.result == PRESS_LINK ? PAIRING : PROBLEM;
    } else if (a.count > 0) {
        ui.count = a.count;
        ui.choice = 0;
        memcpy(ui.ids, a.ids, sizeof ui.ids);
        ui.page = PAIRING;
    } else if (ui.job.action == WRITE) {
        Target *t = current();
        t->on = ui.job.brightness > 0 || !t->on;
        if (ui.job.brightness > 0) t->brightness = ui.job.brightness;
    } else if (ui.job.action == SCENES) {
        free(ui.scenes.items);
        ui.scenes = a.catalog;
        ui.scene = 0;
        ui.scene_changed = false;
        ui.page = SCENE_LIST;
    } else if (ui.job.action == RECALL && ui.job.command != SCENE_RECALL) {
        SceneInfo *info = &ui.scenes.items[ui.scene].scene;
        if (ui.job.command == SCENE_SPEED) info->speed = ui.job.speed;
        else {
            for (int i=0; i<ui.scenes.count; ++i) {
                SceneInfo *other = &ui.scenes.items[i].scene;
                other->active = i == ui.scene;
                other->playing = other->active && ui.job.command == SCENE_PLAY;
            }
            ui.scene_changed = true;
        }
    } else if (ui.job.action == FAVORITE) {
        current()->favorite = !current()->favorite;
        if (!matches(ui.index, ui.filter)) ui.filter = current()->kind;
        ui.page = CONTROL;
    } else if (ui.job.action == COLOR || ui.job.action == RECALL) {
        ui.page = CONTROL;
        start((Job){.action=REFRESH});
    } else if (a.catalog.count) {
        bool initial = !ui.catalog.count || ui.job.action == LINK;
        int idx = -1;
        if (!initial)
            for (int i = 0; i < a.catalog.count; ++i)
                if (!strcmp(current()->rid, a.catalog.items[i].rid)) idx = i;
        free(ui.catalog.items);
        ui.catalog = a.catalog;
        int favorite = nth(FAVS, 0);
        ui.index = idx >= 0 ? idx : initial && favorite >= 0 ? favorite : 0;
        if (initial && favorite >= 0) ui.filter = FAVS;
        else if (initial || !matches(ui.index, ui.filter)) ui.filter = current()->kind;
        if (initial || ui.page == OVERVIEW)
            ui.page = total() > 1 ? OVERVIEW : CONTROL;
        else ui.page = CONTROL;
    } else { ui.page = PROBLEM; ui.error = NOT_FOUND; }
}

static void clicked(lv_event_t *e)
{
    interact((int)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *label(lv_obj_t *parent, const char *s, int x, int y, int width,
                       const lv_font_t *font, unsigned color)
{
    lv_obj_t *o = lv_label_create(parent);
    lv_obj_set_style_text_font(o, font, 0);
    lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(o, width);
    lv_label_set_text(o, s);
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    return o;
}

// Screen coordinates are relative to the centre, clear of the 114 px corner radii.
static lv_obj_t *button(const char *s, int tap, int x, int y, int w, int h,
                        const lv_font_t *font, unsigned bg, unsigned fg)
{
    lv_obj_t *o = lv_button_create(lv_screen_active());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    // Keep dark glyphs readable on bright power buttons during a press.
    unsigned pressed = fg == INK || (tap == POWER && bg != PANEL) ? WHITE : 0x313c47;
    lv_obj_set_style_bg_color(o, lv_color_hex(pressed), LV_STATE_PRESSED);
    lv_obj_set_style_radius(o, 12, 0);
    lv_obj_add_event_cb(o, clicked, LV_EVENT_CLICKED, (void *)(intptr_t)tap);
    if (*s) label(o, s, 0, 0, w, font, fg);
    return o;
}

// Lower actions have a visible surface and a little extra tolerance at the
// edges. Keep at least 8 px between surfaces so neighbouring targets never overlap.
static void bottom(const char *text, int tap, int x, int y, int width, int height,
                   const lv_font_t *font, unsigned bg, unsigned fg)
{
    lv_obj_t *o = button(text,tap,x,y,width,height,font,bg,fg);
    lv_obj_set_style_radius(o,22,0);
    lv_obj_set_ext_click_area(o,4);
}

static void arc_move(lv_event_t *e)
{
    if (ui.busy || ui.pending) return;
    int v = lv_arc_get_value(lv_event_get_target(e));
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) show_level(v);
    else if (v != current()->brightness || !current()->on)
        start((Job){.action=WRITE, .target=*current(), .brightness=v});
}

static void tabs(void)
{
    int count = 0, pos = 0;
    for (int k = 0; k <= FAVS; ++k) count += nth(k,0) >= 0;
    int w = count == 4 ? 88 : 110;
    for (int k = 0; k <= FAVS; ++k) {
        if (nth(k,0) < 0) continue;
        bool active = k == ui.filter;
        button(titles[k], TAB+k, (2*pos++ - count + 1)*w/2,-195,w-4,62,count == 4 ? FONT(18) : FONT(24),
               active ? PANEL : INK, active ? AMBER : MUTED);
    }
}

static void heading(const char *title)
{
    button(LV_SYMBOL_LEFT,CANCEL,-133,-178,76,76,FONT(32),PANEL,WHITE);
    label(lv_screen_active(),title,0,-181,186,FONT(24),AMBER);
    lv_obj_t *name = label(lv_screen_active(),current()->name,0,-124,342,&kui_font_name,WHITE);
    lv_label_set_long_mode(name, LV_LABEL_LONG_SCROLL_CIRCULAR);
}

// Display colours are approximate. White mode always sends a temperature,
// independently of the RGB preview used for the screen.
static lv_color_t white_preview(int mirek)
{
    int m = clamp_white(mirek,153,500);
    if (m >= 250) return lv_color_make(255,244-(m-250)*92/250,216-(m-250)*161/250);
    return lv_color_make(255-(250-m)*82/97,244-(250-m)*26/97,216+(250-m)*39/97);
}

static unsigned accent_for(Tone tone)
{
    if (tone.mirek) return lv_color_to_u32(white_preview(tone.mirek)) & 0xffffff;
    if (tone.hue < 0) return AMBER;
    // Leave enough light behind the black power icon and readout.
    return lv_color_to_u32(lv_color_hsv_to_rgb(tone.hue,tone.saturation*55/100,100)) & 0xffffff;
}

static const char *colour_name(Tone tone)
{
    static const char *const names[] = {"red","orange","yellow","lime","green","mint",
                                       "cyan","sky blue","blue","violet","magenta","pink"};
    return tone.saturation < 6 ? "white" : names[((tone.hue+15)/30)%12];
}

// End stops leave room for the entire marker, even at full saturation.
enum { WHEEL = 224, RADIUS = WHEEL/2, BAR = 328, BAR_HEIGHT = 88,
       INSET = 19, REACH = RADIUS-INSET, TRACK = BAR-1-2*INSET };
static uint16_t *surface;
static lv_obj_t *cursor, *apply_button, *apply_text, *kelvin;

static Tone wheel_at(int dx, int dy)
{
    int sat = (int)(sqrtf(dx*dx+dy*dy)*100/REACH + .5f);
    return (Tone){.hue = dx || dy ? lv_atan2(dx,-dy)%360 : 0,
                  .saturation = sat > 100 ? 100 : sat};
}

static int temperature_at(int x)
{
    int span = current()->warmest-current()->coolest;
    return white_limit(current()->warmest - (span*(x-INSET) + TRACK/2)/TRACK);
}

static void update_preview(void)
{
    Tone tone = selection();
    int x,y;
    if (ui.white_mode) {
        int span = current()->warmest-current()->coolest;
        x = span ? INSET + TRACK*(current()->warmest-ui.temperature)/span - BAR/2 : 0;
        y = -7;
        int k = (1000000+ui.temperature/2)/ui.temperature;
        lv_label_set_text_fmt(kelvin,"%d K",k);
        lv_label_set_text(apply_text,ui.busy ? "Applying..." : "Apply white");
    } else {
        float a = tone.hue * .01745329252f;
        float radius = REACH * tone.saturation / 100.f;
        x = (int)lroundf(sinf(a)*radius);
        y = 6 - (int)lroundf(cosf(a)*radius);
        if (ui.busy) lv_label_set_text(apply_text,"Applying...");
        else lv_label_set_text_fmt(apply_text,"Apply %s",colour_name(tone));
    }
    lv_obj_align(cursor,LV_ALIGN_CENTER,x,y);
    lv_obj_set_style_bg_color(apply_button,lv_color_hex(accent_for(tone)),0);
}

static void drag_colour(lv_event_t *e)
{
    if (ui.busy) return;
    lv_indev_t *input = lv_indev_active();
    if (!input) return;
    lv_point_t p;
    lv_indev_get_point(input,&p);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(e),&bounds);
    if (ui.white_mode) ui.temperature = temperature_at(p.x-bounds.x1);
    else ui.wheel = wheel_at(p.x-bounds.x1-RADIUS,p.y-bounds.y1-RADIUS);
    update_preview();
}

static bool draw_picker(lv_obj_t *scr)
{
    // One shared RGB565 canvas. Only the marker moves during a drag.
    static bool cached_wheel;
    if (!surface) surface = malloc(WHEEL*WHEEL*sizeof *surface);
    if (!surface) return false;
    int width = ui.white_mode ? BAR : WHEEL;
    int height = ui.white_mode ? BAR_HEIGHT : WHEEL;
    if (ui.white_mode) {
        for (int x=0; x<BAR; ++x)
            surface[x] = lv_color_to_u16(white_preview(temperature_at(x)));
        for (int y=1; y<BAR_HEIGHT; ++y)
            memcpy(surface+y*BAR,surface,BAR*sizeof *surface);
        // Match the rounded corners of the presets below the slider.
        for (int y=0; y<22; ++y) {
            for (int x=0; x<22; ++x) {
                if ((22-x)*(22-x)+(22-y)*(22-y) <= 22*22) continue;
                int top=y*BAR, bottom=(BAR_HEIGHT-1-y)*BAR;
                surface[top+x] = surface[top+BAR-1-x] =
                    surface[bottom+x] = surface[bottom+BAR-1-x] = lv_color_to_u16(lv_color_hex(INK));
            }
        }
        cached_wheel = false;
    } else if (!cached_wheel) {
        for (int y=0; y<WHEEL; ++y) {
            for (int x=0; x<WHEEL; ++x) {
                int dx=x-RADIUS, dy=y-RADIUS;
                lv_color_t color = lv_color_hex(INK);
                if (dx*dx+dy*dy <= RADIUS*RADIUS) {
                    Tone t=wheel_at(dx,dy);
                    color=lv_color_hsv_to_rgb(t.hue,t.saturation,100);
                }
                surface[y*WHEEL+x] = lv_color_to_u16(color);
            }
        }
        cached_wheel = true;
    }
    lv_obj_t *canvas = lv_canvas_create(scr);
    lv_canvas_set_buffer(canvas,surface,width,height,LV_COLOR_FORMAT_RGB565);
    lv_obj_align(canvas,LV_ALIGN_CENTER,0,ui.white_mode ? -7 : 6);
    lv_obj_set_clickable(canvas,true);
    lv_obj_set_scrollable(canvas,false);
    lv_obj_add_event_cb(canvas,drag_colour,LV_EVENT_PRESSING,NULL);
    cursor = lv_obj_create(scr);
    lv_obj_remove_style_all(cursor);
    lv_obj_set_clickable(cursor,false);
    lv_obj_set_scrollable(cursor,false);
    lv_obj_set_size(cursor,30,30);
    lv_obj_set_style_radius(cursor,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_border_width(cursor,4,0);
    lv_obj_set_style_border_color(cursor,lv_color_hex(INK),0);
    lv_obj_set_style_outline_width(cursor,3,0);
    lv_obj_set_style_outline_color(cursor,lv_color_hex(WHITE),0);
    return true;
}

static void palette(lv_obj_t *scr)
{
    const Target *t = current();
    button(LV_SYMBOL_LEFT,CANCEL,-132,-187,76,76,FONT(32),PANEL,WHITE);
    if (t->color && t->white) {
        button("Colour",SHOW_COLOR,-23,-187,126,76,FONT(24),
               ui.white_mode ? INK : PANEL,ui.white_mode ? WHITE : AMBER);
        button("White",SHOW_WHITE,111,-187,126,76,FONT(24),
               ui.white_mode ? PANEL : INK,ui.white_mode ? AMBER : WHITE);
    } else label(scr,t->white ? "White" : "Colour",0,-187,180,FONT(24),AMBER);
    lv_obj_t *name=label(scr,t->name,0,-130,342,&kui_font_name,WHITE);
    lv_label_set_long_mode(name,LV_LABEL_LONG_SCROLL_CIRCULAR);
    if (!draw_picker(scr)) {
        label(scr,"Not enough memory",0,0,340,FONT(24),ERROR);
        return;
    }
    if (ui.white_mode) {
        kelvin=label(scr,"",0,-83,320,&kui_font_title,WHITE);
        static const char *const names[]={"Warm","Neutral","Cool"};
        for (int i=0;i<3;++i)
            bottom(names[i],WHITE_PRESET+i,(i-1)*114,85,106,80,FONT(24),PANEL,WHITE);
    }
    apply_button = button("",GO,0,178,288,86,FONT(24),AMBER,INK);
    lv_obj_set_style_radius(apply_button,22,0);
    lv_obj_set_ext_click_area(apply_button,4);
    apply_text = label(apply_button,"",0,0,284,FONT(24),INK);
    update_preview();
}

static bool has_preview(const Target *t)
{
    return t->tone.mirek > 0 || t->tone.hue >= 0;
}

// A filled switch is on. Keep the saved tone visible as an outline while off.
static void style_power(lv_obj_t *button, const Target *t, bool on, int border)
{
    if (!has_preview(t)) return;
    if (!t->mixed) {
        if (!on) {
            lv_obj_set_style_border_width(button,border,0);
            lv_obj_set_style_border_color(button,lv_color_hex(accent_for(t->tone)),0);
        }
        return;
    }
    lv_obj_set_style_bg_color(button,lv_color_hex(accent_for(t->tone)),0);
    lv_obj_set_style_bg_grad_color(button,lv_color_hex(accent_for(t->second)),0);
    lv_obj_set_style_bg_grad_dir(button,LV_GRAD_DIR_HOR,0);
    lv_obj_set_style_bg_grad_dir(button,LV_GRAD_DIR_NONE,LV_STATE_PRESSED);
    if (!on) {
        // LVGL borders are solid. Mask the middle to keep both colours visible.
        lv_obj_t *centre = lv_obj_create(button);
        lv_obj_remove_style_all(centre);
        lv_obj_set_clickable(centre,false);
        lv_obj_set_scrollable(centre,false);
        int width = lv_obj_get_style_width(button,0);
        int height = lv_obj_get_style_height(button,0);
        lv_obj_set_size(centre,width-2*border,height-2*border);
        lv_obj_center(centre);
        lv_obj_set_style_radius(centre,lv_obj_get_style_radius(button,0)-border,0);
        lv_obj_set_style_bg_opa(centre,LV_OPA_COVER,0);
        lv_obj_set_style_bg_color(centre,lv_color_hex(PANEL),0);
        lv_obj_move_to_index(centre,0);
    }
}

static lv_color_t sample_color(Tone tone)
{
    return tone.mirek ? white_preview(tone.mirek) : lv_color_hsv_to_rgb(tone.hue,tone.saturation,100);
}

static void sample_dot(lv_obj_t *card, lv_obj_t *caption, Tone tone, int offset)
{
    lv_obj_t *dot = lv_obj_create(card);
    lv_obj_remove_style_all(dot);
    lv_obj_set_clickable(dot,false);
    lv_obj_set_scrollable(dot,false);
    lv_obj_set_size(dot,18,18);
    lv_obj_set_style_radius(dot,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_bg_color(dot,sample_color(tone),0);
    lv_obj_set_style_bg_opa(dot,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(dot,1,0);
    lv_obj_set_style_border_color(dot,lv_color_hex(WHITE),0);
    lv_obj_align_to(dot,caption,LV_ALIGN_OUT_LEFT_MID,offset-8,0);
}

static void list_status(lv_obj_t *card, const Target *t)
{
    char status[52], level[12], temperature[16];
    if (t->on && t->brightness >= 0) snprintf(level,sizeof level,"%d%%",t->brightness);
    else strcpy(level,t->on ? "On" : "Off");
    static const char *const kind[] = {"Zone  /  ","Room  /  ","Light  /  "};
    const char *prefix = ui.filter == FAVS ? kind[t->kind] : "";
    const char *name = NULL;
    if (t->mixed) name = "mixed";
    else if (t->tone.mirek) {
        int m = t->tone.mirek;
        snprintf(temperature,sizeof temperature,"%d K",(1000000+m/2)/m);
        name = temperature;
    } else if (has_preview(t)) name = colour_name(t->tone);
    snprintf(status,sizeof status,"%s%s%s%s",prefix,level,name ? "  /  " : "",name ? name : "");
    int inset = t->mixed ? 20 : name ? 13 : 0;
    lv_obj_t *caption = label(card,status,inset,18,LV_SIZE_CONTENT,FONT(18),t->on ? WHITE : MUTED);
    if (name) sample_dot(card,caption,t->tone,t->mixed ? -14 : 0);
    if (t->mixed) sample_dot(card,caption,t->second,0);
}

static void scene_header(lv_obj_t *scr, const char *title, const char *subtitle)
{
    button(LV_SYMBOL_LEFT,CANCEL,-132,-189,80,80,FONT(32),PANEL,WHITE);
    lv_obj_t *name = label(scr,title,40,-201,240,&kui_font_name,WHITE);
    lv_label_set_long_mode(name,LV_LABEL_LONG_SCROLL_CIRCULAR);
    name = label(scr,subtitle,40,-169,246,FONT(18),MUTED);
    lv_label_set_long_mode(name,LV_LABEL_LONG_SCROLL_CIRCULAR);
}

static void scene_row(lv_obj_t *card, const SceneInfo *s, int row, int y)
{
    const char *status = s->playing ? "Playing" : s->active ? "Active" : "Static";
    char speed[32];
    if (s->dynamic && !s->playing) status = s->active ? "Still" : "Dynamic";
    if (s->dynamic && s->speed >= 0) {
        snprintf(speed,sizeof speed,"%s  %d%%",status,s->speed);
        status = speed;
    }
    int offset = s->count ? 13 + (s->count-1)*8 : 0;
    lv_obj_t *caption = label(card,status,offset,18,LV_SIZE_CONTENT,FONT(18),s->active ? AMBER : MUTED);
    for (int i=0; i<s->count; ++i) sample_dot(card,caption,s->samples[i],(i+1-s->count)*16);
    if (s->dynamic) {
        lv_obj_t *toggle = button(s->playing ? LV_SYMBOL_STOP : LV_SYMBOL_PLAY,
                                  ROW+ROWS+row,136,y,88,84,FONT(32),
                                  s->playing ? AMBER : PANEL,s->playing ? INK : WHITE);
        lv_obj_set_ext_click_area(toggle,2);
    }
}

static void scene_detail(lv_obj_t *scr)
{
    const Target *t = &ui.scenes.items[ui.scene];
    const SceneInfo *s = &t->scene;
    scene_header(scr,t->name,current()->name);
    for (int i=0; i<s->count; ++i) {
        Tone tone = s->samples[i];
        lv_obj_t *dot = lv_obj_create(scr);
        lv_obj_remove_style_all(dot);
        lv_obj_set_clickable(dot,false);
        lv_obj_set_scrollable(dot,false);
        lv_obj_set_size(dot,48,48);
        lv_obj_set_style_radius(dot,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_bg_opa(dot,LV_OPA_COVER,0);
        lv_obj_set_style_bg_color(dot,sample_color(tone),0);
        lv_obj_align(dot,LV_ALIGN_CENTER,(2*i+1-s->count)*28,-116);
    }
    label(scr,s->playing ? "Playing" : s->active ? "Still" : "Dynamic scene",
          0,-70,320,FONT(18),s->playing ? AMBER : MUTED);
    if (s->speed >= 0) {
        button(LV_SYMBOL_MINUS,PREV,-130,-6,96,88,FONT(32),PANEL,WHITE);
        button(LV_SYMBOL_PLUS,NEXT,130,-6,96,88,FONT(32),PANEL,WHITE);
        label(scr,"Speed",0,-28,140,FONT(18),MUTED);
        char value[12];
        snprintf(value,sizeof value,"%d%%",ui.speed);
        label(scr,value,0,9,154,&kui_font_title,WHITE);
        if (ui.speed != s->speed)
            bottom("Save speed",SAVE_SPEED,0,84,290,80,FONT(24),PANEL,AMBER);
        else label(scr,"Saved on Bridge",0,84,340,FONT(18),MUTED);
    } else label(scr,"Speed unavailable",0,0,340,FONT(24),MUTED);
    if (ui.busy) label(scr,"Updating...",0,177,280,FONT(24),WHITE);
    else if (s->speed != ui.speed) bottom("Cancel",RESET_SPEED,0,177,278,84,FONT(24),PANEL,WHITE);
    else if (s->playing) bottom(LV_SYMBOL_STOP "  Stop",GO,0,177,278,84,FONT(24),AMBER,INK);
    else {
        bottom("Still",STILL,-78,177,144,84,FONT(24),PANEL,WHITE);
        bottom(LV_SYMBOL_PLAY "  Play",GO,78,177,144,84,FONT(24),AMBER,INK);
    }
}

static void list_page(lv_obj_t *scr)
{
    bool scenes = ui.page == SCENE_LIST;
    int n = scenes ? ui.scenes.count : total();
    int selected = scenes ? ui.scene : position(ui.index);
    int rows = scenes ? SCENE_ROWS : ROWS;
    int base = selected / rows * rows;
    if (scenes) scene_header(scr,"Scenes",current()->name);
    else tabs();
    if (!n) {
        label(scr,"No saved scenes",0,0,350,FONT(24),WHITE);
        label(scr,"Add one in the Hue app.",0,46,340,FONT(18),MUTED);
        return;
    }
    for (int row = 0; row < rows && base + row < n; ++row) {
        int pos = base + row;
        const Target *t = scenes ? &ui.scenes.items[pos] : &ui.catalog.items[nth(ui.filter,pos)];
        bool full = scenes && !t->scene.dynamic;
        int y = scenes ? -98 + row*92 : -121 + row*73;
        unsigned bg = selected == pos ? 0x343e48 : PANEL;
        lv_obj_t *card = button("",ROW+row,full ? 0 : -48,y,full ? 360 : 270,
                                scenes ? 84 : 68,FONT(18),bg,WHITE);
        lv_obj_set_ext_click_area(card,2);
        if (pos == selected && n > 1) {
            lv_obj_set_style_outline_width(card,2,0);
            lv_obj_set_style_outline_color(card,lv_color_hex(MUTED),0);
        }
        lv_obj_t *name = label(card,t->name,0,scenes ? -14 : -11,full ? 330 : 248,
                               &kui_font_name,WHITE);
        lv_label_set_long_mode(name,LV_LABEL_LONG_SCROLL_CIRCULAR);
        if (scenes) { scene_row(card,&t->scene,row,y); continue; }
        list_status(card,t);
        unsigned accent = accent_for(t->tone);
        lv_obj_t *toggle = button(LV_SYMBOL_POWER,ROW+ROWS+row,139,y,88,68,FONT(32),
                                  t->on ? accent : PANEL,t->on ? INK : WHITE);
        style_power(toggle,t,t->on,3);
        lv_obj_set_ext_click_area(toggle,2);
    }
    int pages = (n+rows-1)/rows;
    if (pages > 1) {
        bottom(LV_SYMBOL_LEFT,PREV,-116,180,100,82,FONT(32),PANEL,WHITE);
        bottom(LV_SYMBOL_RIGHT,NEXT,116,180,100,82,FONT(32),PANEL,WHITE);
    }
    char progress[36];
    if (ui.busy) strcpy(progress,"Updating...");
    else if (pages > 1) snprintf(progress,sizeof progress,"%s%d / %d",
                                 scenes ? "" : LV_SYMBOL_REFRESH "  ",base/rows+1,pages);
    else strcpy(progress, scenes ? "Back" : LV_SYMBOL_REFRESH "  Refresh");
    if (scenes && pages > 1) {
        // The page counter is a readout. Use the back arrow to leave scenes.
        label(scr,progress,0,180,124,FONT(24),WHITE);
    } else {
        const lv_font_t *font = pages > 1 && (pages > 9 || ui.busy) ? FONT(18) : FONT(24);
        bottom(progress,scenes ? CANCEL : SYNC,0,180,pages > 1 ? 116 : 250,82,font,PANEL,WHITE);
    }
}

static void settings(void)
{
    heading("Options");
    bottom(current()->favorite ? "Remove favourite" : "Add favourite",PIN,0,-65,328,72,FONT(24),AMBER,INK);
    bottom(LV_SYMBOL_REFRESH "  Refresh",SYNC,0,15,328,72,FONT(24),PANEL,WHITE);
    bottom("Change Bridge",SEARCH,0,95,328,72,FONT(24),PANEL,WHITE);
    bottom("Forget Bridge",ASK_FORGET,0,179,308,80,FONT(24),PANEL,ERROR);
}

static void welcome(lv_obj_t *scr)
{
    label(scr,HUE_DOT_DISPLAY_NAME,0,-180,310,&kui_font_title,AMBER);
    label(scr,"The developer is responsible for this independent app. Signify does not provide it.",
          0,-91,334,FONT(18),MUTED);
    label(scr,"Some lighting effects can trigger migraines or seizures. Stop immediately if you feel unwell.",
          0,25,342,FONT(18),WHITE);
    label(scr,ui.error ? messages[ui.error] : "Your Bridge key is stored on this Dot without encryption.",
          0,101,332,FONT(18),ui.error ? ERROR : MUTED);
    bottom(ui.busy ? "Saving..." : "Continue",GO,0,179,288,88,FONT(24),AMBER,INK);
}

static void confirm_forget(lv_obj_t *scr)
{
    label(scr,"Forget Bridge?",0,-176,344,&kui_font_title,WHITE);
    label(scr,"Remove the saved key and all favourites from this Dot. Pair again to reconnect.",
          0,-77,334,FONT(24),WHITE);
    label(scr,"This keeps access enabled on the Bridge itself.",0,19,320,FONT(18),MUTED);
    bottom(ui.busy ? "Removing..." : "Forget",REMOVE,0,91,284,80,FONT(24),ERROR,INK);
    bottom("Cancel",CANCEL,0,181,284,80,FONT(24),PANEL,WHITE);
}

static void control_page(lv_obj_t *scr)
{
    const Target *t = current();
    tabs();
    int count = total();
    if (count > 1) {
        button(LV_SYMBOL_LEFT,PREV,-165,-128,78,66,FONT(32),INK,WHITE);
        button(LV_SYMBOL_RIGHT,NEXT,165,-128,78,66,FONT(32),INK,WHITE);
    }
    lv_obj_t *name = label(scr,t->name,0,-130,count > 1 ? 250 : 350,&kui_font_title,WHITE);
    lv_label_set_long_mode(name, LV_LABEL_LONG_SCROLL_CIRCULAR);

    int preview = ui.busy && ui.job.action == WRITE ? ui.job.brightness : ui.pending;
    int level = preview > 0 ? preview : t->brightness;
    bool on = preview > 0 || t->on;
    unsigned accent = accent_for(t->tone);
    lv_obj_t *arc = NULL;
    if (level >= 0) {
        arc = lv_arc_create(scr);
        lv_obj_set_size(arc,236,236);
        lv_obj_set_adv_hittest(arc,true);
        lv_obj_set_ext_click_area(arc,6);
        lv_obj_align(arc,LV_ALIGN_CENTER,0,14);
        lv_arc_set_range(arc,1,100);
        lv_arc_set_value(arc,level > 0 ? level : 1);
        lv_arc_set_bg_angles(arc,125,55);
        lv_obj_set_style_arc_color(arc,lv_color_hex(PANEL),LV_PART_MAIN);
        lv_obj_set_style_arc_color(arc,lv_color_hex(on ? accent : 0x83929e),LV_PART_INDICATOR);
        lv_obj_set_style_arc_width(arc,18,LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc,18,LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(arc,lv_color_hex(WHITE),LV_PART_KNOB);
        lv_obj_set_style_pad_all(arc,5,LV_PART_KNOB);
        lv_obj_add_event_cb(arc,arc_move,LV_EVENT_VALUE_CHANGED,NULL);
        lv_obj_add_event_cb(arc,arc_move,LV_EVENT_RELEASED,NULL);
    }
    lv_obj_t *power = button("",POWER,0,14,164,164,FONT(24),on ? accent : PANEL,WHITE);
    lv_obj_set_style_radius(power,LV_RADIUS_CIRCLE,0);
    style_power(power,t,on,6);
    // Give the ring first refusal on diagonal touches. The arc's advanced
    // hit test lets central taps through to the power switch.
    if (arc) lv_obj_move_to_index(arc,-1);
    unsigned text = on ? INK : WHITE;
    label(power,LV_SYMBOL_POWER,0,-31,90,FONT(32),text);
    ui.number = label(power,on ? "On" : "Off",0,24,164,FONT(48),text);
    if (on && level >= 0) show_level(level);

    bool colors = t->color || t->white;
    bool scenes = t->area[0];
    bool four = colors && scenes;
    int side = four ? 132 : 120;
    int width = four ? 80 : 104;
    int height = four ? 88 : 92;
    int y = four ? 166 : 168;
    bottom(LV_SYMBOL_LIST,SHOW_LIST,-side,y,width,height,FONT(32),PANEL,WHITE);
    bottom(LV_SYMBOL_SETTINGS,OPTIONS,side,y,width,height,FONT(32),PANEL,WHITE);
    if (ui.busy) label(scr,"Updating...",0,y,132,FONT(18),MUTED);
    else if (four) {
        bottom(LV_SYMBOL_TINT,SHOW_COLOR,-44,y,width,height,FONT(32),PANEL,AMBER);
        bottom("Scenes",SHOW_SCENES,44,y,width,height,FONT(18),PANEL,WHITE);
    } else if (colors || scenes) {
        const char *action = scenes ? "Scenes" : t->color ? "Colour" : "White";
        bottom(action,scenes ? SHOW_SCENES : SHOW_COLOR,0,y,120,height,FONT(24),PANEL,WHITE);
    } else bottom(LV_SYMBOL_REFRESH,SYNC,0,y,120,height,FONT(32),PANEL,WHITE);
}

void ui_tick(void)
{
    if (ui.pending && lv_tick_elaps(ui.last_step) >= 250)
        start((Job){.action=WRITE, .target=*current(), .brightness=ui.pending});
    if (!ui.dirty) return;
    ui.dirty = false;
    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    ui.number = NULL;
    if (ui.busy && ui.job.action == LOAD && ui.page == PAIRING) {
        label(scr,HUE_DOT_DISPLAY_NAME,0,-26,342,&kui_font_title,AMBER);
        label(scr,"Starting up...",0,24,300,FONT(18),MUTED);
    } else if (ui.busy && (ui.job.action == LOAD || ui.job.action == SCAN)) {
        label(scr,LV_SYMBOL_WIFI,0,-80,120,FONT(48),AMBER);
        label(scr,"Finding Hue Bridge",0,0,390,FONT(32),WHITE);
        label(scr,"Searching your local network...",0,62,370,FONT(18),MUTED);
    } else if (ui.page == CONTROL) control_page(scr);
    else if (ui.page == OVERVIEW || ui.page == SCENE_LIST) list_page(scr);
    else if (ui.page == SCENE_DETAIL) scene_detail(scr);
    else if (ui.page == PALETTE) palette(scr);
    else if (ui.page == SETTINGS) settings();
    else if (ui.page == WELCOME) welcome(scr);
    else if (ui.page == CONFIRM_FORGET) confirm_forget(scr);
    else {
        bool pairing = ui.page == PAIRING;
        bool retry = ui.paired && ui.error != UNAUTHORIZED;
        if (ui.paired && ui.catalog.count)
            button(LV_SYMBOL_CLOSE,CANCEL,-136,-178,72,72,FONT(24),PANEL,WHITE);
        bool can_forget = !pairing && ui.paired;
        label(scr,pairing ? "Bridge found" : "Hue Bridge",0,-166,278,&kui_font_name,WHITE);
        if (pairing) {
            char name[32];
            snprintf(name,sizeof name,"Hue Bridge - %.6s",ui.ids[ui.choice]+10);
            label(scr,name,0,-89,254,FONT(24),AMBER);
            if (ui.count > 1) {
                button(LV_SYMBOL_LEFT,PREV,-166,-89,76,72,FONT(32),INK,WHITE);
                button(LV_SYMBOL_RIGHT,NEXT,166,-89,76,72,FONT(32),INK,WHITE);
            }
        }
        label(scr,ui.error ? messages[ui.error] : "Press the round button on your Bridge, then tap Pair.",
              0,pairing ? -4 : -78,340,FONT(24),ui.error ? ERROR : WHITE);
        const char *action = pairing ? "Pair" : (retry ? "Refresh" : "Scan again");
        bottom(ui.busy ? "Connecting..." : action,GO,0,can_forget ? 3 : 89,300,80,FONT(24),AMBER,INK);
        if (pairing || retry) bottom("Scan again",SEARCH,0,can_forget ? 91 : 179,300,80,FONT(24),PANEL,WHITE);
        if (can_forget) bottom("Forget Bridge",ASK_FORGET,0,179,300,80,FONT(24),PANEL,ERROR);
    }
}

void ui_start(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr,lv_color_hex(INK),0);
    lv_obj_set_style_bg_opa(scr,LV_OPA_COVER,0);
    lv_obj_set_scrollable(scr,false);
    start((Job){.action=LOAD});
}
