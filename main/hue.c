// SPDX-License-Identifier: GPL-3.0-or-later
#include "hue.h"
#include "cJSON.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define API "/clip/v2/resource/"
#define field cJSON_GetObjectItemCaseSensitive

static const char *str(const cJSON *item, const char *key)
{
    return cJSON_GetStringValue(field(item, key));
}

bool valid_ip(const char *s)
{
    for (int i = 0; i < 4; ++i) {
        if (!isdigit((unsigned char)*s) || (*s == '0' && isdigit((unsigned char)s[1]))) return false;
        int n = 0;
        while (isdigit((unsigned char)*s)) {
            n = n * 10 + *s++ - '0';
            if (n > 255) return false;
        }
        if (i == 0 && (n == 0 || n == 127 || n >= 224)) return false;
        if (i != 3 && *s++ != '.') return false;
    }
    return *s == 0;
}

bool valid_id(const char *s)
{
    return s && strlen(s) == 16 && strspn(s, "abcdefABCDEF0123456789") == 16;
}

static bool valid_key(const char *s)
{
    if (!s || !*s || strlen(s) >= sizeof(((Bridge *)0)->key)) return false;
    for (; *s; ++s) if (*s < 33 || *s > 126) return false;
    return true;
}

bool valid_bridge(const Bridge *b)
{
    return valid_ip(b->ip) && valid_id(b->id) && valid_key(b->key);
}

Result identify(Bridge *b, Request request)
{
    if (!valid_ip(b->ip) || !valid_id(b->id)) return INVALID;
    const char *response;
    Bridge probe = {0};
    strcpy(probe.ip, b->ip);
    strcpy(probe.id, b->id);
    Result r = request(&probe, GET, "/api/config", NULL, &response);
    if (r != OK) return r;
    cJSON *root = cJSON_Parse(response);
    const char *id = str(root, "bridgeid");
    if (valid_id(id) && !strcasecmp(id, b->id)) {
        strcpy(probe.id, id);
        *b = probe;
    } else r = INVALID;
    cJSON_Delete(root);
    return r;
}

Result pair(Bridge *b, Request request)
{
    if (!valid_id(b->id) || !valid_ip(b->ip) || b->key[0]) return INVALID;
    const char *response;
    Result r = request(b, POST, "/api", "{\"devicetype\":\"hue_dot#kode_dot\"}", &response);
    if (r != OK) return r;
    cJSON *root = cJSON_Parse(response);
    const cJSON *item = cJSON_GetArrayItem(root, 0);
    const char *key = str(field(item, "success"), "username");
    if (valid_key(key)) strcpy(b->key, key);
    else r = cJSON_GetNumberValue(field(field(item, "error"), "type")) == 101
                  ? PRESS_LINK : REJECTED;
    cJSON_Delete(root);
    return r;
}

static Result resources(const Bridge *b, Request request, const char *path,
                        const char *body, cJSON **root)
{
    const char *response;
    if (!valid_bridge(b)) return UNAUTHORIZED;
    Result r = request(b, body ? PUT : GET, path, body, &response);
    if (r != OK) return r;
    *root = cJSON_Parse(response);
    const cJSON *errors = field(*root, "errors");
    if (!cJSON_IsArray(errors) || !cJSON_IsArray(field(*root, "data"))) return INVALID;
    return cJSON_GetArraySize(errors) ? REJECTED : OK;
}

static bool uuid(const char *s)
{
    if (!s || strlen(s) != 36) return false;
    for (int i = 0; i < 36; ++i) {
        bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? s[i] != '-' : !isxdigit((unsigned char)s[i])) return false;
    }
    return true;
}

// The zone/room ID describes membership. Power belongs to its grouped_light service.
static const cJSON *service(const cJSON *area, const cJSON *groups)
{
    const cJSON *ref, *group;
    cJSON_ArrayForEach(ref, field(area, "services")) {
        const char *type = str(ref, "rtype"), *rid = str(ref, "rid");
        if (!type || strcmp(type, "grouped_light") || !rid) continue;
        cJSON_ArrayForEach(group, field(groups, "data")) {
            const char *id = str(group, "id");
            if (id && !strcmp(id, rid)) return group;
        }
    }
    return NULL;
}

