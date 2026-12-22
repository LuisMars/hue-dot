// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"
#include "lvgl.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AREA "abcdefff-2222-3333-4444-555555555555"
#define GROUP "11111111-2222-3333-4444-555555555555"
#define BULB  "66666666-7777-8888-9999-000000000000"
#define PLUG  "abcdefab-2222-3333-4444-555555555555"
#define RES "/clip/v2/resource/"
#define DATA(items) "{\"errors\":[],\"data\":[" items "]}"

static const char *override;
static Job last;
static int jobs;
static uint32_t pixels[502][410];
static lv_indev_t *pointer;
static lv_indev_data_t sample;
static lv_display_t *display;

void submit(Job job) { last = job; ++jobs; }

static Result mock(const Bridge *b, Method method, const char *path, const char *body,
                   const char **response)
{
    if (!strcmp(path, "/api/config")) {
        assert(method == GET && *b->id && !*b->key && !body);
        *response = "{\"bridgeid\":\"001788FFFE123456\"}";
    } else if (!strcmp(path, "/api")) {
        assert(method == POST && *b->id && !*b->key && strstr(body,"devicetype"));
        *response = "[{\"success\":{\"username\":\"fake-key\"}}]";
    } else {
        assert(!strcmp(b->key,"fake-key"));
        if (method == PUT) {
            if (!strcmp(path, RES "grouped_light/" GROUP)) {
                assert(!strcmp(body,"{\"on\":{\"on\":false}}"));
                *response = DATA("{\"rid\":\"" GROUP "\"}");
            } else {
                assert(!strcmp(path, RES "light/" BULB));
                assert(!strcmp(body,"{\"on\":{\"on\":true},\"dimming\":{\"brightness\":55}}"));
                *response = DATA("{\"rid\":\"" BULB "\"}");
            }
        } else if (!strcmp(path, RES "zone"))
            *response = DATA("{\"id\":\"" AREA "\",\"metadata\":{\"name\":\"Salón y baño\"},\"services\":["
                "{\"rtype\":\"other\"},{\"rtype\":\"grouped_light\",\"rid\":\"" GROUP "\"}]}");
        else if (!strcmp(path, RES "room"))
            *response = DATA("{\"metadata\":{\"name\":\"Kitchen\"},\"services\":["
                "{\"rtype\":\"grouped_light\",\"rid\":\"" PLUG "\"}]}");
        else if (!strcmp(path, RES "grouped_light"))
            *response = DATA("{\"id\":\"" GROUP "\",\"on\":{\"on\":true},\"dimming\":{\"brightness\":72.2}},"
                "{\"id\":\"" PLUG "\",\"on\":{\"on\":false},\"color_temperature\":{\"mirek\":370,\"mirek_valid\":true}}");
        else if (!strcmp(path, RES "light"))
            *response = DATA("{\"id\":\"" PLUG "\",\"metadata\":{\"name\":\"Plug\"},\"on\":{\"on\":true}},"
                "{\"id\":\"" BULB "\",\"metadata\":{\"name\":\"Lámpara 2\"},\"color\":{\"xy\":{\"x\":0.16,\"y\":0.11}},\"color_temperature\":{\"mirek\":250,\"mirek_valid\":false,\"mirek_schema\":{\"mirek_minimum\":190,\"mirek_maximum\":400}},\"on\":{\"on\":false},"
                "\"dimming\":{\"brightness\":50}}");
        else assert(0);
    }
    if (override) *response = override;
    return OK;
}

