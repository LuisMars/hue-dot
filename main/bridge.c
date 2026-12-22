// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"
#include "kode.h"
#include "esp_http_client.h"
#include "nvs.h"
#include "mdns.h"
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern const char roots[] asm("_binary_hue_roots_pem_start");

// Owned by app_main. The GUI receives neither credentials nor HTTP buffers.
static Bridge bridge;
static esp_http_client_handle_t client;
static char *json;
static size_t used, capacity;
static bool overflow;

static esp_err_t receive(esp_http_client_event_t *event)
{
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0 || overflow) return ESP_OK;
    size_t need = used + (size_t)event->data_len + 1;
    if (need > capacity) {
        size_t size = capacity ? capacity : 4096;
        while (size < need) size *= 2;
        char *p = size <= 1024 * 1024 ? realloc(json, size) : NULL;
        if (!p) {
            overflow = true;
            return ESP_FAIL;
        }
        json = p;
        capacity = size;
    }
    memcpy(json + used, event->data, event->data_len);
    used += event->data_len;
    json[used] = 0;
    return ESP_OK;
}

static void close_session(void)
{
    if (client) esp_http_client_cleanup(client);
    client = NULL;
    if (json) memset(json, 0, capacity);
    free(json);
    json = NULL;
    capacity = used = 0;
}

static Result request(const Bridge *b, Method method, const char *path, const char *body,
                      const char **response)
{
    if (!valid_id(b->id)) return INVALID;
    if (!client) {
        esp_http_client_config_t config = {
            .host = b->ip, .port = 443, .path = path,
            .transport_type = HTTP_TRANSPORT_OVER_SSL,
            .cert_pem = roots, .common_name = b->id,
            .disable_auto_redirect = true, .timeout_ms = 5000,
            .event_handler = receive, .buffer_size = 4096
        };
        client = esp_http_client_init(&config);
        if (!client) return NO_MEMORY;
    }
    char url[144];
    snprintf(url, sizeof url, "https://%s%s", b->ip, path);
    esp_http_client_method_t verb = method == GET ? HTTP_METHOD_GET :
                                     method == POST ? HTTP_METHOD_POST : HTTP_METHOD_PUT;
    if (esp_http_client_set_url(client, url) != ESP_OK ||
        esp_http_client_set_method(client, verb) != ESP_OK ||
        (b->key[0] && esp_http_client_set_header(client, "hue-application-key", b->key) != ESP_OK) ||
        (body && (esp_http_client_set_header(client, "Content-Type", "application/json") != ESP_OK ||
                  esp_http_client_set_post_field(client, body, strlen(body)) != ESP_OK))) return NO_MEMORY;

    used = 0;
    overflow = false;
    esp_err_t e = esp_http_client_perform(client);
    if (overflow) return NO_MEMORY;
    if (e != ESP_OK) return UNREACHABLE;
    int code = esp_http_client_get_status_code(client);
    if (code == 401 || code == 403) return UNAUTHORIZED;
    if (code < 200 || code >= 300) return REJECTED;
    if (!used || !esp_http_client_is_complete_data_received(client)) return INVALID;
    *response = json;
    return OK;
}

static Result save(void)
{
    nvs_handle_t n;
    if (nvs_open("hue_dot", NVS_READWRITE, &n) != ESP_OK) return STORAGE;
    esp_err_t rc = nvs_set_blob(n, "bridge_v1", &bridge, sizeof bridge);
    if (rc == ESP_OK) rc = nvs_commit(n);
    nvs_close(n);
    return rc == ESP_OK ? OK : STORAGE;
}

static void load(void)
{
    nvs_handle_t n;
    if (nvs_open("hue_dot", NVS_READONLY, &n) != ESP_OK) return;
    size_t len = sizeof bridge;
    Bridge saved = {0};
    if (nvs_get_blob(n, "bridge_v1", &saved, &len) == ESP_OK && len == sizeof saved &&
        !saved.ip[15] && !saved.id[16] && !saved.key[80] && valid_bridge(&saved)) bridge = saved;
    nvs_close(n);
}

// Credentials never leave this task. Only verified IDs reach the picker.
static Bridge found[MAX_BRIDGES];
static int found_count;

static const char *service_id(const mdns_result_t *r)
{
    for (size_t i = 0; i < r->txt_count; ++i) {
        if (r->txt[i].key && !strcasecmp(r->txt[i].key, "bridgeid") &&
            valid_id(r->txt[i].value)) return r->txt[i].value;
    }
    return NULL;
}

static bool address(const mdns_result_t *r, char ip[16])
{
    esp_ip4_addr_t v4 = {0};
    for (const mdns_ip_addr_t *a = r->addr; a; a = a->next) {
        if (a->addr.type == ESP_IPADDR_TYPE_V4) {
            v4 = a->addr.u_addr.ip4;
            break;
        }
    }
    // Some responders omit the additional A record in their PTR reply.
    if (!v4.addr && (!r->hostname || mdns_query_a(r->hostname, 1000, &v4) != ESP_OK))
        return false;
    snprintf(ip, 16, IPSTR, IP2STR(&v4));
    return valid_ip(ip);
}