static int order(const void *x, const void *y)
{
    const Target *a = x, *b = y;
    if (a->kind != b->kind) return (int)a->kind - (int)b->kind;
    int cmp = strcmp(a->name, b->name);
    return cmp ? cmp : strcmp(a->rid, b->rid);
}

// CIE 1931 coordinates in hundredths and white temperatures in mirek.
static const int xy[WARM][2] = {
    {64,33}, {56,40}, {44,49}, {27,61}, {16,11}, {32,16}
};
static const int temperatures[] = {454, 285, 167};

static Preset nearest(const cJSON *lamp)
{
    const cJSON *temp = field(lamp, "color_temperature");
    double m = cJSON_GetNumberValue(field(temp, "mirek"));
    if (m > 0 && !cJSON_IsFalse(field(temp, "mirek_valid")))
        return m > 369 ? WARM : m > 226 ? NEUTRAL : COOL;
    const cJSON *point = field(field(lamp, "color"), "xy");
    double x = cJSON_GetNumberValue(field(point, "x"));
    double y = cJSON_GetNumberValue(field(point, "y"));
    Preset result = PRESETS;
    double best = 0.025;
    for (int i = 0; i < WARM; ++i) {
        double dx = x - xy[i][0] / 100.0, dy = y - xy[i][1] / 100.0;
        double d = dx*dx + dy*dy;
        if (d < best) { result = i; best = d; }
    }
    return result;
}

static void copy_name(Target *t, const char *name)
{
    size_t len = strlen(name);
    if (len >= sizeof t->name) {
        len = sizeof t->name - 1;
        while (((unsigned char)name[len] & 0xc0) == 0x80) --len;
    }
    memcpy(t->name, name, len);
    t->name[len] = '\0';
}

Result discover(const Bridge *b, Request request, Catalog *out)
{
    const char *paths[] = {API "zone", API "room", API "light"};
    cJSON *groups = NULL;
    Result r = resources(b, request, API "grouped_light", NULL, &groups);
    Catalog next = {0};
    for (int k = 0; r == OK && k < KIND_COUNT; ++k) {
        cJSON *root = NULL;
        r = resources(b, request, paths[k], NULL, &root);
        if (r == OK) {
            const cJSON *items = field(root, "data"), *item;
            int n = cJSON_GetArraySize(items);
            if (n) {
                Target *p = realloc(next.items, (next.count + n) * sizeof(Target));
                if (!p) r = NO_MEMORY;
                else next.items = p;
            }
            cJSON_ArrayForEach(item, items) {
                if (r != OK) break;
                const cJSON *lamp = k == LIGHT ? item : service(item, groups);
                const char *id = str(lamp, "id"), *name = str(field(item, "metadata"), "name");
                const cJSON *on = field(field(lamp, "on"), "on");
                if (!uuid(id) || !name || !cJSON_IsBool(on)) continue;
                Target *t = &next.items[next.count++];
                *t = (Target){.kind=k, .on=cJSON_IsTrue(on), .brightness=-1};
                strcpy(t->rid, id);
                const char *area = str(item, "id");
                if (k != LIGHT && uuid(area)) strcpy(t->area, area);
                copy_name(t, name);
                t->shade = nearest(lamp);
                t->color = cJSON_IsObject(field(lamp, "color"));
                const cJSON *temp = field(lamp, "color_temperature");
                t->white = cJSON_IsObject(temp);
                const cJSON *limits = field(temp, "mirek_schema");
                double lo = cJSON_GetNumberValue(field(limits, "mirek_minimum"));
                double hi = cJSON_GetNumberValue(field(limits, "mirek_maximum"));
                bool valid = lo >= 1 && hi >= lo && hi <= 1000;
                t->coolest = valid ? (int)lo : 153;
                t->warmest = valid ? (int)hi : 500;
                double v = cJSON_GetNumberValue(field(field(lamp, "dimming"), "brightness"));
                if (v >= 0 && v <= 100) t->brightness = (int)(v + 0.5);
            }
        }
        cJSON_Delete(root);
    }
    cJSON_Delete(groups);
    if (r == OK && !next.count) r = EMPTY;
    if (r != OK) {
        free(next.items);
        return r;
    }
    qsort(next.items, next.count, sizeof(Target), order);
    *out = next;
    return OK;
}