static Result preview_mock(const Bridge *b, Method method, const char *path, const char *body,
                           const char **response)
{
    (void)b;
    assert(method == GET && !body);
    if (!strcmp(path, RES "grouped_light"))
        *response = DATA("{\"id\":\"" GROUP "\",\"on\":{\"on\":true},\"color\":{}},"
                         "{\"id\":\"" AREA "\",\"on\":{\"on\":false},\"color_temperature\":{}}");
    else if (!strcmp(path, RES "zone"))
        *response = DATA("{\"metadata\":{\"name\":\"Zone\"},\"services\":["
                         "{\"rtype\":\"grouped_light\",\"rid\":\"" GROUP "\"}],\"children\":["
                         "{\"rtype\":\"light\",\"rid\":\"" PLUG "\"},"
                         "{\"rtype\":\"light\",\"rid\":\"" BULB "\"}]}");
    else if (!strcmp(path, RES "room"))
        *response = DATA("{\"metadata\":{\"name\":\"Room\"},\"services\":["
                         "{\"rtype\":\"grouped_light\",\"rid\":\"" AREA "\"}],\"children\":["
                         "{\"rtype\":\"device\",\"rid\":\"" GROUP "\"}]}");
    else if (!strcmp(path, RES "light"))
        *response = DATA("{\"id\":\"" PLUG "\",\"metadata\":{\"name\":\"A\"},\"on\":{\"on\":false},"
                         "\"owner\":{\"rid\":\"" GROUP "\"},\"color_temperature\":{\"mirek\":370}},"
                         "{\"id\":\"" BULB "\",\"metadata\":{\"name\":\"B\"},\"on\":{\"on\":true},"
                         "\"color\":{\"xy\":{\"x\":0.15,\"y\":0.06}}}");
    else assert(0);
    return OK;
}

static const char *expected_scene;

static Result feature_mock(const Bridge *b, Method method, const char *path, const char *body,
                           const char **response)
{
    assert(!strcmp(b->key,"fake-key"));
    if (method == GET) {
        assert(!strcmp(path, RES "scene") && !body);
        *response = DATA("{\"id\":\"" BULB "\",\"group\":{\"rid\":\"" PLUG "\"},\"metadata\":{\"name\":\"Other\"}},"
                         "{\"id\":\"" GROUP "\",\"group\":{\"rid\":\"" AREA "\"},\"metadata\":{\"name\":\"Café\"},"
                         "\"speed\":0.35,\"status\":{\"active\":\"dynamic_palette\"},\"palette\":{\"color\":["
                         "{\"color\":{\"xy\":{\"x\":0.15,\"y\":0.06}}},{\"color\":{\"xy\":{\"x\":0.64,\"y\":0.33}}}]}},"
                         "{\"id\":\"" BULB "\",\"group\":{\"rid\":\"" AREA "\"},\"metadata\":{\"name\":\"Lamp\"},"
                         "\"actions\":[{\"action\":{\"on\":{\"on\":false},\"color_temperature\":{\"mirek\":200}}},"
                         "{\"action\":{\"color_temperature\":{\"mirek\":370}}}]}");
    } else {
        assert(method == PUT && body);
        if (!strcmp(path, RES "scene/" GROUP)) {
            assert(expected_scene && !strcmp(body,expected_scene));
            *response = DATA("{\"rid\":\"" GROUP "\"}");
        } else {
            assert(!strcmp(path, RES "light/" BULB));
            assert(!strcmp(body,"{\"on\":{\"on\":true},\"color\":{\"xy\":{\"x\":0.1500,\"y\":0.0600}}}") ||
                   !strcmp(body,"{\"on\":{\"on\":true},\"color_temperature\":{\"mirek\":400}}") ||
                   !strcmp(body,"{\"on\":{\"on\":true},\"color_temperature\":{\"mirek\":190}}"));
            *response = DATA("{\"rid\":\"" BULB "\"}");
        }
    }
    return OK;
}

