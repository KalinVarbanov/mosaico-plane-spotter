// SPDX-License-Identifier: Apache-2.0
#include "app_plane_spotter.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_geo.h"
#include "app_wmm.h"
#include "app_traffic.h"
#include "traffic_sim.h"
/* Canvas APIs take the raw bind id (GSP_RADAR_BIND_RADAR). */
#define GSP_BUNDLE_ENABLE_RAW_IDS 1
#include "bundle_gsp.h"
#include "ps_radar.h"

/* Range steps of the - / + pill (NM), as in the confirmed mockup. */
static const float RANGE_STEPS[] = {2, 5, 10, 25, 50, 100, 150, 250};
#define RANGE_STEP_COUNT (sizeof(RANGE_STEPS) / sizeof(RANGE_STEPS[0]))
#define RADAR_CENTER_Y 240.0f
#define RADAR_CENTER_Y_SHEET 160.0f /* scope moves up while the sheet is open */
#define SHEET_TOP 280               /* = sheet y in tools/gen_scene.py */
#define TAP_SLOP_PX 12              /* movement still counted as a tap */
#define TAP_RADIUS_PX 30            /* nearest aircraft within this distance */
#define SHEET_DISMISS_PX 50         /* downward drag on the sheet that closes it */
#define DETAILS_OPEN_PX 40          /* upward drag on the sheet that opens details */
#define DETAILS_DISMISS_PX 90       /* downward drag on the details page that closes it */
#define LIST_SWIPE_PX 80            /* leftward swipe on the radar that opens the list */
#define LIST_REFRESH_MS 2000        /* nearby list re-sort while open */
#define MIN_ALT_STEP_FT 1000
#define MIN_ALT_MAX_FT 35000
#define VERSION_LEN 24
#define SHEET_TEXT_LEN 64
#define FLUSH_TIMEOUT_MS 250
#define FRAME_MS 100                /* scene rebuild + repaint period */
#define FEED_PERIOD_MS 2000         /* simulated feed poll, like adsb.lol */
#define EXPIRE_MS 60000             /* drop aircraft without reports */
#define LABEL_MAX_AIRCRAFT 40       /* above this, only selected/emergency get labels */
#define SHORT_TRAIL 6               /* trail points for unselected aircraft */
#define OFFSCREEN_MARGIN 30.0f
#define AIRPORT_LABEL_MAX_RANGE 150.0f
#define RUNWAY_HALF_NM 0.97f        /* ~3.6 km runway */
#define ROTATE_STEP_DEG 2.0f        /* rebake the rotated map only past this change */
#define TOAST_MS 5000
#define ALERT_PERIOD_MS 1000
#define ALERT_REARM_FACTOR 1.5f     /* alert again only after leaving 1.5x the distance */
#define ALERT_MAX 32                /* aircraft remembered as already alerted */
#define DEFAULT_ALERT_NM 5

static const uint8_t ALERT_STEPS[] = {0, 2, 5, 10};
#define ALERT_STEP_COUNT (sizeof(ALERT_STEPS) / sizeof(ALERT_STEPS[0]))

/* Screen areas covered by the HUD; datablocks avoid them. */
typedef struct {
    int16_t x, y, w, h;
} box_t;
static const box_t HUD_BOXES[] = {
    {150, 14, 180, 52}, {30, 18, 86, 32}, {340, 18, 110, 32}, {30, 420, 150, 34}, /* location */
    {222, 222, 36, 36}, /* home marker and the home airport label */
    {142, 402, 196, 64}, /* bottom bar */
};
#define HUD_BOX_LOCATION 3          /* covered by the sheet while it is open */
#define HUD_BOX_HOME 4              /* moves with the scope centre */
#define HUD_BOX_BAR 5               /* hidden with the sheet open */
static const box_t RANGE_PILL = {150, 14, 180, 52};
static const box_t SHEET_BOX = {0, SHEET_TOP - 8, 480, 480 - SHEET_TOP + 8};
static const box_t SHEET_BUTTONS = {356, SHEET_TOP + 18, 92, 40};   /* ‹ › */
#define HUD_BOX_COUNT (sizeof(HUD_BOXES) / sizeof(HUD_BOXES[0]))
static const box_t HDG_BOX = {100, 62, 280, 22};      /* = hdg label in tools/gen_scene.py */
static const box_t TOAST_BOX = {50, 90, 380, 44};     /* = toast group */
#define LABEL_BOX_MAX (PS_SCENE_MAX + HUD_BOX_COUNT + 3)

/* Text fields of the sheet, cached so setters run only on change. */
enum {
    F_CALLSIGN, F_TYPE, F_SQUAWK, F_SUB, F_FROM, F_FROM_NAME, F_TO, F_TO_NAME,
    F_ALT, F_GS, F_VS, F_DIST,
    /* Details page. */
    F_D_CALLSIGN, F_D_TYPE, F_D_AIR, F_D_FROM, F_D_FROM_NAME, F_D_TO, F_D_TO_NAME, F_D_FLOWN, F_D_LEFT,
    F_L_CLOCK, F_L_ELEV, F_L_CPA,
    F_D_ALT, F_D_GS, F_D_VS, F_D_TRK, F_D_DIST, F_D_BRG, F_D_SQUAWK, F_D_REG, F_D_FOOT,
    SHEET_TEXT_FIELDS
};

typedef enum { PAGE_NONE, PAGE_LIST, PAGE_SETTINGS } page_t;

/* Single owner: every field is touched only on the GSP render task. */
struct app_plane_spotter {
    esp_gsp_handle_t ui;
    unsigned range_index;
    geo_origin_t home;
    ps_location_t loc;
    bool have_location;
    ps_radar_view_t view;
    ps_radar_t *radar;
    void *timer;
    uint32_t now_ms;            /* controller clock, advanced by the frame timer */
    uint32_t next_feed_ms;
    traffic_t traffic;
    traffic_sim_t sim;
    bool demo_traffic;
    /* Live data platform (device feed); polled by the frame timer. */
    ps_platform_t platform;
    bool has_platform;
    ps_status_t status;
    bool locate_shown;          /* locating screen visible: the radar ignores input */
    char step_text[PS_STEP_COUNT][PS_STEP_TEXT_LEN + 8];
    char feed_text[16];
    char route_asked[sizeof(((traffic_report_t *)0)->callsign)];
    traffic_report_t feed_buf[TRAFFIC_MAX];
    ps_scene_t scene;           /* overlay draw list; read by the canvas callback */
    const traffic_ac_t *sorted[TRAFFIC_MAX];
    box_t boxes[LABEL_BOX_MAX];
    ps_map_airport_t airports[PS_AIRPORT_MAX];
    uint32_t item_icao[PS_SCENE_MAX]; /* ICAO of each scene item, for hit-testing */
    size_t sorted_count;
    unsigned last_count;
    /* Selection and sheet. */
    uint32_t sel_icao;          /* 0 = nothing selected */
    bool sheet_open;
    bool sheet_has_route;
    bool sheet_squawk;
    int32_t sheet_progress;
    char sheet_text[SHEET_TEXT_FIELDS][SHEET_TEXT_LEN];
    /* Details page. */
    bool details_open;
    bool det_has_route;
    int32_t det_progress;
    float facing_deg;           /* direction the user faces (true): heading in compass mode, else north */
    ps_dial_t dial;             /* read by the dial draw callback */
    /* Settings, list and settings pages. */
    app_plane_spotter_settings_t settings;
    app_plane_spotter_settings_cb_t settings_changed;
    void *settings_ctx;
    char version[VERSION_LEN];
    page_t page;
    esp_gsp_list_t nearby;
    uint32_t list_icao[TRAFFIC_MAX];    /* list snapshot: item index -> ICAO */
    uint32_t list_total;
    uint32_t next_list_ms;
    /* Board sensors: compass, motor, AI button. */
    ps_sensors_t sensors;
    bool has_sensors;
    ps_heading_t heading;
    bool have_heading;
    float declination_deg;      /* true = magnetic + declination at the observer (WMM2025) */
    bool have_declination;      /* false until a location is known: headings stay magnetic */
    char hdg_text[32];
    char look_ref[40];
    /* Overhead alert and its toast. */
    uint32_t alerted[ALERT_MAX];
    unsigned alerted_count;
    uint32_t next_alert_ms;
    bool toast_shown;
    uint32_t toast_until_ms;
    uint32_t toast_icao;
    /* Pointer tracking for taps and the sheet drag. */
    bool touch_down;
    int32_t down_x, down_y, last_x, last_y;
    esp_gsp_err_t last_error;
};

static void remember(struct app_plane_spotter *s, esp_gsp_err_t err)
{
    if (err != ESP_GSP_OK) {
        s->last_error = err;
    }
}

static void draw_radar(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
    const struct app_plane_spotter *s = ctx;
    ps_radar_render(s->radar, &s->scene, surface);
}

static void draw_dial(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
    const struct app_plane_spotter *s = ctx;
    ps_radar_dial_render(s->radar, &s->dial, surface);
}

/* ---------- projection ---------------------------------------------------- */

