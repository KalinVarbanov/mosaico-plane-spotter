// SPDX-License-Identifier: Apache-2.0
/* PC stand-in for the device feed (PS_SIM_FEED=live): a worker thread fetches
 * adsb.lol and adsbdb with the system curl and hands results to the
 * controller through the same ps_platform_t hooks the device uses. The
 * observer stays at PS_SIM_LAT/PS_SIM_LON: no positioning service is asked.
 * Windows only, like the simulator backend. */
#include "pc_live.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "app_codec.h"

#define BODY_MAX (768 * 1024)       /* ~300 aircraft within 250 NM is ~250 KB */
#define OFFLINE_MS 15000            /* no batch for this long: OFFLINE */
#define STEP_MS 450                 /* pace of the locating screen steps */

static struct {
    CRITICAL_SECTION lock;
    HANDLE thread;
    volatile LONG stop;
    /* Shared, under lock. */
    ps_status_t status;
    bool status_new;
    ps_location_t loc;
    bool loc_new;
    traffic_report_t batch[TRAFFIC_MAX];
    int batch_n;
    DWORD batch_tick;
    bool batch_new;
    float lat, lon, range_nm;
    bool area_set;
    codec_sources_t sources;
    DWORD last_ok;
    char route_req[9];
    char route_cs[9];
    traffic_route_t route;
    bool route_new;
    bool relocate;
    /* Worker only. */
    char body[BODY_MAX];
    traffic_report_t decoded[TRAFFIC_MAX];
} pc;

static void set_step(int step, ps_step_state_t state, const char *text)
{
    EnterCriticalSection(&pc.lock);
    pc.status.steps[step].state = state;
    snprintf(pc.status.steps[step].text, sizeof(pc.status.steps[step].text), "%s", text);
    pc.status_new = true;
    LeaveCriticalSection(&pc.lock);
}

static void set_feed(ps_feed_state_t feed, int locating)
{
    EnterCriticalSection(&pc.lock);
    if (pc.status.feed != feed || (locating >= 0 && pc.status.locating != (locating != 0))) {
        pc.status.feed = feed;
        if (locating >= 0) {
            pc.status.locating = locating != 0;
        }
        pc.status_new = true;
    }
    LeaveCriticalSection(&pc.lock);
}

/* Run curl; the body goes to pc.body and the -w trailer gives the HTTP status
 * and Retry-After. Returns the body length, or -1 without a reply. */
static long fetch(const char *url, int *status, unsigned *retry_after)
{
    char cmd[512];
    *status = 0;
    *retry_after = 0;
    snprintf(cmd, sizeof(cmd),
             "curl -s --compressed -m 8 -A \"PlaneSpotter-sim/1\" -w \"\\n@@%%{http_code} %%header{retry-after}\" \"%s\"",
             url);
    FILE *f = _popen(cmd, "rb");
    if (!f) {
        return -1;
    }
    size_t n = 0, r;
    while (n + 1 < sizeof(pc.body) && (r = fread(pc.body + n, 1, sizeof(pc.body) - 1 - n, f)) > 0) {
        n += r;
    }
    (void)_pclose(f);
    pc.body[n] = '\0';
    char *trailer = NULL;
    for (char *t = strstr(pc.body, "\n@@"); t; t = strstr(t + 1, "\n@@")) {
        trailer = t;    /* the last one is curl's */
    }
    if (!trailer) {
        return -1;
    }
    *trailer = '\0';
    if (sscanf(trailer + 3, "%d %u", status, retry_after) < 1 || *status == 0) {
        return -1;
    }
    return (long)(trailer - pc.body);
}

static void locate_sequence(void)
{
    EnterCriticalSection(&pc.lock);
    memset(pc.status.steps, 0, sizeof(pc.status.steps));
    pc.status.locating = true;
    pc.status.feed = PS_FEED_CONNECTING;
    pc.status_new = true;
    LeaveCriticalSection(&pc.lock);
    const char *texts[] = {"PC network", "PC", "PS_SIM_LAT", "not needed"};
    const ps_step_state_t states[] = {PS_STEP_OK, PS_STEP_SKIPPED, PS_STEP_SKIPPED, PS_STEP_SKIPPED};
    for (int i = 0; i < 4 && !pc.stop; ++i) {
        set_step(i, PS_STEP_ACTIVE, "");
        Sleep(STEP_MS);
        set_step(i, states[i], texts[i]);
    }
    EnterCriticalSection(&pc.lock);
    pc.loc_new = true;
    pc.status.steps[PS_STEP_FEED].state = PS_STEP_ACTIVE;
    pc.status_new = true;
    LeaveCriticalSection(&pc.lock);
}