static Catalog api_tests(void)
{
    assert(valid_ip("192.168.1.40") && valid_ip("10.0.0.1"));
    assert(!valid_ip("09.5.0.1") && !valid_ip("192.168.1.256"));
    assert(!valid_ip("1.2.3") && !valid_ip("1.2.3.4/foo") && !valid_ip(""));
    Bridge b = {.ip="192.168.1.40",.id="001788fffe123456"};
    override = "{\"bridgeid\":\"001788FFFE987654\"}";
    assert(identify(&b,mock) == INVALID);
    override = NULL;
    assert(identify(&b,mock) == OK);
    override = "[{\"error\":{\"type\":101}}]";
    assert(pair(&b,mock) == PRESS_LINK && !b.key[0]);
    override = NULL;
    assert(pair(&b,mock) == OK && valid_bridge(&b));
    Catalog c = {0};
    Catalog preview = {0};
    assert(discover(&b,preview_mock,&preview) == OK && preview.count == 4);
    Target *zone = &preview.items[0], *room = &preview.items[1];
    assert(zone->on && zone->tone.hue == 240 && !zone->mixed);
    assert(!room->on && room->tone.mirek == 370);
    include_preview(zone,&preview.items[3]);
    assert(!zone->mixed);
    preview.items[2].on = true;
    include_preview(zone,&preview.items[2]);
    assert(zone->mixed && zone->second.mirek == 370);
    free(preview.items);
    puts("Group previews from zone lights, room devices and mixed colours passed");
    assert(discover(&b,mock,&c) == OK && c.count == 4);
    assert(c.items[0].kind == ZONE && c.items[0].brightness == 72);
    assert(!strcmp(c.items[0].name,"Salón y baño"));
    assert(c.items[1].kind == ROOM && !c.items[1].on);
    assert(c.items[2].kind == LIGHT && !strcmp(c.items[2].name,"Lámpara 2"));
    Catalog scenes = {0};
    assert(list_scenes(&b,feature_mock,&c.items[0],&scenes) == OK);
    assert(scenes.count == 2 && !strcmp(scenes.items[0].name,"Café"));
    Target *scene = scenes.items;
    assert(scene->scene.dynamic && scene->scene.playing && scene->scene.speed == 35);
    assert(scene->scene.count == 2 && scene->scene.samples[0].hue == 240);
    assert(!scene[1].scene.dynamic && scene[1].scene.count == 1 && scene[1].scene.samples[0].mirek == 370);
    assert(control_scene(&b,feature_mock,&scene[1],SCENE_PLAY,0) == INVALID);
    assert(control_scene(&b,feature_mock,scene,SCENE_SPEED,101) == INVALID);
    expected_scene = "{\"recall\":{\"action\":\"active\"}}";
    assert(control_scene(&b,feature_mock,scene,SCENE_RECALL,0) == OK);
    expected_scene = "{\"recall\":{\"action\":\"dynamic_palette\"}}";
    assert(control_scene(&b,feature_mock,scene,SCENE_PLAY,0) == OK);
    expected_scene = "{\"recall\":{\"action\":\"static\"}}";
    assert(control_scene(&b,feature_mock,scene,SCENE_STATIC,0) == OK);
    expected_scene = "{\"speed\":0.05}";
    assert(control_scene(&b,feature_mock,scene,SCENE_SPEED,5) == OK);
    expected_scene = "{\"speed\":1.00}";
    assert(control_scene(&b,feature_mock,scene,SCENE_SPEED,100) == OK);
    free(scenes.items);
    assert(c.items[1].white && c.items[1].tone.mirek == 370);
    Tone read = c.items[2].tone;
    assert(!read.mirek && read.hue >= 210 && read.hue <= 250 && read.saturation > 50);
    Tone blue = {.hue=240,.saturation=100};
    assert(set_color(&b,feature_mock,&c.items[2],blue) == OK);
    assert(set_color(&b,feature_mock,&c.items[2],(Tone){.mirek=500}) == OK);
    assert(set_color(&b,feature_mock,&c.items[2],(Tone){.mirek=153}) == OK);
    assert(set_color(&b,feature_mock,&c.items[3],(Tone){.mirek=370}) == INVALID);
    assert(set_color(&b,feature_mock,&c.items[3],blue) == INVALID);
    assert(set_color(&b,feature_mock,&c.items[2],(Tone){.hue=-1}) == INVALID);
    assert(set_color(&b,feature_mock,&c.items[2],(Tone){.saturation=101}) == INVALID);
    for (int h=0; h<360; h+=5) {
        Tone picked = {.hue=h,.saturation=83};
        Tone result = from_xy(to_xy(picked,(Gamut){0}));
        assert(result.hue == h && result.saturation == 83);
    }
    PointXY clipped = to_xy(blue,(Gamut){{.6f,.3f},{.3f,.6f},{.2f,.15f}});
    assert(fabsf(clipped.x-.2f) < .0001f && fabsf(clipped.y-.15f) < .0001f);
    assert(change(&b,mock,&c.items[0],-1) == OK);
    assert(change(&b,mock,&c.items[2],55) == OK);
    assert(change(&b,mock,&c.items[3],50) == INVALID);
    assert(change(&b,mock,&c.items[2],101) == INVALID);
    override = "{\"errors\":[{}],\"data\":[]}";
    assert(change(&b,mock,&c.items[0],-1) == REJECTED);
    override = "broken";
    assert(discover(&b,mock,&c) == INVALID && c.count == 4);
    override = DATA("");
    assert(discover(&b,mock,&c) == EMPTY);
    override = NULL;
    puts("Pairing, v2 discovery, writes and malformed responses passed");
    return c;
}

