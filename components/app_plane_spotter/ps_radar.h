// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Radar scope renderer (private to app_plane_spotter). Pure C + libm so the
 * device and the PC simulator draw identical pixels.
 *
 * Two layers: a static background (dot grid, rings, compass, airports) baked
 * into an RGB565 buffer when range, rotation or centre change, and an overlay
 * draw list (trails, aircraft, datablocks) rebuilt by the controller on the UI
 * task each frame. ps_radar_render() composes both into any canvas region. */

#include <stdbool.h>
#include <stdint.h>

#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS_RADAR_SIZE 480
#define PS_RADAR_RING_PX 200.0f     /* outer ring radius = selected range */
#define PS_SCENE_MAX 256            /* = TRAFFIC_MAX */
#define PS_TRAIL_MAX 24             /* = TRAFFIC_TRAIL_LEN */
#define PS_AIRPORT_MAX 16
#define PS_LABEL_LEN 12  /* registration is up to 10 chars */

/** Inputs of the static background. */
typedef struct {
    float range_nm;         /**< Outer ring radius, 2..250 NM. */
    float rotation_deg;     /**< Map rotation: 0 = north up, else device heading. */
    float center_y;         /**< Scope centre y in px (240, or higher with a sheet open). */
    bool wedge;             /**< Compass mode: faint amber wedge toward the top. */
} ps_radar_view_t;

typedef struct {
    float x, y;             /**< Screen position of the airport reference point. */
    float rwy_dx, rwy_dy;   /**< Half runway vector in px (0,0 = no runway). */
    char icao[5];
    bool label;
} ps_map_airport_t;

enum {
    PS_ITEM_SELECTED = 1u << 0,
    PS_ITEM_EMERGENCY = 1u << 1,
    PS_ITEM_STALE = 1u << 2,
    PS_ITEM_LABEL = 1u << 3,
    PS_ITEM_ROTOR = 1u << 4,
    PS_ITEM_GROUND = 1u << 5,
};

/** One aircraft in the overlay draw list (screen space, ready to draw). */
typedef struct {
    float x, y;
    float heading_deg;      /**< Screen heading of the glyph (track minus map rotation). */
    uint32_t color;         /**< RGB888 altitude colour. */
    uint8_t flags;          /**< PS_ITEM_* */
    int16_t label_x, label_y; /**< Top-left of the datablock (when PS_ITEM_LABEL). */
    char line1[PS_LABEL_LEN];   /**< Callsign. */
    char line2[PS_LABEL_LEN];   /**< "350↑45": FL, trend, GS/10 (↑/↓ drawn as arrows). */
    uint8_t trail_count;
    float trail[PS_TRAIL_MAX][2];  /**< Screen points, oldest first, ending at x,y. */
} ps_item_t;

typedef struct {
    uint16_t count;
    uint32_t phase_ms;      /**< Animation clock (emergency pulse). */
    ps_item_t items[PS_SCENE_MAX];
} ps_scene_t;

typedef struct ps_radar ps_radar_t;

/** Allocate the background layer (480x480 RGB565) and glyph sprites. NULL on OOM. */
ps_radar_t *ps_radar_create(void);
void ps_radar_destroy(ps_radar_t *r);

/** Rebake the background. UI task; never while a draw callback runs. */
void ps_radar_bake(ps_radar_t *r, const ps_radar_view_t *view,
                   const ps_map_airport_t *airports, unsigned airport_count);

/** Compose background + scene into the region. Render task (canvas draw cb). */
void ps_radar_render(const ps_radar_t *r, const ps_scene_t *scene,
                     const esp_gsp_canvas_surface_t *surface);

/** Ring spacing in NM for a range: a "nice" step near range/4. */
float ps_radar_ring_step(float range_nm);

#define PS_DIAL_SIZE 132     /* = dial canvas in tools/gen_scene.py */

/** Look-up dial: where to look, relative to the direction the user faces. */
typedef struct {
    float rel_brg_deg;      /**< Bearing of the aircraft minus facing, 0..360. */
    float elev_deg;         /**< Angle above the horizon; < 0 drawn grey on the rim. */
    float heading_deg;      /**< Glyph heading: track minus facing. */
    bool rotor;
    bool valid;             /**< false: draw the empty dial. */
} ps_dial_t;

/** Draw the 132x132 look-up dial into the region. Render task (canvas draw cb). */
void ps_radar_dial_render(const ps_radar_t *r, const ps_dial_t *d, const esp_gsp_canvas_surface_t *surface);

/** Width in px of a datablock text line. */
int ps_radar_text_width(const char *text);
#define PS_LABEL_LINE_H 13   /* line pitch of the datablock */

#ifdef __cplusplus
}
#endif