static void to_screen(const struct app_plane_spotter *s, float lat, float lon, float *x, float *y)
{
    float e, n;
    geo_enu_nm(&s->home, lat, lon, &e, &n);
    const float k = PS_RADAR_RING_PX / s->view.range_nm, h = s->view.rotation_deg * 0.017453292f;
    const float c = cosf(h), sn = sinf(h);
    *x = PS_RADAR_SIZE / 2.0f + k * (e * c - n * sn);
    *y = s->view.center_y - k * (n * c + e * sn);
}

static void bake(struct app_plane_spotter *s)
{
    unsigned n_all, n = 0;
    const traffic_airport_t *aps = traffic_airports(&n_all);
    const float k = PS_RADAR_RING_PX / s->view.range_nm, h = s->view.rotation_deg * 0.017453292f;
    for (unsigned i = 0; i < n_all && n < PS_AIRPORT_MAX && s->have_location; ++i) {
        if (aps[i].rwy_deg == 0.0f) {
            continue;   /* route endpoints only */
        }
        ps_map_airport_t *m = &s->airports[n];
        to_screen(s, aps[i].lat, aps[i].lon, &m->x, &m->y);
        if (m->x < -40 || m->x > PS_RADAR_SIZE + 40 || m->y < -40 || m->y > PS_RADAR_SIZE + 40) {
            continue;
        }
        const float a = aps[i].rwy_deg * 0.017453292f - h, half = fmaxf(2.5f, RUNWAY_HALF_NM * k);
        m->rwy_dx = sinf(a) * half;
        m->rwy_dy = -cosf(a) * half;
        snprintf(m->icao, sizeof(m->icao), "%s", aps[i].icao);
        m->label = s->view.range_nm <= AIRPORT_LABEL_MAX_RANGE;
        ++n;
    }
    ps_radar_bake(s->radar, &s->view, s->airports, n);
}

/* ---------- scene --------------------------------------------------------- */

static bool overlaps(const box_t *a, const box_t *b)
{
    return a->x < b->x + b->w && a->x + a->w > b->x && a->y < b->y + b->h && a->y + a->h > b->y;
}

static void format_datablock(const traffic_report_t *r, char *line2, size_t cap)
{
    const char trend = r->vs_fpm > 300.0f ? '\x18' : (r->vs_fpm < -300.0f ? '\x19' : ' ');
    const unsigned gs10 = (unsigned)(r->gs_kt / 10.0f + 0.5f);
    if (r->on_ground) {
        snprintf(line2, cap, "GND %u", gs10);
    } else {
        snprintf(line2, cap, "%03u%c%u", (unsigned)(r->alt_ft / 100.0f + 0.5f), trend, gs10);
    }
}

static void build_scene(struct app_plane_spotter *s)
{
    ps_scene_t *sc = &s->scene;
    sc->count = 0;
    sc->phase_ms = s->now_ms;
    if (!s->have_location) {
        return;
    }
    size_t n = traffic_by_distance(&s->traffic, &s->home, s->sorted, TRAFFIC_MAX);
    /* Settings filters, in place; the selected aircraft always stays. */
    size_t kept = 0;
    for (size_t i = 0; i < n; ++i) {
        const traffic_report_t *r = &s->sorted[i]->r;
        const bool show = r->icao == s->sel_icao || traffic_is_emergency(r) ||
                          (r->on_ground ? !s->settings.hide_ground : r->alt_ft >= (float)s->settings.min_alt_ft);
        if (show) {
            s->sorted[kept++] = s->sorted[i];
        }
    }
    n = kept;
    const bool labels = s->settings.labels == PS_LABELS_ALL && n <= LABEL_MAX_AIRCRAFT;
    unsigned nboxes = 0, in_range = 0;
    for (unsigned i = 0; i < HUD_BOX_COUNT; ++i) {
        if ((i == HUD_BOX_LOCATION || i == HUD_BOX_BAR) && s->sheet_open) {
            continue;
        }
        box_t b = HUD_BOXES[i];
        if (i == HUD_BOX_HOME) {
            b.y = (int16_t)(s->view.center_y - b.h / 2);
        }
        s->boxes[nboxes++] = b;
    }
    if (s->sheet_open) {
        s->boxes[nboxes++] = SHEET_BOX;
    }
    if (s->hdg_text[0]) {
        s->boxes[nboxes++] = HDG_BOX;
    }
    if (s->toast_shown) {
        s->boxes[nboxes++] = TOAST_BOX;
    }
    s->sorted_count = n;
    for (size_t i = 0; i < n && sc->count < PS_SCENE_MAX; ++i) {
        const traffic_ac_t *a = s->sorted[i];
        float d;
        geo_dist_brg(&s->home, a->r.lat_deg, a->r.lon_deg, &d, NULL);
        in_range += d <= s->view.range_nm;
        ps_item_t *it = &sc->items[sc->count];
        to_screen(s, a->r.lat_deg, a->r.lon_deg, &it->x, &it->y);
        if (it->x < -OFFSCREEN_MARGIN || it->x > PS_RADAR_SIZE + OFFSCREEN_MARGIN ||
            it->y < -OFFSCREEN_MARGIN || it->y > PS_RADAR_SIZE + OFFSCREEN_MARGIN) {
            continue;
        }
        it->heading_deg = geo_wrap360(a->r.trk_deg - s->view.rotation_deg);
        it->color = geo_alt_color(a->r.alt_ft, a->r.on_ground);
        const bool selected = a->r.icao == s->sel_icao;
        it->flags = (traffic_is_emergency(&a->r) ? PS_ITEM_EMERGENCY : 0) |
                    (a->r.rotorcraft ? PS_ITEM_ROTOR : 0) | (a->r.on_ground ? PS_ITEM_GROUND : 0) |
                    (selected ? PS_ITEM_SELECTED : 0);
        s->item_icao[sc->count] = a->r.icao;
        /* Trail: the whole trail when selected, else the last SHORT_TRAIL
         * samples; then the live position. */
        const unsigned limit = selected ? PS_TRAIL_MAX - 1 : SHORT_TRAIL;
        const unsigned keep = a->trail_count < limit ? a->trail_count : limit;
        it->trail_count = 0;
        for (unsigned k = a->trail_count - keep; k < a->trail_count; ++k) {
            const unsigned idx = (a->trail_head + k) % TRAFFIC_TRAIL_LEN;
            to_screen(s, a->trail[idx][0], a->trail[idx][1],
                      &it->trail[it->trail_count][0], &it->trail[it->trail_count][1]);
            ++it->trail_count;
        }
        if (it->trail_count < PS_TRAIL_MAX) {
            it->trail[it->trail_count][0] = it->x;
            it->trail[it->trail_count][1] = it->y;
            ++it->trail_count;
        }
        /* Datablock: callsign / FL-trend-GS10, first free quadrant. */
        snprintf(it->line1, sizeof(it->line1), "%s", a->r.callsign[0] ? a->r.callsign : a->r.reg);
        format_datablock(&a->r, it->line2, sizeof(it->line2));
        const bool want_label = (it->flags & PS_ITEM_EMERGENCY) || labels ||
                                (selected && s->settings.labels != PS_LABELS_OFF);
        if (want_label) {
            const int w = ps_radar_text_width(strlen(it->line1) > strlen(it->line2) ? it->line1 : it->line2);
            const int h = 2 * PS_LABEL_LINE_H + 2;
            const int cand[4][2] = {{12, -24}, {12, 8}, {-12 - w, -24}, {-12 - w, 8}};
            for (unsigned c = 0; c < 4; ++c) {
                const box_t b = {(int16_t)(it->x + cand[c][0]), (int16_t)(it->y + cand[c][1]), (int16_t)w, (int16_t)h};
                bool free_spot = b.x >= 4 && b.x + b.w <= PS_RADAR_SIZE - 4 && b.y >= 4 && b.y + b.h <= PS_RADAR_SIZE - 4;
                for (unsigned k = 0; k < nboxes && free_spot; ++k) {
                    free_spot = !overlaps(&b, &s->boxes[k]);
                }
                if (free_spot) {
                    it->flags |= PS_ITEM_LABEL;
                    it->label_x = b.x;
                    it->label_y = b.y;
                    s->boxes[nboxes++] = b;
                    break;
                }
            }
        }
        ++sc->count;
    }
    if (in_range != s->last_count) {
        char text[8];
        snprintf(text, sizeof(text), "%u", in_range);
        remember(s, gsp_radar_count_set_text(s->ui, text));
        s->last_count = in_range;
    }
}

/* ---------- frame timer --------------------------------------------------- */

static void sheet_update(struct app_plane_spotter *s, const traffic_ac_t *a);
static void details_update(struct app_plane_spotter *s, const traffic_ac_t *a);
static void sheet_fill(struct app_plane_spotter *s, const traffic_ac_t *a);
static void details_fill(struct app_plane_spotter *s, const traffic_ac_t *a);
static void select_aircraft(struct app_plane_spotter *s, uint32_t icao);
static void list_snapshot(struct app_plane_spotter *s);

static void apply_location(struct app_plane_spotter *s, const ps_location_t *loc);
static void poll_platform(struct app_plane_spotter *s);
static void show_feed(struct app_plane_spotter *s);
static void poll_sensors(struct app_plane_spotter *s);
static void update_orientation(struct app_plane_spotter *s);
static void check_alerts(struct app_plane_spotter *s);
static void show_toast(struct app_plane_spotter *s, bool show);