static Result put(const Bridge *b, Request request, const char *path, const char *body,
                  const char *rid)
{
    cJSON *root = NULL;
    Result r = resources(b, request, path, body, &root);
    if (r == OK) {
        const cJSON *ref;
        r = INVALID;
        cJSON_ArrayForEach(ref, field(root, "data")) {
            const char *id = str(ref, "rid");
            if (id && !strcmp(id, rid)) { r = OK; break; }
        }
    }
    cJSON_Delete(root);
    return r;
}

// Negative brightness means toggle. Explicit levels switch the light on.
Result change(const Bridge *b, Request request, const Target *t, int brightness)
{
    if (!uuid(t->rid) || brightness > 100 || brightness == 0 ||
        (brightness > 0 && t->brightness < 0)) return INVALID;
    char path[96], body[96];
    const char *type = t->kind == LIGHT ? "light" : "grouped_light";
    snprintf(path, sizeof path, API "%s/%s", type, t->rid);
    if (brightness < 0)
        snprintf(body, sizeof body, "{\"on\":{\"on\":%s}}", t->on ? "false" : "true");
    else
        snprintf(body, sizeof body, "{\"on\":{\"on\":true},\"dimming\":{\"brightness\":%d}}", brightness);
    return put(b, request, path, body, t->rid);
}

Result set_color(const Bridge *b, Request request, const Target *t, Preset preset)
{
    if (!uuid(t->rid) || (unsigned)preset >= PRESETS) return INVALID;
    char path[96], body[112];
    snprintf(path, sizeof path, API "%s/%s", t->kind == LIGHT ? "light" : "grouped_light", t->rid);
    if (preset < WARM) {
        if (!t->color) return INVALID;
        snprintf(body, sizeof body, "{\"on\":{\"on\":true},\"color\":{\"xy\":{\"x\":0.%02d,\"y\":0.%02d}}}",
                 xy[preset][0], xy[preset][1]);
    } else {
        if (!t->white) return INVALID;
        int m = temperatures[preset - WARM];
        if (m < t->coolest) m = t->coolest;
        if (m > t->warmest) m = t->warmest;
        snprintf(body, sizeof body, "{\"on\":{\"on\":true},\"color_temperature\":{\"mirek\":%d}}", m);
    }
    return put(b, request, path, body, t->rid);
}

Result list_scenes(const Bridge *b, Request request, const Target *area, Catalog *out)
{
    if (!uuid(area->area) || area->kind == LIGHT) return INVALID;
    cJSON *root = NULL;
    Result r = resources(b, request, API "scene", NULL, &root);
    Catalog next = {0};
    if (r == OK) {
        const cJSON *items = field(root, "data"), *item;
        int n = cJSON_GetArraySize(items);
        if (n && !(next.items = calloc(n, sizeof(Target)))) r = NO_MEMORY;
        cJSON_ArrayForEach(item, items) {
            if (r != OK) break;
            const char *owner = str(field(item, "group"), "rid");
            const char *name = str(field(item, "metadata"), "name");
            const char *id = str(item, "id");
            if (!owner || strcmp(owner, area->area) || !uuid(id) || !name || !*name) continue;
            Target *scene = &next.items[next.count++];
            strcpy(scene->rid, id);
            copy_name(scene, name);
        }
    }
    cJSON_Delete(root);
    if (r != OK) { free(next.items); return r; }
    if (next.count) qsort(next.items, next.count, sizeof(Target), order);
    *out = next;
    return OK;
}

Result recall(const Bridge *b, Request request, const Target *scene)
{
    if (!uuid(scene->rid)) return INVALID;
    char path[96];
    snprintf(path, sizeof path, API "scene/%s", scene->rid);
    return put(b, request, path, "{\"recall\":{\"action\":\"active\"}}", scene->rid);
}