/* One poll; returns the time to wait before the next one. */
static DWORD poll_traffic(bool *first)
{
    float lat, lon, range;
    EnterCriticalSection(&pc.lock);
    const bool area = pc.area_set;
    lat = pc.lat;
    lon = pc.lon;
    range = pc.range_nm;
    LeaveCriticalSection(&pc.lock);
    if (!area) {
        return 100;
    }
    uint32_t wait = 0;
    const int src = codec_source_pick(&pc.sources, GetTickCount(), &wait);
    bool ok = false;
    size_t n = 0;
    if (src >= 0) {
        char url[160];
        codec_source_url((codec_src_t)src, lat, lon, range, url, sizeof(url));
        const DWORD t0 = GetTickCount();
        int status;
        unsigned retry;
        const long len = fetch(url, &status, &retry);
        size_t total = 0;
        if (status == 200 && len > 0) {
            n = codec_adsb_decode(pc.body, (size_t)len, pc.decoded, TRAFFIC_MAX, &total);
            ok = n > 0 || strstr(pc.body, "\"ac\"") != NULL;
        }
        codec_source_result(&pc.sources, (codec_src_t)src, ok ? 200 : (status == 200 ? 502 : status), retry,
                            GetTickCount());
        fprintf(stderr, "pc_live: %s HTTP %d%s, %ld bytes, %u/%u aircraft, %lu ms\n",
                codec_source_name((codec_src_t)src), status, ok ? "" : " FAILED", len, (unsigned)n,
                (unsigned)total, (unsigned long)(GetTickCount() - t0));
    }
    if (ok) {
        EnterCriticalSection(&pc.lock);
        memcpy(pc.batch, pc.decoded, n * sizeof(pc.decoded[0]));
        pc.batch_n = (int)n;
        pc.batch_tick = GetTickCount();
        pc.batch_new = true;
        pc.last_ok = GetTickCount();
        LeaveCriticalSection(&pc.lock);
    }
    const bool live = pc.last_ok && GetTickCount() - pc.last_ok < OFFLINE_MS;
    if (*first && (ok || src < 0 || !live)) {
        char text[PS_STEP_TEXT_LEN];
        snprintf(text, sizeof(text), ok ? "%u aircraft" : "no answer", (unsigned)n);
        set_step(PS_STEP_FEED, ok ? PS_STEP_OK : PS_STEP_FAILED, text);
        Sleep(600);     /* let the result be read */
        *first = false;
        set_feed(ok ? PS_FEED_LIVE : PS_FEED_OFFLINE, 0);
    } else if (!*first) {
        set_feed(live ? PS_FEED_LIVE : PS_FEED_OFFLINE, -1);
    }
    if (src < 0) {
        return wait < 100 ? 100 : wait;
    }
    return ok ? CODEC_POLL_MS : 1000;   /* failed: the other source right away (after 1 s) */
}

static void poll_route(void)
{
    char cs[9];
    EnterCriticalSection(&pc.lock);
    memcpy(cs, pc.route_req, sizeof(cs));
    pc.route_req[0] = '\0';
    LeaveCriticalSection(&pc.lock);
    if (!cs[0]) {
        return;
    }
    char url[96];
    snprintf(url, sizeof(url), "https://api.adsbdb.com/v0/callsign/%s", cs);
    int status;
    unsigned retry;
    const long len = fetch(url, &status, &retry);
    traffic_route_t route = {0};
    /* adsbdb answers 404 with {"response":"unknown callsign"}. */
    const codec_route_result_t res = len > 0 ? codec_adsbdb_route(pc.body, (size_t)len, &route) : CODEC_ROUTE_BAD;
    fprintf(stderr, "pc_live: route %s -> %s %s\n", cs, res == CODEC_ROUTE_OK ? route.from : "-",
            res == CODEC_ROUTE_OK ? route.to : (res == CODEC_ROUTE_UNKNOWN ? "unknown" : "bad"));
    EnterCriticalSection(&pc.lock);
    memcpy(pc.route_cs, cs, sizeof(cs));
    pc.route = route;
    pc.route.valid = res == CODEC_ROUTE_OK;
    pc.route_new = true;
    LeaveCriticalSection(&pc.lock);
}