static void frame_tick(esp_gsp_handle_t ui, void *ctx)
{
    struct app_plane_spotter *s = ctx;
    const float dt = FRAME_MS / 1000.0f;
    s->now_ms += FRAME_MS;
    if (s->has_platform) {
        poll_platform(s);
    }
    if (s->has_sensors) {
        poll_sensors(s);
    }
    update_orientation(s);
    if (s->demo_traffic && s->have_location) {
        traffic_sim_step(&s->sim, dt);
        if ((int32_t)(s->now_ms - s->next_feed_ms) >= 0) {
            traffic_sim_emit(&s->sim, &s->traffic, s->now_ms);
            s->next_feed_ms = s->now_ms + FEED_PERIOD_MS;
        }
    }
    traffic_advance(&s->traffic, dt);
    traffic_expire(&s->traffic, s->now_ms, EXPIRE_MS);
    if (s->sel_icao) {
        const traffic_ac_t *sel = traffic_find(&s->traffic, s->sel_icao);
        if (sel) {
            /* Refill the identity too: type, registration or callsign can
             * arrive after the aircraft was selected (texts are cached, so
             * unchanged fields cost nothing). */
            sheet_fill(s, sel);
            if (s->details_open) {
                details_fill(s, sel);
            }
        } else {
            select_aircraft(s, 0);  /* expired or out of the table */
        }
    }
    build_scene(s);
    remember(s, esp_gsp_canvas_invalidate(ui, GSP_RADAR_BIND_RADAR));
    if (s->page == PAGE_LIST && (int32_t)(s->now_ms - s->next_list_ms) >= 0) {
        list_snapshot(s);
    }
    if ((int32_t)(s->now_ms - s->next_alert_ms) >= 0) {
        s->next_alert_ms = s->now_ms + ALERT_PERIOD_MS;
        check_alerts(s);
    }
    if (s->toast_shown && (int32_t)(s->now_ms - s->toast_until_ms) >= 0) {
        show_toast(s, false);
    }
}

/* ---------- controls ------------------------------------------------------ */

static void notify_settings(struct app_plane_spotter *s)
{
    if (s->settings_changed) {
        s->settings_changed(&s->settings, s->settings_ctx);
    }
}

static void show_range(struct app_plane_spotter *s)
{
    char text[12];
    s->settings.range_nm = RANGE_STEPS[s->range_index];
    snprintf(text, sizeof(text), "%u NM", (unsigned)RANGE_STEPS[s->range_index]);
    remember(s, gsp_radar_range_value_set_text(s->ui, text));
    s->view.range_nm = RANGE_STEPS[s->range_index];
    bake(s);
    build_scene(s);
    remember(s, esp_gsp_canvas_invalidate(s->ui, GSP_RADAR_BIND_RADAR));
    if (s->has_platform && s->platform.set_area && s->have_location) {
        s->platform.set_area(s->platform.ctx, s->loc.lat_deg, s->loc.lon_deg, s->settings.range_nm);
    }
}

static void location_text(const struct app_plane_spotter *s, char *text, size_t cap)
{
    switch (s->loc.source) {
    case PS_LOC_SHARED:
        snprintf(text, cap, "SHARED INFO");
        break;
    case PS_LOC_WIFI:
        snprintf(text, cap, "WI-FI ±%u m", (unsigned)(s->loc.accuracy_m + 0.5f));
        break;
    case PS_LOC_IP:
        snprintf(text, cap, "IP ±%u km", (unsigned)(s->loc.accuracy_m / 1000.0f + 0.5f));
        break;
    case PS_LOC_CACHED:
        snprintf(text, cap, "LAST KNOWN");
        break;
    default:
        snprintf(text, cap, "LOCATING…");
        break;
    }
}

static void show_location(struct app_plane_spotter *s)
{
    char text[40];
    location_text(s, text, sizeof(text));
    remember(s, gsp_radar_location_set_text(s->ui, text));
}

/* ---------- selection sheet ----------------------------------------------- */

typedef esp_gsp_err_t (*text_setter_t)(esp_gsp_handle_t, const char *);

static const text_setter_t SHEET_SETTERS[SHEET_TEXT_FIELDS] = {
    [F_CALLSIGN] = gsp_radar_sheet_callsign_set_text, [F_TYPE] = gsp_radar_sheet_type_set_text,
    [F_SQUAWK] = gsp_radar_sheet_squawk_set_text, [F_SUB] = gsp_radar_sheet_sub_set_text,
    [F_FROM] = gsp_radar_route_from_set_text, [F_FROM_NAME] = gsp_radar_route_from_name_set_text,
    [F_TO] = gsp_radar_route_to_set_text, [F_TO_NAME] = gsp_radar_route_to_name_set_text,
    [F_ALT] = gsp_radar_stat_alt_set_text, [F_GS] = gsp_radar_stat_gs_set_text,
    [F_VS] = gsp_radar_stat_vs_set_text, [F_DIST] = gsp_radar_stat_dist_set_text,
    [F_D_CALLSIGN] = gsp_radar_det_callsign_set_text, [F_D_TYPE] = gsp_radar_det_type_set_text,
    [F_D_AIR] = gsp_radar_det_air_set_text, [F_D_FROM] = gsp_radar_det_from_set_text,
    [F_D_FROM_NAME] = gsp_radar_det_from_name_set_text, [F_D_TO] = gsp_radar_det_to_set_text,
    [F_D_TO_NAME] = gsp_radar_det_to_name_set_text, [F_D_FLOWN] = gsp_radar_det_flown_set_text,
    [F_D_LEFT] = gsp_radar_det_left_set_text, [F_L_CLOCK] = gsp_radar_look_clock_set_text,
    [F_L_ELEV] = gsp_radar_look_elev_set_text, [F_L_CPA] = gsp_radar_look_cpa_set_text,
    [F_D_ALT] = gsp_radar_det_alt_set_text, [F_D_GS] = gsp_radar_det_gs_set_text,
    [F_D_VS] = gsp_radar_det_vs_set_text, [F_D_TRK] = gsp_radar_det_trk_set_text,
    [F_D_DIST] = gsp_radar_det_dist_set_text, [F_D_BRG] = gsp_radar_det_brg_set_text,
    [F_D_SQUAWK] = gsp_radar_det_squawk_set_text, [F_D_REG] = gsp_radar_det_reg_set_text,
    [F_D_FOOT] = gsp_radar_det_foot_set_text,
};

static void sheet_text(struct app_plane_spotter *s, unsigned field, const char *text)
{
    char *cache = s->sheet_text[field];
    if (!SHEET_SETTERS[field] || strcmp(cache, text) == 0) {
        return;
    }
    snprintf(cache, sizeof(s->sheet_text[field]), "%s", text);
    remember(s, SHEET_SETTERS[field](s->ui, text));
}

/* Values as in the mockup: FL above 18,000 ft, V/S in 50 fpm steps. */
static void format_alt(const traffic_report_t *r, char *out, size_t cap)
{
    if (r->on_ground) {
        snprintf(out, cap, "GND");
    } else if (r->alt_ft >= 18000.0f) {
        snprintf(out, cap, "FL%03u", (unsigned)(r->alt_ft / 100.0f + 0.5f));
    } else {
        const unsigned ft = (unsigned)(fmaxf(r->alt_ft, 0.0f) / 100.0f + 0.5f) * 100u;
        if (ft >= 1000u) {
            snprintf(out, cap, "%u,%03u ft", ft / 1000u, ft % 1000u);
        } else {
            snprintf(out, cap, "%u ft", ft);
        }
    }
}

static void format_vs(float vs_fpm, char *out, size_t cap)
{
    const float mag = fabsf(vs_fpm);
    if (mag < 64.0f) {
        snprintf(out, cap, "0 fpm");
    } else {
        /* U+2212 minus sign, as in the mockup. */
        snprintf(out, cap, "%s%u fpm", vs_fpm > 0.0f ? "+" : "\xE2\x88\x92", (unsigned)(mag / 50.0f + 0.5f) * 50u);
    }
}

static void format_nm_value(float nm, char *out, size_t cap)
{
    if (nm < 10.0f) {
        snprintf(out, cap, "%.1f", (double)nm);
    } else {
        snprintf(out, cap, "%u", (unsigned)(nm + 0.5f));
    }
}

static void format_nm(float nm, char *out, size_t cap)
{
    char v[16];
    format_nm_value(nm, v, sizeof(v));
    snprintf(out, cap, "%s NM", v);
}

static void format_duration(float minutes, char *out, size_t cap)
{
    const unsigned m = (unsigned)(minutes + 0.5f);
    if (m >= 60u) {
        snprintf(out, cap, "%u h %02u m", m / 60u, m % 60u);
    } else {
        snprintf(out, cap, "%u min", m);
    }
}