static void flush(lv_display_t *d, const lv_area_t *area, uint8_t *data)
{
    (void)area; (void)data;
    lv_display_flush_ready(d);
}

// Nominal pixel pitch is 0.081 mm. Check the actual LVGL touch rectangles,
// including any padding, rather than only checking button visuals.
static void check_targets(const char *view)
{
    lv_obj_t *screen = lv_screen_active();
    uint32_t count = lv_obj_get_child_count(screen);
    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t *o = lv_obj_get_child(screen,i);
        if (!lv_obj_check_type(o,&lv_button_class)) continue;
        lv_area_t a;
        lv_obj_get_click_area(o,&a);
        assert(a.x1 >= 0 && a.x2 < 410 && a.y1 >= 0 && a.y2 < 502);
        if ((a.y1 + a.y2)/2 >= 410) {
            assert(lv_area_get_width(&a) >= 88 && lv_area_get_height(&a) >= 88);
            // The central 88px of each footer target must fit the glass.
            int x = (a.x1+a.x2+1)/2;
            int y = (a.y1+a.y2+1)/2;
            int left = 114 - (x-44), right = (x+43) - 295;
            int dx = left > right ? left : right;
            int dy = y+43 - 387;
            if (dx > 0) assert(dx*dx + dy*dy <= 114*114);
        }
        for (uint32_t j = 0; j < i; ++j) {
            lv_obj_t *other = lv_obj_get_child(screen,j);
            if (!lv_obj_check_type(other,&lv_button_class)) continue;
            lv_area_t b;
            lv_obj_get_click_area(other,&b);
            if (a.x2 >= b.x1 && a.x1 <= b.x2 && a.y2 >= b.y1 && a.y1 <= b.y2) {
                fprintf(stderr,"%s: overlapping targets %u and %u\n",view,i,j);
                assert(false);
            }
        }
    }
}

static void capture(const char *dir, const char *name)
{
    ui_tick();
    lv_refr_now(display);
    check_targets(name);
    if (!dir) return;
    char path[512];
    snprintf(path,sizeof path,"%s/%s.ppm",dir,name);
    FILE *f = fopen(path,"wb");
    assert(f);
    fprintf(f,"P6\n410 502\n255\n");
    for (int y=0;y<502;y++) for (int x=0;x<410;x++) {
        int dx = x<114 ? 114-x : x>295 ? x-295 : 0;
        int dy = y<114 ? 114-y : y>387 ? y-387 : 0;
        uint32_t c = dx*dx+dy*dy > 114*114 ? 0 : pixels[y][x];
        fputc(c>>16,f); fputc(c>>8,f); fputc(c,f);
    }
    fclose(f);
}