static Result scan(Answer *a, bool reconnect)
{
    static bool mdns_ready;
    if (!mdns_ready) mdns_ready = mdns_init() == ESP_OK;
    if (!mdns_ready) return OFFLINE;
    mdns_result_t *results = NULL;
    found_count = 0;
    esp_err_t err = mdns_query_ptr("_hue", "_tcp", 3500, MAX_BRIDGES * 2, &results);
    Result failure = err == ESP_ERR_NO_MEM ? NO_MEMORY : NOT_FOUND;
    for (mdns_result_t *r = results; r && found_count < MAX_BRIDGES; r = r->next) {
        const char *id = service_id(r);
        if (!id || r->port != 443) continue;
        bool duplicate = false;
        for (int i = 0; i < found_count; ++i)
            if (!strcasecmp(id, found[i].id)) duplicate = true;
        if (duplicate) continue;

        Bridge candidate = {0};
        strcpy(candidate.id, id);
        if (!address(r, candidate.ip)) continue;
        // Never send a saved key to a new address based on mDNS alone.
        Result status = identify(&candidate, request);
        close_session();
        if (status != OK) {
            failure = status;
            continue;
        }
        if (reconnect && !strcasecmp(candidate.id, bridge.id)) {
            mdns_query_results_free(results);
            strcpy(bridge.ip, candidate.ip);
            status = discover(&bridge, request, &a->catalog);
            if (status == OK && save() != OK) {
                free(a->catalog.items);
                a->catalog = (Catalog){0};
                return STORAGE;
            }
            return status;
        }
        found[found_count++] = candidate;
    }
    mdns_query_results_free(results);
    if (!found_count) return failure;
    a->count = found_count;
    for (int i = 0; i < found_count; ++i) strcpy(a->ids[i], found[i].id);
    return OK;
}

// Store IDs independently of credentials so firmware upgrades preserve pairing.
static Result favorites(Catalog *catalog, const Target *toggle)
{
    char ids[32][37] = {0};
    nvs_handle_t n;
    if (nvs_open("hue_dot", NVS_READWRITE, &n) != ESP_OK) return STORAGE;
    char key[16];
    snprintf(key, sizeof key, "fav%.12s", bridge.id + 4);
    size_t size = sizeof ids;
    esp_err_t rc = nvs_get_blob(n, key, ids, &size);
    if (rc == ESP_ERR_NVS_NOT_FOUND) size = 0;
    else if (rc != ESP_OK || size % sizeof ids[0]) {
        nvs_close(n);
        return STORAGE;
    }
    int count = size / sizeof ids[0];
    if (toggle) {
        int i = 0;
        while (i < count && strncmp(ids[i], toggle->rid, sizeof ids[i])) ++i;
        if (i < count) {
            --count;
            if (i != count) memcpy(ids[i], ids[count], sizeof ids[i]);
        } else if (count < 32) strcpy(ids[count++], toggle->rid);
        else { nvs_close(n); return FAVORITES_FULL; }
        rc = count ? nvs_set_blob(n, key, ids, count * sizeof ids[0]) : nvs_erase_key(n, key);
        if (rc == ESP_OK) rc = nvs_commit(n);
    } else {
        for (int i = 0; i < catalog->count; ++i)
            for (int j = 0; j < count; ++j)
                if (!strncmp(ids[j], catalog->items[i].rid, sizeof ids[j]))
                    catalog->items[i].favorite = true;
        rc = ESP_OK;
    }
    nvs_close(n);
    return rc == ESP_OK ? OK : STORAGE;
}

// Keep the first-use notice local. The Dot makes no network requests until
// the user continues. The version lets future notices be shown once again.
static bool notice_seen(void)
{
    nvs_handle_t n;
    if (nvs_open("hue_dot", NVS_READONLY, &n) != ESP_OK) return false;
    uint8_t version = 0;
    esp_err_t rc = nvs_get_u8(n, "notice", &version);
    nvs_close(n);
    return rc == ESP_OK && version == 1;
}

static Result local_settings(Action action)
{
    nvs_handle_t n;
    if (nvs_open("hue_dot", NVS_READWRITE, &n) != ESP_OK) return STORAGE;
    // This namespace contains only this app's pairing, favourites and notice.
    esp_err_t rc = action == FORGET ? nvs_erase_all(n) : nvs_set_u8(n, "notice", 1);
    if (rc == ESP_OK) rc = nvs_commit(n);
    nvs_close(n);
    if (rc != ESP_OK) return STORAGE;
    if (action == FORGET) {
        bridge = (Bridge){0};
        found_count = 0;
    }
    return OK;
}

static Result execute(Job job, Answer *a)
{
    if (job.action == FAVORITE) return favorites(NULL, &job.target);
    if (job.action == FORGET || job.action == ACKNOWLEDGE) return local_settings(job.action);
    if (job.action == LOAD) {
        if (!notice_seen()) {
            a->notice = true;
            return OK;
        }
        load();
    }
    if (!kode_wifi_is_connected() && !kode_wifi_connect(NULL, NULL)) return OFFLINE;
    if (time(NULL) < 1704067200) return CLOCK_UNSET;

    if (job.action == SCAN || (job.action == LOAD && !bridge.key[0]))
        return scan(a, false);
    if (job.action == LINK) {
        if (job.choice < 0 || job.choice >= found_count) return INVALID;
        Bridge candidate = found[job.choice];
        Result r = pair(&candidate, request);
        close_session();
        if (r != OK) return r;
        bridge = candidate;
        if (save() != OK) return STORAGE;
    }
    if (job.action == COLOR) return set_color(&bridge, request, &job.target, job.tone);
    if (job.action == SCENES) return list_scenes(&bridge, request, &job.target, &a->catalog);
    if (job.action == RECALL) return control_scene(&bridge, request, &job.target, job.command, job.speed);
    if (job.action == WRITE)
        return change(&bridge, request, &job.target, job.brightness);

    Result r = discover(&bridge, request, &a->catalog);
    if (r == UNREACHABLE && job.action != LINK) {
        close_session();
        return scan(a, true);
    }
    return r;
}

Answer process(Job job)
{
    Answer a = {0};
    a.result = execute(job, &a);
    close_session();
    if (a.result == OK && a.catalog.count && job.action != SCENES)
        favorites(&a.catalog, NULL);
    a.paired = valid_bridge(&bridge);
    return a;
}