/* Fields that change with every report. */
static void sheet_update(struct app_plane_spotter *s, const traffic_ac_t *a)
{
    char text[40];
    format_alt(&a->r, text, sizeof(text));
    sheet_text(s, F_ALT, text);
    snprintf(text, sizeof(text), "%u kt", (unsigned)(a->r.gs_kt + 0.5f));
    sheet_text(s, F_GS, text);
    format_vs(a->r.vs_fpm, text, sizeof(text));
    sheet_text(s, F_VS, text);
    float d;
    geo_dist_brg(&s->home, a->r.lat_deg, a->r.lon_deg, &d, NULL);
    format_nm(d, text, sizeof(text));
    sheet_text(s, F_DIST, text);

    const bool emergency = traffic_is_emergency(&a->r);
    if (emergency) {
        snprintf(text, sizeof(text), "%04u", a->r.squawk);
        sheet_text(s, F_SQUAWK, text);
    }
    if (emergency != s->sheet_squawk) {
        s->sheet_squawk = emergency;
        remember(s, gsp_radar_sheet_squawk_box_set_visible(s->ui, emergency));
    }
    float progress = 0.0f;
    const bool has_route = traffic_route_progress(a, &progress, NULL, NULL);
    if (has_route != s->sheet_has_route) {
        s->sheet_has_route = has_route;
        remember(s, gsp_radar_sheet_route_set_visible(s->ui, has_route));
        remember(s, gsp_radar_sheet_noroute_set_visible(s->ui, !has_route));
    }
    if (has_route) {
        sheet_text(s, F_FROM, a->route.from);
        sheet_text(s, F_FROM_NAME, a->route.from_name);
        sheet_text(s, F_TO, a->route.to);
        sheet_text(s, F_TO_NAME, a->route.to_name);
        const int32_t pct = (int32_t)(progress * 100.0f + 0.5f);
        if (pct != s->sheet_progress) {
            s->sheet_progress = pct;
            remember(s, gsp_radar_route_progress_set_value(s->ui, pct));
        }
    }
}

/* Fields fixed for one aircraft: identity line. */
static void sheet_fill(struct app_plane_spotter *s, const traffic_ac_t *a)
{
    char text[SHEET_TEXT_LEN];
    sheet_text(s, F_CALLSIGN, a->r.callsign[0] ? a->r.callsign : (a->r.reg[0] ? a->r.reg : "\xE2\x80\x94"));
    sheet_text(s, F_TYPE, a->r.type[0] ? a->r.type : "\xE2\x80\x94");
    /* "Airline · REG · Model", skipping unknown parts. */
    const char *parts[3] = {traffic_airline_name(a->r.callsign), a->r.reg[0] ? a->r.reg : NULL,
                            traffic_type_name(a->r.type)};
    size_t len = 0;
    text[0] = '\0';
    for (unsigned i = 0; i < 3; ++i) {
        if (parts[i] && len < sizeof(text)) {
            len += (size_t)snprintf(text + len, sizeof(text) - len, "%s%s", len ? " \xC2\xB7 " : "", parts[i]);
        }
    }
    if (!text[0]) {
        snprintf(text, sizeof(text), "ICAO %06X", (unsigned)a->r.icao);
    }
    sheet_text(s, F_SUB, text);
    sheet_update(s, a);
}

/* ---------- details page ------------------------------------------------- */

static void details_update(struct app_plane_spotter *s, const traffic_ac_t *a)
{
    char text[SHEET_TEXT_LEN], v[16], dur[16];
    /* The sheet already formatted ALT / GS / V/S / DIST: reuse its cache. */
    sheet_text(s, F_D_ALT, s->sheet_text[F_ALT]);
    sheet_text(s, F_D_GS, s->sheet_text[F_GS]);
    sheet_text(s, F_D_VS, s->sheet_text[F_VS]);
    sheet_text(s, F_D_DIST, s->sheet_text[F_DIST]);
    snprintf(text, sizeof(text), "%03u\xC2\xB0", (unsigned)(geo_wrap360(a->r.trk_deg) + 0.5f) % 360u);
    sheet_text(s, F_D_TRK, text);
    float d, brg, e, n;
    geo_dist_brg(&s->home, a->r.lat_deg, a->r.lon_deg, &d, &brg);
    geo_enu_nm(&s->home, a->r.lat_deg, a->r.lon_deg, &e, &n);
    snprintf(text, sizeof(text), "%03u\xC2\xB0", (unsigned)(brg + 0.5f) % 360u);
    sheet_text(s, F_D_BRG, text);
    if (a->r.squawk) {
        snprintf(text, sizeof(text), "%04u", a->r.squawk);
    } else {
        snprintf(text, sizeof(text), "\xE2\x80\x94");
    }
    sheet_text(s, F_D_SQUAWK, text);

    /* Route with flown / left distance and a rough time to go. */
    float progress = 0.0f, flown = 0.0f, left = 0.0f;
    const bool has_route = traffic_route_progress(a, &progress, &flown, &left);
    if (has_route != s->det_has_route) {
        s->det_has_route = has_route;
        remember(s, gsp_radar_det_route_set_visible(s->ui, has_route));
        remember(s, gsp_radar_det_noroute_set_visible(s->ui, !has_route));
    }
    if (has_route) {
        sheet_text(s, F_D_FROM, a->route.from);
        sheet_text(s, F_D_FROM_NAME, a->route.from_name);
        sheet_text(s, F_D_TO, a->route.to);
        sheet_text(s, F_D_TO_NAME, a->route.to_name);
        const int32_t pct = (int32_t)(progress * 100.0f + 0.5f);
        if (pct != s->det_progress) {
            s->det_progress = pct;
            remember(s, gsp_radar_det_progress_set_value(s->ui, pct));
        }
        if (a->r.gs_kt > 50.0f) {
            snprintf(text, sizeof(text), "%u NM flown", (unsigned)(flown + 0.5f));
            sheet_text(s, F_D_FLOWN, text);
            format_duration(left / a->r.gs_kt * 60.0f, dur, sizeof(dur));
            snprintf(text, sizeof(text), "%u NM \xC2\xB7 ~%s left (est.)", (unsigned)(left + 0.5f), dur);
            sheet_text(s, F_D_LEFT, text);
        } else {
            sheet_text(s, F_D_FLOWN, "");
            sheet_text(s, F_D_LEFT, "");
        }
    }

    /* Look up: clock position, elevation, closest approach. */
    const float el = geo_elevation_deg(&s->home, d, a->r.alt_ft, a->r.on_ground);
    snprintf(text, sizeof(text), "AT %u O'CLOCK", geo_clock_position(brg, s->facing_deg));
    const char *ref = s->facing_deg == 0.0f && s->view.rotation_deg == 0.0f ? "Clock positions from north"
                      : "Clock positions from your heading";
    if (strcmp(ref, s->look_ref) != 0) {
        snprintf(s->look_ref, sizeof(s->look_ref), "%s", ref);
        remember(s, gsp_radar_look_ref_set_text(s->ui, ref));
    }
    sheet_text(s, F_L_CLOCK, text);
    if (el < 0.5f) {
        snprintf(text, sizeof(text), "below horizon");
    } else {
        snprintf(text, sizeof(text), "%u\xC2\xB0 above horizon", (unsigned)(el + 0.5f));
    }
    sheet_text(s, F_L_ELEV, text);
    float t_min, d_cpa;
    bool past;
    if (!geo_cpa(e, n, a->r.gs_kt, a->r.trk_deg, &t_min, &d_cpa, &past)) {
        text[0] = '\0';
    } else if (past) {
        format_nm_value(d_cpa, v, sizeof(v));
        snprintf(text, sizeof(text), "Moving away \xC2\xB7 %s NM", v);
    } else if (t_min < 0.5f) {
        snprintf(text, sizeof(text), "Closest now");
    } else {
        format_nm_value(d_cpa, v, sizeof(v));
        format_duration(t_min, dur, sizeof(dur));
        snprintf(text, sizeof(text), "Closest in %s \xC2\xB7 %s NM", dur, v);
    }
    sheet_text(s, F_L_CPA, text);

    s->dial = (ps_dial_t) {
        .rel_brg_deg = geo_wrap360(brg - s->facing_deg), .elev_deg = el,
        .heading_deg = geo_wrap360(a->r.trk_deg - s->facing_deg), .rotor = a->r.rotorcraft, .valid = true,
    };
    remember(s, esp_gsp_canvas_invalidate(s->ui, GSP_RADAR_BIND_DIAL));
}

static void details_fill(struct app_plane_spotter *s, const traffic_ac_t *a)
{
    char text[SHEET_TEXT_LEN];
    sheet_text(s, F_D_CALLSIGN, s->sheet_text[F_CALLSIGN]);
    sheet_text(s, F_D_TYPE, s->sheet_text[F_TYPE]);
    const char *airline = traffic_airline_name(a->r.callsign), *model = traffic_type_name(a->r.type);
    if (airline && model) {
        snprintf(text, sizeof(text), "%s \xC2\xB7 %s", airline, model);
    } else {
        snprintf(text, sizeof(text), "%s", airline ? airline : (model ? model : ""));
    }
    sheet_text(s, F_D_AIR, text);
    sheet_text(s, F_D_REG, a->r.reg[0] ? a->r.reg : "\xE2\x80\x94");
    snprintf(text, sizeof(text), "ICAO %06X \xC2\xB7 %s", (unsigned)a->r.icao,
             s->demo_traffic ? "simulated" : "adsb.lol \xC2\xB7 adsbdb");
    sheet_text(s, F_D_FOOT, text);
    details_update(s, a);
}

