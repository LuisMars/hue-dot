// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "color.h"
#include <stdbool.h>
#include <stddef.h>

enum { SCENE_SAMPLES = 5 };
typedef enum { SCENE_RECALL, SCENE_PLAY, SCENE_STATIC, SCENE_SPEED } SceneCommand;
typedef struct {
    Tone samples[SCENE_SAMPLES];
    int count, speed; // percent, -1 if unavailable
    bool dynamic, playing, active;
} SceneInfo;

typedef enum { ZONE, ROOM, LIGHT, KIND_COUNT } Kind;
typedef struct {
    char ip[16], id[17], key[81];
} Bridge;

typedef struct {
    Kind kind;
    char rid[37], name[97];
    bool on;
    int brightness;  // -1 when the resource has no dimmer
    char area[37];  // scene owner, distinct from the grouped_light service
    bool color, white, favorite;
    int coolest, warmest;
    Tone tone;
    bool mixed;
    Tone second;  // A second representative colour for mixed rooms and zones
    Gamut gamut;
    SceneInfo scene;
} Target;

typedef struct {
    Target *items;
    int count;
} Catalog;

typedef enum {
    OK, NOT_FOUND, OFFLINE, UNREACHABLE, INVALID, PRESS_LINK, UNAUTHORIZED,
    REJECTED, EMPTY, NO_MEMORY, STORAGE, CLOCK_UNSET, FAVORITES_FULL
} Result;

typedef enum { GET, POST, PUT } Method;
// Response lives until the next request. Only authenticated calls get a key.
typedef Result (*Request)(const Bridge *, Method, const char *path, const char *body,
                          const char **response);

bool valid_id(const char *s);
bool valid_ip(const char *s);
bool valid_bridge(const Bridge *b);
Result identify(Bridge *b, Request request);
Result pair(Bridge *b, Request request);
void include_preview(Target *group, const Target *lamp);
Result discover(const Bridge *b, Request request, Catalog *out);
Result change(const Bridge *b, Request request, const Target *target, int brightness);
Result list_scenes(const Bridge *b, Request request, const Target *area, Catalog *out);
Result control_scene(const Bridge *b, Request request, const Target *scene, SceneCommand command, int speed);
Result set_color(const Bridge *b, Request request, const Target *t, Tone tone);