static void read_touch(lv_indev_t *dev, lv_indev_data_t *data)
{
    (void)dev;
    *data = sample;
}

static void tap(int x, int y)
{
    sample.point = (lv_point_t){x,y};
    sample.state = LV_INDEV_STATE_PRESSED;
    lv_indev_read(pointer);
    sample.state = LV_INDEV_STATE_RELEASED;
    lv_indev_read(pointer);
    ui_tick();
    lv_refr_now(display);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : NULL;
    Catalog c = api_tests();
    lv_init();
    display = lv_display_create(410,502);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_flush_cb(display,flush);
    lv_display_set_buffers(display,pixels,NULL,sizeof pixels,LV_DISPLAY_RENDER_MODE_FULL);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer,read_touch);
    ui_start();
    assert(last.action == LOAD);
    ui_answer((Answer){.notice=true});
    capture(dir,"welcome");
    tap(205,433);
    assert(last.action == ACKNOWLEDGE);
    ui_answer((Answer){.result=STORAGE});
    capture(dir,"notice_error");
    ui_key(POWER);
    assert(last.action == ACKNOWLEDGE);
    ui_answer((Answer){0});
    assert(last.action == LOAD);
    capture(dir,"setup");
    ui_answer((Answer){.result=NOT_FOUND});
    capture(dir,"missing");
    tap(205,359);
    assert(last.action == SCAN);
    ui_answer((Answer){.count=2,.ids={"001788FFFE123456","001788FFFE987654"}});
    capture(dir,"picker");
    tap(369,162);
    ui_key(POWER);
    assert(last.action == LINK && last.choice == 1);
    ui_answer((Answer){.result=PRESS_LINK});
    capture(dir,"press");
    tap(205,436);
    assert(last.action == SCAN);
    ui_answer((Answer){.count=1,.ids={"001788FFFE123456"}});
    capture(dir,"pair");
    ui_key(POWER);
    assert(last.action == LINK && last.choice == 0);
    ui_answer((Answer){.paired=true,.catalog=c});
    capture(dir,"zones");
    lv_obj_t *screen = lv_screen_active();
    const lv_font_t *font = NULL;
    for (uint32_t i = 0; i < lv_obj_get_child_count(screen); ++i) {
        lv_obj_t *child = lv_obj_get_child(screen, i);
        if (lv_obj_check_type(child, &lv_label_class) &&
            !strcmp(lv_label_get_text(child), "Salón y baño"))
            font = lv_obj_get_style_text_font(child, LV_PART_MAIN);
    }
    assert(font);
    for (const uint32_t *p = U"áéíóúüñÁÉÍÓÚÜÑàèòïçÀÈÒÏÇ·2"; *p; ++p) {
        lv_font_glyph_dsc_t glyph;
        assert(lv_font_get_glyph_dsc(font, &glyph, *p, 0) && !glyph.is_placeholder);
    }
    // A group with both colours and scenes has four distinct footer buttons.
    c.items[0].color = true;
    ui_key(NEXT);
    capture(dir,"four_buttons");
    tap(119,453); // left edge of the droplet
    capture(dir,"group_color");
    ui_key(BACK);
    capture(NULL,"");
    tap(209,453); // left edge of Scenes
    assert(last.action == SCENES);
    Catalog scenes = {.items=calloc(5,sizeof(Target)),.count=5};
    for (int i=0;i<5;++i) {
        strcpy(scenes.items[i].rid,GROUP);
        snprintf(scenes.items[i].name,sizeof scenes.items[i].name,"Escena %d",i+1);
    }
    scenes.items[0].scene=(SceneInfo){.dynamic=true,.speed=35,.count=2,.samples={{240,80,0},{25,95,0}}};
    ui_answer((Answer){.paired=true,.catalog=scenes});
    capture(dir,"scenes");
    tap(341,153);
    assert(last.action == RECALL && last.command == SCENE_PLAY);
    ui_answer((Answer){.paired=true});
    capture(dir,"playing");
    int scene_jobs = jobs;
    tap(155,153);
    tap(332,245);
    capture(dir,"pending_speed");
    assert(jobs == scene_jobs);
    tap(205,428); // cancel speed change
    assert(jobs == scene_jobs);
    ui_key(BRIGHTER);
    capture(NULL,"");
    tap(205,335);
    assert(last.action == RECALL && last.command == SCENE_SPEED && last.speed == 40);
    ui_answer((Answer){.paired=true});
    capture(dir,"speed_saved");
    tap(205,428);
    assert(last.action == RECALL && last.command == SCENE_STATIC);
    ui_answer((Answer){.paired=true});
    capture(dir,"stopped");
    ui_key(BACK);
    capture(NULL,"");
    tap(359,463); // outer edge of the next page arrow
    capture(dir,"last_scene");
    tap(48,463); // outer edge of the previous page arrow
    capture(NULL,"");
    ui_key(NEXT);
    ui_key(DARKER);
    ui_key(POWER);
    assert(last.command == SCENE_RECALL && last.action == RECALL && !strcmp(last.target.name,"Escena 5"));
    ui_answer((Answer){.paired=true});
    assert(last.action == REFRESH);
    Catalog refreshed = {.items=malloc(sizeof(Target)*4),.count=4};
    memcpy(refreshed.items,c.items,4*sizeof(Target));
    ui_answer((Answer){.paired=true,.catalog=refreshed});
    c=refreshed;
    capture(NULL,"");
    tap(376,452); // outer edge of the gear
    capture(dir,"options");
    tap(205,186);
    assert(last.action == FAVORITE);
    ui_answer((Answer){.paired=true});
    capture(dir,"favorite");
    assert(c.items[0].favorite);
    tap(342,428);
    tap(205,186);
    ui_answer((Answer){.paired=true});
    capture(NULL,"");
    assert(!c.items[0].favorite);
    tap(342,428);
    tap(205,418);
    capture(dir,"forget");
    int old_jobs = jobs;
    ui_key(POWER);
    assert(jobs == old_jobs);
    ui_key(BACK);
    capture(NULL,"");
    tap(205,343);
    assert(last.action == SCAN);
    ui_answer((Answer){.paired=true,.count=1,.ids={"001788FFFE123456"}});
    ui_key(BACK);
    assert(last.action == REFRESH);
    Catalog restored = {.items=malloc(sizeof(Target)*4),.count=4};
    memcpy(restored.items,c.items,4*sizeof(Target));
    ui_answer((Answer){.paired=true,.catalog=restored});
    c=restored;
    capture(NULL,"");
    tap(205,283);
    assert(last.action == WRITE && last.target.kind == ZONE && last.brightness == -1);
    int before = jobs;
    ui_key(POWER);
    assert(jobs == before);
    ui_answer((Answer){.paired=true});
    capture(dir,"off");
    tap(314,56);
    assert(last.action == REFRESH);
    Catalog copy = {.items=malloc(sizeof(Target)*4),.count=4};
    memcpy(copy.items,c.items,4*sizeof(Target));
    ui_answer((Answer){.paired=true,.catalog=copy});
    capture(dir,"lights");
    tap(345,216);
    assert(last.action == WRITE && !strcmp(last.target.rid,PLUG));
    ui_answer((Answer){.paired=true});
    capture(NULL,"");
    tap(150,139);
    tap(42,453); // list, close to the lower left corner
    capture(dir,"back_to_list");
    tap(150,139);
    tap(259,457); // right edge of Colour
    capture(dir,"palette");
    before = jobs;
    tap(316,64);
    capture(dir,"white");
    tap(91,336);
    tap(182,64);
    tap(108,313);
    capture(dir,"blue");
    assert(jobs == before);
    tap(205,429);
    assert(last.action == COLOR && abs(last.tone.hue-240)<=2 && last.tone.saturation>=98);
    ui_answer((Answer){.paired=true});
    assert(last.action == REFRESH);
    Catalog colored = {.items=malloc(sizeof(Target)*4),.count=4};
    memcpy(colored.items,copy.items,4*sizeof(Target));
    ui_answer((Answer){.paired=true,.catalog=colored});
    capture(NULL,"");
    ui_key(BRIGHTER);
    ui_key(BRIGHTER);
    lv_tick_inc(260);
    ui_tick();
    assert(last.action == WRITE && last.brightness == 60 && !strcmp(last.target.rid,BULB));
    ui_answer((Answer){.paired=true});
    capture(dir,"dimmed");
    ui_key(NEXT);
    ui_tick();
    before = jobs;
    ui_key(BRIGHTER);
    lv_tick_inc(300);
    ui_tick();
    assert(jobs == before);
    ui_key(PREV);
    capture(NULL,"");
    // A real drag sends multiple pressed samples, with time between them.
    sample.point = (lv_point_t){263,178};
    sample.state = LV_INDEV_STATE_PRESSED;
    lv_indev_read(pointer);
    lv_tick_inc(100);
    tap(205,162);
    assert(jobs > before && last.action == WRITE && last.brightness > 0);
    ui_answer((Answer){.paired=true,.result=UNREACHABLE});
    capture(dir,"retry");
    ui_key(POWER);
    assert(last.action == REFRESH);
    ui_answer((Answer){.result=OFFLINE,.paired=true});
    capture(dir,"offline");
    tap(205,436);
    tap(205,342);
    assert(last.action == FORGET);
    ui_answer((Answer){0});
    capture(dir,"forgotten");
    ui_key(POWER);
    assert(last.action == ACKNOWLEDGE);
    ui_answer((Answer){0});
    assert(last.action == LOAD);
    Catalog many = {.items=calloc(5,sizeof(Target)),.count=5};
    assert(many.items);
    for (int i=0; i<many.count; ++i) {
        many.items[i].kind=LIGHT;
        snprintf(many.items[i].rid,sizeof many.items[i].rid,"%d",i);
        snprintf(many.items[i].name,sizeof many.items[i].name,"Lámpara %d",i+1);
    }
    ui_answer((Answer){.paired=true,.catalog=many});
    capture(dir,"paged");
    tap(344,383); // lower edge of the fourth power button
    assert(last.action == WRITE && !strcmp(last.target.rid,"3"));
    ui_answer((Answer){.paired=true});
    capture(NULL,"");
    tap(358,463);
    tap(344,130);
    assert(last.action == WRITE && !strcmp(last.target.rid,"4"));
    ui_answer((Answer){.paired=true});
    capture(NULL,"");
    tap(151,466);
    assert(last.action == REFRESH);
    for (int i=0; i<4; ++i) {
        Catalog lamp = {.items=calloc(1,sizeof(Target)),.count=1};
        lamp.items[0]=(Target){.kind=LIGHT,.name="Desk",.white=true,.tone={.mirek=250},
                                .coolest=190,.warmest=400};
        ui_answer((Answer){.paired=true,.catalog=lamp});
        capture(NULL,"");
        tap(205,429);
        capture(dir,"white_only");
        before = jobs;
        if (!i) {
            sample.point = (lv_point_t){41,244};
            sample.state = LV_INDEV_STATE_PRESSED;
            lv_indev_read(pointer);
            tap(368,244);
        } else tap(91+(i-1)*114,336);
        assert(jobs == before);
        ui_key(POWER);
        int expected[] = {190,370,250,190};
        assert(last.action == COLOR && last.tone.mirek == expected[i]);
        ui_answer((Answer){.paired=true});
        assert(last.action == REFRESH);
    }
    puts("Colour wheel, white slider, presets and explicit apply passed");
    puts("Button separation, rounded corners and footer edge taps passed");
    puts("First use, storage retry, cancel and forget passed");
    puts("Accents, scenes, colour, favourites, list, touch and D-pad controls passed");
    return 0;
}