static void show_details(struct app_plane_spotter *s, bool open)
{
    const traffic_ac_t *a = open && s->sel_icao ? traffic_find(&s->traffic, s->sel_icao) : NULL;
    open = a != NULL;
    if (open) {
        details_fill(s, a);
    }
    if (open != s->details_open) {
        s->details_open = open;
        remember(s, gsp_radar_details_set_visible(s->ui, open));
    }
}

static void set_center(struct app_plane_spotter *s, float center_y)
{
    if (s->view.center_y != center_y) {
        s->view.center_y = center_y;
        bake(s);
    }
}

/* Select an aircraft by ICAO address (0 closes the sheet). */
static void select_aircraft(struct app_plane_spotter *s, uint32_t icao)
{
    const traffic_ac_t *a = icao ? traffic_find(&s->traffic, icao) : NULL;
    s->sel_icao = a ? icao : 0;
    const bool open = a != NULL;
    if (open) {
        sheet_fill(s, a);
    }
    if (!open) {
        show_details(s, false);
    } else if (s->details_open) {
        details_fill(s, a);
    }
    if (open != s->sheet_open) {
        s->sheet_open = open;
        remember(s, gsp_radar_sheet_set_visible(s->ui, open));
        remember(s, gsp_radar_bar_set_visible(s->ui, !open));
        set_center(s, open ? RADAR_CENTER_Y_SHEET : RADAR_CENTER_Y);
    }
    build_scene(s);
    remember(s, esp_gsp_canvas_invalidate(s->ui, GSP_RADAR_BIND_RADAR));
}

/* Next / previous aircraft by distance (the order of the list screen). */
static void cycle_selection(struct app_plane_spotter *s, int dir)
{
    const size_t n = s->sorted_count;
    if (n == 0) {
        return;
    }
    size_t i = n;   /* none selected: start before the nearest */
    for (size_t k = 0; k < n; ++k) {
        if (s->sorted[k]->r.icao == s->sel_icao) {
            i = k;
            break;
        }
    }
    const size_t next = i == n ? (dir > 0 ? 0 : n - 1) : (i + n + (size_t)(dir > 0 ? 1 : n - 1)) % n;
    select_aircraft(s, s->sorted[next]->r.icao);
}

/* ---------- nearby list --------------------------------------------------- */

static uint32_t to_native(uint32_t rgb888)
{
    /* Both bundles (device and simulator) are RGB565 scenes. */
    return ((rgb888 >> 8) & 0xF800u) | ((rgb888 >> 5) & 0x07E0u) | ((rgb888 >> 3) & 0x001Fu);
}

/* Row binder (render task): fills one recycled row from the snapshot. */
static gsp_err_t bind_row(esp_gsp_handle_t ui, esp_gsp_row_t row, uint32_t item, void *ctx)
{
    struct app_plane_spotter *s = ctx;
    const traffic_ac_t *a = item < s->list_total ? traffic_find(&s->traffic, s->list_icao[item]) : NULL;
    if (!a) {
        /* Expired since the snapshot: keep the row neutral until the next refresh. */
        (void)esp_gsp_row_set_text(ui, row, GSP_RADAR_TEMPLATE_AC_ROW_INFO_TEXT_SLOT, "");
        return GSP_OK;
    }
    char text[72];
    (void)esp_gsp_row_set_color(ui, row, GSP_RADAR_TEMPLATE_AC_ROW_SWATCH_COLOR_SLOT,
                                to_native(traffic_is_emergency(&a->r) ? 0xFF4040u
                                          : geo_alt_color(a->r.alt_ft, a->r.on_ground)));
    (void)esp_gsp_row_set_text(ui, row, GSP_RADAR_TEMPLATE_AC_ROW_CS_TEXT_SLOT,
                               a->r.callsign[0] ? a->r.callsign : (a->r.reg[0] ? a->r.reg : "\xE2\x80\x94"));
    /* "TYPE · FROM → TO · Airline", skipping unknown parts. */
    size_t len = 0;
    text[0] = '\0';
    if (a->r.type[0]) {
        len += (size_t)snprintf(text + len, sizeof(text) - len, "%s", a->r.type);
    }
    if (a->route.valid && len < sizeof(text)) {
        len += (size_t)snprintf(text + len, sizeof(text) - len, "%s%s \xE2\x86\x92 %s", len ? " \xC2\xB7 " : "",
                                a->route.from, a->route.to);
    }
    const char *airline = traffic_airline_name(a->r.callsign);
    if (airline && len < sizeof(text)) {
        (void)snprintf(text + len, sizeof(text) - len, "%s%s", len ? " \xC2\xB7 " : "", airline);
    }
    (void)esp_gsp_row_set_text(ui, row, GSP_RADAR_TEMPLATE_AC_ROW_INFO_TEXT_SLOT, text);
    float d;
    geo_dist_brg(&s->home, a->r.lat_deg, a->r.lon_deg, &d, NULL);
    format_nm(d, text, sizeof(text));
    (void)esp_gsp_row_set_text(ui, row, GSP_RADAR_TEMPLATE_AC_ROW_DIST_TEXT_SLOT, text);
    format_alt(&a->r, text, sizeof(text));
    (void)esp_gsp_row_set_text(ui, row, GSP_RADAR_TEMPLATE_AC_ROW_ALT_TEXT_SLOT, text);
    return GSP_OK;
}

/* Snapshot of the visible aircraft, nearest first (same order as ‹ ›). */
static void list_snapshot(struct app_plane_spotter *s)
{
    s->list_total = (uint32_t)s->sorted_count;
    for (uint32_t i = 0; i < s->list_total; ++i) {
        s->list_icao[i] = s->sorted[i]->r.icao;
    }
    char text[8];
    snprintf(text, sizeof(text), "%u", (unsigned)s->list_total);
    remember(s, gsp_radar_list_count_set_text(s->ui, text));
    remember(s, gsp_radar_list_empty_set_visible(s->ui, s->list_total == 0));
    remember(s, gsp_radar_nearby_set_total(s->ui, s->nearby, s->list_total));
    remember(s, gsp_radar_nearby_refresh(s->ui, s->nearby));
    s->next_list_ms = s->now_ms + LIST_REFRESH_MS;
}

/* ---------- settings page ------------------------------------------------- */

static void format_min_alt(uint16_t ft, char *out, size_t cap)
{
    if (ft == 0) {
        snprintf(out, cap, "GND");
    } else {
        snprintf(out, cap, "FL%03u", ft / 100u);
    }
}

static void settings_sync(struct app_plane_spotter *s)
{
    char text[48];
    snprintf(text, sizeof(text), "%u NM", (unsigned)RANGE_STEPS[s->range_index]);
    remember(s, gsp_radar_set_range_value_set_text(s->ui, text));
    remember(s, gsp_radar_set_range_set_value(s->ui, (int32_t)s->range_index));
    format_min_alt(s->settings.min_alt_ft, text, sizeof(text));
    remember(s, gsp_radar_set_alt_value_set_text(s->ui, text));
    remember(s, gsp_radar_set_alt_set_value(s->ui, s->settings.min_alt_ft / MIN_ALT_STEP_FT));
    remember(s, gsp_radar_labels_on_0_set_visible(s->ui, s->settings.labels == PS_LABELS_ALL));
    remember(s, gsp_radar_labels_on_1_set_visible(s->ui, s->settings.labels == PS_LABELS_SELECTED));
    remember(s, gsp_radar_labels_on_2_set_visible(s->ui, s->settings.labels == PS_LABELS_OFF));
    remember(s, gsp_radar_ground_on_0_set_visible(s->ui, !s->settings.hide_ground));
    remember(s, gsp_radar_ground_on_1_set_visible(s->ui, s->settings.hide_ground));
    remember(s, gsp_radar_mapup_on_0_set_visible(s->ui, s->settings.map_up == PS_MAP_NORTH));
    remember(s, gsp_radar_mapup_on_1_set_visible(s->ui, s->settings.map_up == PS_MAP_COMPASS));
    remember(s, gsp_radar_alert_on_0_set_visible(s->ui, s->settings.alert_nm == ALERT_STEPS[0]));
    remember(s, gsp_radar_alert_on_1_set_visible(s->ui, s->settings.alert_nm == ALERT_STEPS[1]));
    remember(s, gsp_radar_alert_on_2_set_visible(s->ui, s->settings.alert_nm == ALERT_STEPS[2]));
    remember(s, gsp_radar_alert_on_3_set_visible(s->ui, s->settings.alert_nm == ALERT_STEPS[3]));
    location_text(s, text, sizeof(text));
    remember(s, gsp_radar_set_loc_value_set_text(s->ui, text));
    if (s->have_location) {
        snprintf(text, sizeof(text), "%.4f, %.4f \xC2\xB7 %s", (double)s->loc.lat_deg, (double)s->loc.lon_deg,
                 (s->has_platform && s->platform.relocate) ? "tap to locate again" : "auto");
    } else {
        snprintf(text, sizeof(text), "\xE2\x80\x94");
    }
    remember(s, gsp_radar_set_loc_coords_set_text(s->ui, text));
}