static DWORD WINAPI worker(LPVOID arg)
{
    (void)arg;
    bool first = true;
    locate_sequence();
    DWORD next = 0;
    while (!pc.stop) {
        EnterCriticalSection(&pc.lock);
        const bool relocate = pc.relocate;
        pc.relocate = false;
        LeaveCriticalSection(&pc.lock);
        if (relocate) {
            locate_sequence();
            first = true;
            next = 0;
        }
        if ((LONG)(GetTickCount() - next) >= 0) {
            next = GetTickCount() + poll_traffic(&first);
        }
        poll_route();
        Sleep(100);
    }
    return 0;
}

/* ---------- hooks (UI thread) ----------------------------------------------- */

static bool take_status(void *ctx, ps_status_t *out)
{
    (void)ctx;
    EnterCriticalSection(&pc.lock);
    const bool fresh = pc.status_new;
    if (fresh) {
        *out = pc.status;
        pc.status_new = false;
    }
    LeaveCriticalSection(&pc.lock);
    return fresh;
}

static bool take_location(void *ctx, ps_location_t *out)
{
    (void)ctx;
    EnterCriticalSection(&pc.lock);
    const bool fresh = pc.loc_new;
    if (fresh) {
        *out = pc.loc;
        pc.loc_new = false;
    }
    LeaveCriticalSection(&pc.lock);
    return fresh;
}

static int take_reports(void *ctx, traffic_report_t *out, size_t max)
{
    (void)ctx;
    int n = -1;
    EnterCriticalSection(&pc.lock);
    if (pc.batch_new) {
        n = pc.batch_n < (int)max ? pc.batch_n : (int)max;
        const float lag = (float)(GetTickCount() - pc.batch_tick) / 1000.0f;
        for (int i = 0; i < n; ++i) {
            out[i] = pc.batch[i];
            out[i].age_s += lag;
        }
        pc.batch_new = false;
    }
    LeaveCriticalSection(&pc.lock);
    return n;
}

static void set_area(void *ctx, float lat, float lon, float range_nm)
{
    (void)ctx;
    EnterCriticalSection(&pc.lock);
    pc.lat = lat;
    pc.lon = lon;
    pc.range_nm = range_nm;
    pc.area_set = true;
    LeaveCriticalSection(&pc.lock);
}

static void request_route(void *ctx, const char *callsign)
{
    (void)ctx;
    EnterCriticalSection(&pc.lock);
    snprintf(pc.route_req, sizeof(pc.route_req), "%s", callsign);
    LeaveCriticalSection(&pc.lock);
}

static bool take_route(void *ctx, char *callsign, size_t cap, traffic_route_t *route)
{
    (void)ctx;
    EnterCriticalSection(&pc.lock);
    const bool fresh = pc.route_new;
    if (fresh) {
        snprintf(callsign, cap, "%s", pc.route_cs);
        *route = pc.route;
        pc.route_new = false;
    }
    LeaveCriticalSection(&pc.lock);
    return fresh;
}

static void relocate(void *ctx)
{
    (void)ctx;
    EnterCriticalSection(&pc.lock);
    pc.relocate = true;
    LeaveCriticalSection(&pc.lock);
}

const ps_platform_t *pc_live_start(const ps_location_t *loc)
{
    static const ps_platform_t hooks = {
        .take_status = take_status, .take_location = take_location, .take_reports = take_reports,
        .set_area = set_area, .request_route = request_route, .take_route = take_route, .relocate = relocate,
    };
    InitializeCriticalSection(&pc.lock);
    pc.loc = *loc;
    pc.thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    return pc.thread ? &hooks : NULL;
}

void pc_live_stop(void)
{
    if (pc.thread) {
        InterlockedExchange(&pc.stop, 1);
        WaitForSingleObject(pc.thread, 10000);
        CloseHandle(pc.thread);
        pc.thread = NULL;
        DeleteCriticalSection(&pc.lock);
    }
}
