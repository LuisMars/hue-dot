// SPDX-License-Identifier: GPL-3.0-or-later
// Native LVGL display with a fake bridge. No Wi-Fi, credentials or hardware.
#include "app.h"
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t pixels[502][410];
static unsigned char rgb[502][410][3];
static bool changed, setup, notice;
static lv_indev_t *pointer;
static lv_indev_data_t sample;
static Job job;
static int latency;
static Target lamps[] = {
    {ZONE,  "1", "Downstairs", true, 72, .area="a1", .color=true, .white=true, .tone={.hue=-1}},
    {ZONE,  "2", "Upstairs", false, 40, .area="a2", .white=true, .tone={.hue=-1}},
    {ROOM,  "3", "Salón", true, 72, .area="a3", .color=true, .white=true, .tone={.hue=-1}},
    {ROOM,  "4", "Studio", false, 40, .area="a4", .white=true, .tone={.hue=-1}},
    {LIGHT, "5", "Lámpara de pie", true, 72, .color=true, .white=true, .tone={.hue=276,.saturation=85}},
    {LIGHT, "6", "Bookshelf", true, 72, .color=true, .white=true, .tone={.mirek=370}},
    {LIGHT, "7", "Desk", false, 40, .white=true, .tone={.mirek=250}},
    {LIGHT, "8", "Smart plug", false, .brightness=-1, .tone={.hue=-1}},
};
static const SceneInfo palettes[] = {
    {.dynamic=true,.speed=35,.count=5,.samples={{258,74,0},{212,92,0},{180,87,0},{151,75,0},{88,53,0}}},
    {.count=1,.samples={{.mirek=235}}},
    {.count=1,.samples={{.mirek=333}}},
    {.dynamic=true,.speed=20,.count=4,.samples={{320,72,0},{4,65,0},{27,90,0},{47,84,0}}},
    {.count=2,.samples={{.mirek=390},{.mirek=440}}},
};
static int saved_speed[4][5], active_scene[4];
static bool playing[4];
static const unsigned members[] = {3,12,3,12,1,2,4,8};

void submit(Job next)
{
    job = next;
    latency = 140;
}

static Answer simulate(void)
{
    if (job.action == FORGET) {
        for (size_t i = 0; i < sizeof lamps / sizeof lamps[0]; ++i) lamps[i].favorite = false;
        setup = notice = true;
        return (Answer){0};
    }
    if (job.action == ACKNOWLEDGE) {
        notice = false;
        return (Answer){0};
    }
    if (job.action == LOAD && notice) return (Answer){.notice=true};
    Answer a = {.paired=true};
    if ((job.action == LOAD && setup) || job.action == SCAN)
        return (Answer){.ids={"001788FFFE123456","001788FFFE789ABC"},.count=2,
                        .paired=job.action == SCAN && !setup};
    if (job.action == LINK) setup = false;
    if (job.action == FAVORITE) {
        lamps[atoi(job.target.rid)-1].favorite = !job.target.favorite;
        return a;
    }
    if (job.action == SCENES) {
        const char *names[] = {"Aurora", "Concentración", "Lectura", "Relax", "Tarde"};
        a.catalog.items = calloc(5,sizeof(Target));
        if (!a.catalog.items) return (Answer){.result=NO_MEMORY};
        a.catalog.count = 5;
        for (int j = 0; j < 5; ++j) {
            Target *scene = &a.catalog.items[j];
            strcpy(scene->name,names[j]);
            strcpy(scene->rid,job.target.rid);
            scene->brightness = 20 + j*15;
            int group = atoi(job.target.rid)-1;
            scene->scene = palettes[j];
            scene->scene.speed = saved_speed[group][j];
            scene->scene.active = active_scene[group] == j+1;
            scene->scene.playing = scene->scene.active && playing[group];
        }
        return a;
    }
    if (job.action == WRITE || job.action == RECALL || job.action == COLOR) {
        if (job.action == RECALL) {
            int g = atoi(job.target.rid)-1;
            int slot = (job.target.brightness-20)/15;
            if (job.command == SCENE_SPEED) {
                saved_speed[g][slot] = job.speed;
                return a;
            }
            active_scene[g] = slot+1;
            playing[g] = job.command == SCENE_PLAY;
            job.brightness = job.target.brightness;
        }
        if (job.action == COLOR) job.target.on = false;
        int i = atoi(job.target.rid)-1;
        for (int k = 4; k < 8; ++k) {
            if (!(members[i] & members[k])) continue;
            if (job.action == COLOR) lamps[k].tone = job.tone;
            if (job.action == RECALL && lamps[k].color)
                lamps[k].tone = job.target.scene.samples[(k-4)%job.target.scene.count];
            lamps[k].on = job.brightness > 0 || !job.target.on;
            if (job.brightness > 0 && lamps[k].brightness >= 0)
                lamps[k].brightness = job.brightness;
        }
        for (int g = 0; g < 4; ++g) {
            int sum = 0, count = 0;
            lamps[g].on = false;
            for (int k = 4; k < 8; ++k) {
                if (!(members[g] & members[k]) || !lamps[k].on) continue;
                lamps[g].on = true;
                if (lamps[k].brightness >= 0) { sum += lamps[k].brightness; count++; }
            }
            if (count) lamps[g].brightness = sum/count;
        }
        return a;
    }
    for (int g=0; g<4; ++g) {
        lamps[g].tone = (Tone){.hue=-1};
        lamps[g].mixed = false;
        for (int k=4; k<8; ++k)
            if (members[g] & members[k]) include_preview(&lamps[g],&lamps[k]);
    }
    a.catalog.count = sizeof lamps / sizeof lamps[0];
    a.catalog.items = malloc(sizeof lamps);
    if (!a.catalog.items) return (Answer){.result=NO_MEMORY};
    memcpy(a.catalog.items,lamps,sizeof lamps);
    return a;
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *data)
{
    (void)area; (void)data;
    for (int y=0;y<502;++y) for (int x=0;x<410;++x) {
        int dx = x<114 ? 114-x : x>295 ? x-295 : 0;
        int dy = y<114 ? 114-y : y>387 ? y-387 : 0;
        uint32_t c = dx*dx+dy*dy > 114*114 ? 0 : pixels[y][x];
        rgb[y][x][0] = c >> 16;
        rgb[y][x][1] = c >> 8;
        rgb[y][x][2] = c;
    }
    changed = true;
    lv_display_flush_ready(display);
}

static void read_touch(lv_indev_t *dev, lv_indev_data_t *data)
{
    (void)dev;
    *data = sample;
}

void device_start(int pairing)
{
    setup = notice = pairing;
    for (int g=0; g<4; ++g)
        for (int j=0; j<5; ++j) saved_speed[g][j] = palettes[j].speed;
    for (size_t i=0; i<sizeof lamps / sizeof lamps[0]; ++i) {
        lamps[i].coolest = 153;
        lamps[i].warmest = 500;
    }
    lv_init();
    lv_display_t *d = lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_flush_cb(d,flush);
    lv_display_set_buffers(d,pixels,NULL,sizeof pixels,LV_DISPLAY_RENDER_MODE_FULL);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer,read_touch);
    lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
    ui_start();
}

void touch(int x, int y, int pressed)
{
    sample.point = (lv_point_t){x,y};
    sample.state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    lv_indev_read(pointer);
}

const void *tick(int ms)
{
    lv_tick_inc(ms);
    if (latency > 0 && (latency -= ms) <= 0) ui_answer(simulate());
    ui_tick();
    lv_timer_handler();
    if (!changed) return NULL;
    changed = false;
    return rgb;
}