static void show_page(struct app_plane_spotter *s, page_t page)
{
    if (page == PAGE_LIST) {
        list_snapshot(s);
    } else if (page == PAGE_SETTINGS) {
        settings_sync(s);
    }
    if (page != s->page) {
        remember(s, gsp_radar_list_page_set_visible(s->ui, page == PAGE_LIST));
        remember(s, gsp_radar_settings_page_set_visible(s->ui, page == PAGE_SETTINGS));
        s->page = page;
    }
}

static void set_map_up(struct app_plane_spotter *s, ps_map_up_t mode);

/* A setting changed: redraw, refresh the page and tell the platform. */
static void settings_applied(struct app_plane_spotter *s)
{
    build_scene(s);
    remember(s, esp_gsp_canvas_invalidate(s->ui, GSP_RADAR_BIND_RADAR));
    settings_sync(s);
    notify_settings(s);
}

static void on_page_event(struct app_plane_spotter *s, const esp_gsp_event_t *event)
{
    if (gsp_radar_event_is_list_back(event) || gsp_radar_event_is_settings_back(event)) {
        show_page(s, PAGE_NONE);
    } else if (s->page == PAGE_LIST && gsp_radar_event_is_nearby_pick(event)) {
        const uint32_t icao = event->item < s->list_total ? s->list_icao[event->item] : 0;
        show_page(s, PAGE_NONE);
        if (icao) {
            select_aircraft(s, icao);
        }
    } else if (s->page != PAGE_SETTINGS) {
        return;
    } else if (gsp_radar_event_is_set_range(event)) {
        const int32_t v = (int32_t)event->arg;
        s->range_index = v < 0 ? 0 : ((unsigned)v >= RANGE_STEP_COUNT ? RANGE_STEP_COUNT - 1 : (unsigned)v);
        show_range(s);
        settings_applied(s);
    } else if (gsp_radar_event_is_set_alt(event)) {
        const int32_t v = (int32_t)event->arg;
        s->settings.min_alt_ft = (uint16_t)((v < 0 ? 0 : (v > MIN_ALT_MAX_FT / MIN_ALT_STEP_FT
                                                        ? MIN_ALT_MAX_FT / MIN_ALT_STEP_FT : v)) * MIN_ALT_STEP_FT);
        settings_applied(s);
    } else if (gsp_radar_event_is_labels_0(event) || gsp_radar_event_is_labels_1(event) ||
               gsp_radar_event_is_labels_2(event)) {
        s->settings.labels = gsp_radar_event_is_labels_0(event) ? PS_LABELS_ALL
                             : (gsp_radar_event_is_labels_1(event) ? PS_LABELS_SELECTED : PS_LABELS_OFF);
        settings_applied(s);
    } else if (gsp_radar_event_is_ground_0(event) || gsp_radar_event_is_ground_1(event)) {
        s->settings.hide_ground = gsp_radar_event_is_ground_1(event);
        settings_applied(s);
    } else if (gsp_radar_event_is_mapup_0(event) || gsp_radar_event_is_mapup_1(event)) {
        set_map_up(s, gsp_radar_event_is_mapup_1(event) ? PS_MAP_COMPASS : PS_MAP_NORTH);
    } else if (gsp_radar_event_is_alert_0(event) || gsp_radar_event_is_alert_1(event) ||
               gsp_radar_event_is_alert_2(event) || gsp_radar_event_is_alert_3(event)) {
        const unsigned i = gsp_radar_event_is_alert_0(event) ? 0 : gsp_radar_event_is_alert_1(event) ? 1
                           : gsp_radar_event_is_alert_2(event) ? 2 : 3;
        s->settings.alert_nm = ALERT_STEPS[i];
        s->alerted_count = 0;   /* a new distance: aircraft already inside alert once */
        settings_applied(s);
    } else if (gsp_radar_event_is_relocate(event) && s->has_platform && s->platform.relocate) {
        show_page(s, PAGE_NONE);
        s->platform.relocate(s->platform.ctx);  /* its status brings up the locating screen */
    }
}

static bool in_box(const box_t *b, int32_t x, int32_t y)
{
    return x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h;
}

/* Pointer observer: taps on the scope select, a drag down on the sheet closes
 * it. Buttons still get their own callbacks (the observer does not consume). */
static void on_pointer(esp_gsp_handle_t ui, int32_t x, int32_t y, bool pressed, void *ctx)
{
    struct app_plane_spotter *s = ctx;
    (void)ui;
    if (pressed) {
        if (!s->touch_down) {
            s->touch_down = true;
            s->down_x = x;
            s->down_y = y;
        }
        s->last_x = x;
        s->last_y = y;
        return;
    }
    if (!s->touch_down) {
        return;
    }
    s->touch_down = false;
    if (s->locate_shown) {
        return;
    }
    const int32_t dx = s->last_x - s->down_x, dy = s->last_y - s->down_y;
    const bool tap = dx * dx + dy * dy <= TAP_SLOP_PX * TAP_SLOP_PX;
    if (s->page != PAGE_NONE) {
        return;     /* the list scrolls itself; page buttons have callbacks */
    }
    if (s->details_open) {
        if (dy > DETAILS_DISMISS_PX) {
            show_details(s, false);
        }
        return;     /* the back button has its own callback */
    }
    if (s->sheet_open && s->down_y >= SHEET_TOP) {
        if (dy > SHEET_DISMISS_PX) {
            select_aircraft(s, 0);
        } else if (dy < -DETAILS_OPEN_PX || (tap && !in_box(&SHEET_BUTTONS, s->down_x, s->down_y))) {
            show_details(s, true);
        }
        return;
    }
    if (dx < -LIST_SWIPE_PX && dy < LIST_SWIPE_PX / 2 && dy > -LIST_SWIPE_PX / 2) {
        show_page(s, PAGE_LIST);
        return;
    }
    if (!tap || in_box(&RANGE_PILL, s->down_x, s->down_y)) {
        return;
    }
    uint32_t best = 0;
    float best_d2 = TAP_RADIUS_PX * TAP_RADIUS_PX;
    for (unsigned i = 0; i < s->scene.count; ++i) {
        const ps_item_t *it = &s->scene.items[i];
        const float ex = it->x - (float)s->down_x, ey = it->y - (float)s->down_y, d2 = ex * ex + ey * ey;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = s->item_icao[i];
        }
    }
    select_aircraft(s, best);
}

static void on_event(esp_gsp_handle_t ui, const esp_gsp_event_t *event, void *ctx)
{
    struct app_plane_spotter *s = ctx;
    (void)ui;
    if (s->locate_shown) {
        return;     /* the locating screen covers every control */
    }
    if (s->page != PAGE_NONE) {
        on_page_event(s, event);    /* controls under the page must not react */
    } else if (gsp_radar_event_is_details_back(event)) {
        show_details(s, false);
    } else if (s->details_open) {
        return;     /* controls under the page must not react */
    } else if (gsp_radar_event_is_sheet_next(event)) {
        cycle_selection(s, +1);
    } else if (gsp_radar_event_is_sheet_prev(event)) {
        cycle_selection(s, -1);
    } else if (gsp_radar_event_is_open_list(event) && !s->sheet_open) {
        show_page(s, PAGE_LIST);
    } else if (gsp_radar_event_is_open_settings(event) && !s->sheet_open) {
        show_page(s, PAGE_SETTINGS);
    } else if (gsp_radar_event_is_orient(event) && !s->sheet_open) {
        set_map_up(s, s->settings.map_up == PS_MAP_NORTH ? PS_MAP_COMPASS : PS_MAP_NORTH);
    } else if (gsp_radar_event_is_toast_tap(event)) {
        const uint32_t icao = s->toast_icao;
        show_toast(s, false);
        select_aircraft(s, icao);
    } else if (gsp_radar_event_is_range_minus(event) && s->range_index > 0) {
        --s->range_index;
        show_range(s);
        notify_settings(s);
    } else if (gsp_radar_event_is_range_plus(event) && s->range_index + 1 < RANGE_STEP_COUNT) {
        ++s->range_index;
        show_range(s);
        notify_settings(s);
    }
}

static unsigned nearest_range(float nm)
{
    unsigned best = 0;
    for (unsigned i = 1; i < RANGE_STEP_COUNT; ++i) {
        if (fabsf(RANGE_STEPS[i] - nm) < fabsf(RANGE_STEPS[best] - nm)) {
            best = i;
        }
    }
    return best;
}

/* ---------- live data platform ---------------------------------------------- */

static void show_feed(struct app_plane_spotter *s)
{
    static const char *const TEXT[] = {
        [PS_FEED_SIM] = "SIM", [PS_FEED_CONNECTING] = "CONNECTING\xE2\x80\xA6", [PS_FEED_LIVE] = "LIVE",
        [PS_FEED_NO_WIFI] = "NO WI-FI", [PS_FEED_OFFLINE] = "OFFLINE",
    };
    const char *text = (unsigned)s->status.feed <= PS_FEED_OFFLINE ? TEXT[s->status.feed] : "";
    if (strcmp(text, s->feed_text) != 0) {
        snprintf(s->feed_text, sizeof(s->feed_text), "%s", text);
        remember(s, gsp_radar_feed_set_text(s->ui, text));
    }
}

typedef esp_gsp_err_t (*step_setter_t)(esp_gsp_handle_t, const char *);

static void show_status(struct app_plane_spotter *s)
{
    static const step_setter_t SETTERS[PS_STEP_COUNT] = {
        gsp_radar_loc_s0_set_text, gsp_radar_loc_s1_set_text, gsp_radar_loc_s2_set_text,
        gsp_radar_loc_s3_set_text, gsp_radar_loc_s4_set_text,
    };
    show_feed(s);
    for (unsigned i = 0; i < PS_STEP_COUNT; ++i) {
        char text[sizeof(s->step_text[0])];
        const char *t = s->status.steps[i].text;
        switch (s->status.steps[i].state) {
        case PS_STEP_OK: snprintf(text, sizeof(text), "\xE2\x9C\x93 %s", t); break;      /* check mark */
        case PS_STEP_FAILED: snprintf(text, sizeof(text), "\xE2\x9C\x95 %s", t); break;  /* cross */
        case PS_STEP_SKIPPED: snprintf(text, sizeof(text), "\xE2\x80\x94 %s", t); break; /* em dash */
        default: snprintf(text, sizeof(text), "\xE2\x80\xA6"); break;                    /* ellipsis */
        }
        if (strcmp(text, s->step_text[i]) != 0) {
            memcpy(s->step_text[i], text, sizeof(text));
            remember(s, SETTERS[i](s->ui, text));
        }
    }
    if (s->status.locating != s->locate_shown) {
        s->locate_shown = s->status.locating;
        if (s->locate_shown) {
            s->touch_down = false;
            show_details(s, false);
            show_page(s, PAGE_NONE);
            select_aircraft(s, 0);
        }
        remember(s, gsp_radar_locate_set_visible(s->ui, s->locate_shown));
    }
}

/* Route of the selected aircraft: ask once per callsign, attach the answer to
 * every aircraft flying that callsign. */
static void poll_routes(struct app_plane_spotter *s)
{
    const ps_platform_t *p = &s->platform;
    char callsign[sizeof(s->route_asked)];
    traffic_route_t route;
    if (p->take_route && p->take_route(p->ctx, callsign, sizeof(callsign), &route)) {
        for (unsigned i = 0; i < TRAFFIC_MAX; ++i) {
            traffic_ac_t *a = &s->traffic.ac[i];
            if (a->used && !strcmp(a->r.callsign, callsign) &&
                traffic_route_plausible(&route, a->r.lat_deg, a->r.lon_deg)) {
                a->route = route;
            }
        }
    }
    const traffic_ac_t *sel = s->sel_icao ? traffic_find(&s->traffic, s->sel_icao) : NULL;
    if (p->request_route && sel && !sel->route.valid && sel->r.callsign[0] &&
        strcmp(sel->r.callsign, s->route_asked) != 0) {
        memcpy(s->route_asked, sel->r.callsign, sizeof(s->route_asked));
        p->request_route(p->ctx, s->route_asked);
    }
}

static void poll_platform(struct app_plane_spotter *s)
{
    const ps_platform_t *p = &s->platform;
    if (p->take_status && p->take_status(p->ctx, &s->status)) {
        show_status(s);
    }
    ps_location_t loc;
    if (p->take_location && p->take_location(p->ctx, &loc)) {
        apply_location(s, &loc);
    }
    if (p->take_reports && s->have_location) {
        const int n = p->take_reports(p->ctx, s->feed_buf, TRAFFIC_MAX);
        for (int i = 0; i < n; ++i) {
            (void)traffic_update(&s->traffic, &s->feed_buf[i], s->now_ms);
        }
    }
    poll_routes(s);
}

/* ---------- compass and overhead alert ------------------------------------------ */

static void poll_sensors(struct app_plane_spotter *s)
{
    const ps_sensors_t *p = &s->sensors;
    ps_heading_t h;
    if (p->take_heading && p->take_heading(p->ctx, &h)) {
        s->heading = h;
        s->have_heading = true;
    }
    const unsigned presses = p->take_presses ? p->take_presses(p->ctx) : 0;
    if (presses & 1u) {   /* each press toggles; pairs cancel out */
        set_map_up(s, s->settings.map_up == PS_MAP_NORTH ? PS_MAP_COMPASS : PS_MAP_NORTH);
    }
}

static void haptic(struct app_plane_spotter *s, ps_haptic_t pattern)
{
    if (s->has_sensors && s->sensors.haptic) {
        s->sensors.haptic(s->sensors.ctx, pattern);
    }
}

static void set_map_up(struct app_plane_spotter *s, ps_map_up_t mode)
{
    if (mode == s->settings.map_up) {
        return;
    }
    s->settings.map_up = mode;
    remember(s, gsp_radar_orient_on_set_visible(s->ui, mode == PS_MAP_COMPASS));
    haptic(s, PS_HAPTIC_TICK);
    update_orientation(s);
    settings_applied(s);
}

/* Map rotation and the HDG line from the compass. The map turns only with a
 * calibrated, trusted heading; otherwise it stays north up with a hint. */
static void update_orientation(struct app_plane_spotter *s)
{
    const bool compass = s->settings.map_up == PS_MAP_COMPASS;
    const bool usable = compass && s->have_heading && s->heading.calibrated;
    const float heading = geo_wrap360(s->heading.heading_deg + s->declination_deg);
    const char ref = s->have_declination ? 'T' : 'M';
    char text[sizeof(s->hdg_text)];
    if (!compass) {
        text[0] = '\0';
    } else if (!s->have_heading) {
        snprintf(text, sizeof(text), "NO COMPASS");
    } else if (!s->heading.calibrated) {
        snprintf(text, sizeof(text), "TURN THE BOARD TO CALIBRATE");
    } else if (s->heading.disturbed) {
        snprintf(text, sizeof(text), "HDG %03u\xC2\xB0%c \xC2\xB7 MAGNET NEARBY", (unsigned)(heading + 0.5f) % 360u, ref);
    } else {
        snprintf(text, sizeof(text), "HDG %03u\xC2\xB0%c", (unsigned)(heading + 0.5f) % 360u, ref);
    }
    if (strcmp(text, s->hdg_text) != 0) {
        memcpy(s->hdg_text, text, sizeof(text));
        remember(s, gsp_radar_hdg_set_text(s->ui, text));
    }
    const float want = usable ? heading : 0.0f;
    s->facing_deg = want;
    const bool wedge = usable;
    if (fabsf(geo_heading_diff(want, s->view.rotation_deg)) >= ROTATE_STEP_DEG || wedge != s->view.wedge) {
        s->view.rotation_deg = usable ? geo_wrap360(roundf(want)) : 0.0f;
        s->view.wedge = wedge;
        bake(s);
    }
}

static bool alerted(const struct app_plane_spotter *s, uint32_t icao)
{
    for (unsigned i = 0; i < s->alerted_count; ++i) {
        if (s->alerted[i] == icao) {
            return true;
        }
    }
    return false;
}

static void show_toast(struct app_plane_spotter *s, bool show)
{
    if (show != s->toast_shown) {
        s->toast_shown = show;
        remember(s, gsp_radar_toast_set_visible(s->ui, show));
    }
    if (!show) {
        s->toast_icao = 0;
    }
}

/* Once per second: the first visible airborne aircraft inside the alert
 * distance that has not alerted yet vibrates once and shows a toast. An
 * aircraft re-arms after leaving 1.5x the distance (or expiring). */
static void check_alerts(struct app_plane_spotter *s)
{
    if (!s->settings.alert_nm || !s->have_location) {
        s->alerted_count = 0;
        return;
    }
    const float limit = (float)s->settings.alert_nm;
    unsigned kept = 0;
    for (unsigned i = 0; i < s->alerted_count; ++i) {
        const traffic_ac_t *a = traffic_find(&s->traffic, s->alerted[i]);
        float d = 0.0f;
        if (a) {
            geo_dist_brg(&s->home, a->r.lat_deg, a->r.lon_deg, &d, NULL);
        }
        if (a && d <= limit * ALERT_REARM_FACTOR) {
            s->alerted[kept++] = s->alerted[i];
        }
    }
    s->alerted_count = kept;
    for (size_t i = 0; i < s->sorted_count; ++i) {      /* nearest first, settings filters applied */
        const traffic_ac_t *a = s->sorted[i];
        float d;
        geo_dist_brg(&s->home, a->r.lat_deg, a->r.lon_deg, &d, NULL);
        if (d > limit) {
            break;
        }
        if (a->r.on_ground || alerted(s, a->r.icao)) {
            continue;
        }
        if (s->alerted_count < ALERT_MAX) {
            s->alerted[s->alerted_count++] = a->r.icao;
        }
        if (s->locate_shown) {
            return;
        }
        char text[96], nm[16], alt[16];     /* frame-timer task: within the 128 B budget */
        format_nm_value(d, nm, sizeof(nm));
        format_alt(&a->r, alt, sizeof(alt));
        snprintf(text, sizeof(text), "Overhead \xC2\xB7 %s %s \xC2\xB7 %s NM \xC2\xB7 %s",
                 a->r.callsign[0] ? a->r.callsign : a->r.reg, a->r.type, nm, alt);
        remember(s, gsp_radar_toast_text_set_text(s->ui, text));
        show_toast(s, true);
        s->toast_icao = a->r.icao;
        s->toast_until_ms = s->now_ms + TOAST_MS;
        haptic(s, PS_HAPTIC_ALERT);
        return;     /* one alert per second at most */
    }
}

/* ---------- lifecycle ----------------------------------------------------- */

static void release(struct app_plane_spotter *s)
{
    (void)esp_gsp_on_event(s->ui, NULL, NULL);
    (void)esp_gsp_set_pointer_observer(s->ui, NULL, NULL);
    if (s->timer) {
        (void)esp_gsp_timer_delete(s->ui, s->timer);
    }
    (void)esp_gsp_canvas_stop(s->ui, GSP_RADAR_BIND_RADAR);
    (void)esp_gsp_canvas_stop(s->ui, GSP_RADAR_BIND_DIAL);
    (void)esp_gsp_flush(s->ui, FLUSH_TIMEOUT_MS);
    ps_radar_destroy(s->radar);
    free(s);
}

esp_gsp_err_t app_plane_spotter_create(esp_gsp_handle_t ui, const app_plane_spotter_config_t *config,
                                       app_plane_spotter_handle_t *out)
{
    if (!out) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    *out = NULL;
    if (!ui || !config) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    struct app_plane_spotter *s = calloc(1, sizeof(*s));
    if (!s) {
        return ESP_GSP_ERR_NO_MEM;
    }
    s->ui = ui;
    s->demo_traffic = config->demo_traffic;
    s->sim.seed = config->demo_seed;
    if (config->platform) {
        s->platform = *config->platform;
        s->has_platform = true;
    }
    if (config->sensors) {
        s->sensors = *config->sensors;
        s->has_sensors = true;
    }
    s->status.feed = s->demo_traffic ? PS_FEED_SIM : PS_FEED_CONNECTING;
    s->sheet_has_route = true;      /* scene default: route row shown */
    s->det_has_route = true;
    s->radar = ps_radar_create();
    if (!s->radar) {
        free(s);
        return ESP_GSP_ERR_NO_MEM;
    }
    traffic_init(&s->traffic);
    s->settings = config->settings;
    s->settings.min_alt_ft = (uint16_t)(s->settings.min_alt_ft > MIN_ALT_MAX_FT ? MIN_ALT_MAX_FT
                                        : s->settings.min_alt_ft / MIN_ALT_STEP_FT * MIN_ALT_STEP_FT);
    if ((unsigned)s->settings.labels > PS_LABELS_OFF) {
        s->settings.labels = PS_LABELS_ALL;
    }
    if ((unsigned)s->settings.map_up > PS_MAP_COMPASS) {
        s->settings.map_up = PS_MAP_NORTH;
    }
    bool alert_ok = false;
    for (unsigned i = 0; i < ALERT_STEP_COUNT; ++i) {
        alert_ok |= s->settings.alert_nm == ALERT_STEPS[i];
    }
    if (!alert_ok) {
        s->settings.alert_nm = DEFAULT_ALERT_NM;
    }
    s->settings_changed = config->settings_changed;
    s->settings_ctx = config->settings_ctx;
    snprintf(s->version, sizeof(s->version), "%s", config->version ? config->version : "");
    s->range_index = nearest_range(config->settings.range_nm);
    s->settings.range_nm = RANGE_STEPS[s->range_index];
    s->view = (ps_radar_view_t) {
        .range_nm = RANGE_STEPS[s->range_index], .rotation_deg = 0.0f, .center_y = RADAR_CENTER_Y,
    };
    bake(s);
    /* Background and scene are complete before the canvas can call back. */
    esp_gsp_err_t err = esp_gsp_canvas_set_draw_cb(ui, GSP_RADAR_BIND_RADAR, draw_radar, s);
    if (err == ESP_GSP_OK) {
        err = esp_gsp_canvas_set_draw_cb(ui, GSP_RADAR_BIND_DIAL, draw_dial, s);
    }
    if (err == ESP_GSP_OK) {
        show_range(s);
        show_location(s);
        remember(s, gsp_radar_orient_on_set_visible(ui, s->settings.map_up == PS_MAP_COMPASS));
        update_orientation(s);
        remember(s, gsp_radar_count_set_text(ui, "0"));
        show_feed(s);
        char text[40];
        snprintf(text, sizeof(text), "v%s", s->version);
        remember(s, gsp_radar_set_version_set_text(ui, text));
        s->nearby = gsp_radar_nearby_bind(ui, bind_row, s);
        if (s->nearby == ESP_GSP_LIST_NONE) {
            remember(s, ESP_GSP_ERR_NO_MEM);
        }
        err = s->last_error;
    }
    if (err == ESP_GSP_OK) {
        s->timer = esp_gsp_timer_create(ui, FRAME_MS, frame_tick, s);
        err = s->timer ? ESP_GSP_OK : ESP_GSP_ERR_NO_MEM;
    }
    if (err == ESP_GSP_OK) {
        err = esp_gsp_on_event(ui, on_event, s);
    }
    if (err == ESP_GSP_OK) {
        err = esp_gsp_set_pointer_observer(ui, on_pointer, s);
    }
    if (err != ESP_GSP_OK) {
        release(s);
        return err;
    }
    *out = s;
    return ESP_GSP_OK;
}

esp_gsp_err_t app_plane_spotter_set_location(app_plane_spotter_handle_t s, const ps_location_t *loc)
{
    if (!s || !loc) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    apply_location(s, loc);
    return s->last_error;
}

static void apply_location(struct app_plane_spotter *s, const ps_location_t *loc)
{
    const bool moved = !s->have_location || geo_gc_nm(s->loc.lat_deg, s->loc.lon_deg, loc->lat_deg, loc->lon_deg) > 1.0f;
    s->loc = *loc;
    s->have_location = loc->source != PS_LOC_NONE;
    geo_origin_init(&s->home, loc->lat_deg, loc->lon_deg, loc->elev_m);
    /* Compass headings are magnetic; WMM2025 at the observer turns them true
     * (the aviation rule). The build date is close enough for the epoch: the
     * declination changes about 0.1 deg a year. */
    s->have_declination = s->have_location;
    s->declination_deg = s->have_location ? wmm_declination(loc->lat_deg, loc->lon_deg, loc->elev_m / 1000.0,
                                                            wmm_year_from_date(__DATE__))
                                          : 0.0f;
    if (s->demo_traffic && s->have_location) {
        traffic_init(&s->traffic);
        traffic_sim_init(&s->sim, loc->lat_deg, loc->lon_deg, s->sim.seed);
        traffic_sim_emit(&s->sim, &s->traffic, s->now_ms);
        s->next_feed_ms = s->now_ms + FEED_PERIOD_MS;
    }
    if (moved && !s->demo_traffic) {
        select_aircraft(s, 0);
        traffic_init(&s->traffic);  /* traffic around the old place is no longer relevant */
    }
    show_location(s);
    if (s->page == PAGE_SETTINGS) {
        settings_sync(s);
    }
    bake(s);
    build_scene(s);
    remember(s, esp_gsp_canvas_invalidate(s->ui, GSP_RADAR_BIND_RADAR));
    if (s->has_platform && s->platform.set_area && s->have_location) {
        s->platform.set_area(s->platform.ctx, loc->lat_deg, loc->lon_deg, s->settings.range_nm);
    }
}

float app_plane_spotter_range_nm(app_plane_spotter_handle_t s)
{
    return s ? RANGE_STEPS[s->range_index] : 0.0f;
}

unsigned app_plane_spotter_aircraft_count(app_plane_spotter_handle_t s)
{
    return s ? s->traffic.count : 0;
}

esp_gsp_err_t app_plane_spotter_destroy(app_plane_spotter_handle_t *handle)
{
    if (!handle) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    struct app_plane_spotter *s = *handle;
    if (!s) {
        return ESP_GSP_OK;
    }
    esp_gsp_err_t err = esp_gsp_on_event(s->ui, NULL, NULL);
    if (err == ESP_GSP_OK) {
        err = esp_gsp_set_pointer_observer(s->ui, NULL, NULL);
    }
    if (err == ESP_GSP_OK && s->timer) {
        err = esp_gsp_timer_delete(s->ui, s->timer);
        if (err == ESP_GSP_OK) {
            s->timer = NULL;
        }
    }
    if (err == ESP_GSP_OK) {
        err = esp_gsp_canvas_stop(s->ui, GSP_RADAR_BIND_RADAR);
    }
    if (err == ESP_GSP_OK) {
        err = esp_gsp_canvas_stop(s->ui, GSP_RADAR_BIND_DIAL);
    }
    if (err == ESP_GSP_OK) {
        err = esp_gsp_flush(s->ui, FLUSH_TIMEOUT_MS);
    }
    if (err != ESP_GSP_OK) {
        return err;
    }
    ps_radar_destroy(s->radar);
    free(s);
    *handle = NULL;
    return ESP_GSP_OK;
}
