// SPDX-License-Identifier: Apache-2.0
#include "ps_radar.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "ps_font_data.h"

#define DEG2RAD 0.017453292519943295f

/* Palette from the confirmed mockup (RGB888). */
#define COL_BG      0x04070Au
#define COL_DOT     0x0E1418u
#define COL_RING    0x1C252Cu
#define COL_OUTER   0x2E3A44u
#define COL_TICK    0x3A4752u
#define COL_CARD    0x8A9AA8u
#define COL_RINGTXT 0x52606Cu
#define COL_AMBER   0xFFB020u
#define COL_WEDGE   0x13110Cu   /* amber at about 6 % over the background */
#define COL_RED     0xFF4040u
#define COL_INK     0xE8EDF2u
#define COL_RWY     0x3F7F8Cu
#define COL_APTXT   0x4E8C98u
#define COL_HALO    0x000000u

#define DOT_PITCH   24
#define TICK_MINOR  4.0f
#define TICK_MAJOR  8.0f
#define HOME_R      5.0f

/* Glyph sprites: SPR x SPR coverage, one per 10 degrees. */
#define SPR         26
#define SPR_ROT     36
#define SPR_KINDS   2   /* airliner, rotorcraft */

#define TREND_UP    '\x18'
#define TREND_DOWN  '\x19'

struct ps_radar {
    uint16_t *bg;                       /* 480 x 480 native RGB565 */
    uint8_t fill[SPR_KINDS][SPR_ROT][SPR * SPR];
    uint8_t halo[SPR_KINDS][SPR_ROT][SPR * SPR];
};

static const float RING_STEPS[] = {0.5f, 1.0f, 2.0f, 2.5f, 5.0f, 10.0f, 20.0f, 25.0f, 50.0f};

/* ---------- pixels ---------------------------------------------------------- */

typedef struct {
    uint8_t *pixels;
    size_t stride;
    int x0, y0, x1, y1;     /* region, half-open, screen pixels */
    bool rgb888;
} target_t;

static inline uint16_t to565(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

static inline uint32_t from565(uint16_t v)
{
    const uint32_t r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F;
    return (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

static inline uint32_t mix(uint32_t dst, uint32_t src, int a256)
{
    const uint32_t r = (((src >> 16) & 0xFF) * a256 + ((dst >> 16) & 0xFF) * (256 - a256)) >> 8;
    const uint32_t g = (((src >> 8) & 0xFF) * a256 + ((dst >> 8) & 0xFF) * (256 - a256)) >> 8;
    const uint32_t b = ((src & 0xFF) * a256 + (dst & 0xFF) * (256 - a256)) >> 8;
    return (r << 16) | (g << 8) | b;
}

static inline void blend(const target_t *t, int x, int y, uint32_t c, float a)
{
    if (x < t->x0 || x >= t->x1 || y < t->y0 || y >= t->y1 || a <= 0.004f) {
        return;
    }
    const int a256 = a >= 1.0f ? 256 : (int)(a * 256.0f);
    uint8_t *p = t->pixels + (size_t)(y - t->y0) * t->stride + (size_t)(x - t->x0) * (t->rgb888 ? 3 : 2);
    if (t->rgb888) {
        const uint32_t d = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        const uint32_t m = mix(d, c, a256);
        p[0] = (uint8_t)(m >> 16);
        p[1] = (uint8_t)(m >> 8);
        p[2] = (uint8_t)m;
    } else {
        uint16_t d;
        memcpy(&d, p, 2);
        const uint16_t m = to565(mix(from565(d), c, a256));
        memcpy(p, &m, 2);
    }
}

/* Anti-aliased thick line: per-pixel distance to the segment in its bbox. */
static void line(const target_t *t, float ax, float ay, float bx, float by, float w, uint32_t c, float alpha)
{
    const float pad = w * 0.5f + 1.0f;
    int x0 = (int)floorf(fminf(ax, bx) - pad), x1 = (int)ceilf(fmaxf(ax, bx) + pad);
    int y0 = (int)floorf(fminf(ay, by) - pad), y1 = (int)ceilf(fmaxf(ay, by) + pad);
    x0 = x0 < t->x0 ? t->x0 : x0;
    y0 = y0 < t->y0 ? t->y0 : y0;
    x1 = x1 > t->x1 ? t->x1 : x1;
    y1 = y1 > t->y1 ? t->y1 : y1;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    const float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const float px = (float)x + 0.5f - ax, py = (float)y + 0.5f - ay;
            float k = l2 > 1e-6f ? (px * dx + py * dy) / l2 : 0.0f;
            k = k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
            const float ex = px - k * dx, ey = py - k * dy;
            const float d = sqrtf(ex * ex + ey * ey);
            const float cov = w * 0.5f + 0.5f - d;
            if (cov > 0.0f) {
                blend(t, x, y, c, (cov > 1.0f ? 1.0f : cov) * alpha);
            }
        }
    }
}

static void ring(const target_t *t, float cx, float cy, float r, float w, uint32_t c, float alpha)
{
    const int x0 = (int)fmaxf((float)t->x0, floorf(cx - r - w - 1)), x1 = (int)fminf((float)t->x1, ceilf(cx + r + w + 1));
    const int y0 = (int)fmaxf((float)t->y0, floorf(cy - r - w - 1)), y1 = (int)fminf((float)t->y1, ceilf(cy + r + w + 1));
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            const float cov = w * 0.5f + 0.5f - fabsf(sqrtf(dx * dx + dy * dy) - r);
            if (cov > 0.0f) {
                blend(t, x, y, c, (cov > 1.0f ? 1.0f : cov) * alpha);
            }
        }
    }
}

static void disc(const target_t *t, float cx, float cy, float r, uint32_t c, float alpha)
{
    const int x0 = (int)fmaxf((float)t->x0, floorf(cx - r - 1)), x1 = (int)fminf((float)t->x1, ceilf(cx + r + 1));
    const int y0 = (int)fmaxf((float)t->y0, floorf(cy - r - 1)), y1 = (int)fminf((float)t->y1, ceilf(cy + r + 1));
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            const float cov = r + 0.5f - sqrtf(dx * dx + dy * dy);
            if (cov > 0.0f) {
                blend(t, x, y, c, (cov > 1.0f ? 1.0f : cov) * alpha);
            }
        }
    }
}

/* ---------- text ------------------------------------------------------------ */

int ps_radar_text_width(const char *text)
{
    return (int)strlen(text) * ps_font_label.advance;
}

static void glyph_trend(const target_t *t, int x, int y, const ps_font_t *f, bool up, uint32_t c, float alpha)
{
    /* Small filled triangle in the glyph cell (the font has no arrows). */
    const float cx = (float)x + f->advance * 0.5f, mid = (float)y + f->ascent * 0.62f;
    const float h = 3.5f, w = 3.2f;
    for (int yy = (int)(mid - h - 1); yy <= (int)(mid + h + 1); ++yy) {
        for (int xx = (int)(cx - w - 1); xx <= (int)(cx + w + 1); ++xx) {
            const float py = (float)yy + 0.5f - mid, px = fabsf((float)xx + 0.5f - cx);
            const float k = up ? (py + h) / (2.0f * h) : (h - py) / (2.0f * h); /* 0 at tip */
            const float cov = fminf(fminf(k * w - px + 0.5f, 1.0f), fminf(h - fabsf(py) + 0.5f, 1.0f));
            if (k >= 0.0f && k <= 1.0f && cov > 0.0f) {
                blend(t, xx, yy, c, cov * alpha);
            }
        }
    }
}

static void text(const target_t *t, const ps_font_t *f, int x, int y, const char *s, uint32_t c, float alpha)
{
    for (; *s; ++s, x += f->advance) {
        if (x >= t->x1 || y >= t->y1 || y + f->height <= t->y0) {
            return;
        }
        if (x + f->advance <= t->x0) {
            continue;
        }
        if (*s == TREND_UP || *s == TREND_DOWN) {
            glyph_trend(t, x, y, f, *s == TREND_UP, c, alpha);
            continue;
        }
        const unsigned ch = (unsigned char)*s;
        if (ch < f->first || ch > f->last || ch == ' ') {
            continue;
        }
        const uint8_t *g = f->bitmap + (size_t)(ch - f->first) * f->advance * f->height;
        for (int gy = 0; gy < f->height; ++gy) {
            for (int gx = 0; gx < f->advance; ++gx) {
                const uint8_t a = g[gy * f->advance + gx];
                if (a) {
                    blend(t, x + gx, y + gy, c, a * (alpha / 255.0f));
                }
            }
        }
    }
}

/* ---------- glyph sprites --------------------------------------------------- */

/* Airliner silhouette from the mockup (units ~1 px, nose up). */
static const float PLANE_PTS[][2] = {
    {0, -9}, {1.4f, -6.5f}, {1.5f, -2.2f}, {8.5f, 2}, {8.5f, 3.6f}, {1.5f, 1.6f}, {1.1f, 5.6f},
    {3.6f, 7.6f}, {3.6f, 8.8f}, {0, 7.9f}, {-3.6f, 8.8f}, {-3.6f, 7.6f}, {-1.1f, 5.6f},
    {-1.5f, 1.6f}, {-8.5f, 3.6f}, {-8.5f, 2}, {-1.5f, -2.2f}, {-1.4f, -6.5f},
};
#define PLANE_N (sizeof(PLANE_PTS) / sizeof(PLANE_PTS[0]))
#define GLYPH_SCALE 1.15f

static bool inside_plane(float x, float y)
{
    bool in = false;
    for (unsigned i = 0, j = PLANE_N - 1; i < PLANE_N; j = i++) {
        const float xi = PLANE_PTS[i][0], yi = PLANE_PTS[i][1], xj = PLANE_PTS[j][0], yj = PLANE_PTS[j][1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) {
            in = !in;
        }
    }
    return in;
}

static bool inside_heli(float x, float y)
{
    /* Rotor disc outline + body + tail boom. */
    const float body = (x * x) / (3.2f * 3.2f) + ((y + 1.0f) * (y + 1.0f)) / (6.0f * 6.0f);
    const bool boom = fabsf(x) < 0.8f && y > 3.0f && y < 10.0f;
    const bool fin = y > 8.5f && y < 10.0f && fabsf(x) < 3.0f;
    return body <= 1.0f || boom || fin;
}

static void build_sprites(ps_radar_t *r)
{
    for (int kind = 0; kind < SPR_KINDS; ++kind) {
        for (int rot = 0; rot < SPR_ROT; ++rot) {
            const float a = (float)rot * 10.0f * DEG2RAD, c = cosf(a), s = sinf(a);
            uint8_t *fill = r->fill[kind][rot];
            for (int y = 0; y < SPR; ++y) {
                for (int x = 0; x < SPR; ++x) {
                    int hits = 0;
                    for (int sy = 0; sy < 4; ++sy) {
                        for (int sx = 0; sx < 4; ++sx) {
                            /* Screen sample -> glyph space (rotate back). */
                            const float px = ((float)x + (sx + 0.5f) / 4.0f - SPR / 2.0f) / GLYPH_SCALE;
                            const float py = ((float)y + (sy + 0.5f) / 4.0f - SPR / 2.0f) / GLYPH_SCALE;
                            const float gx = px * c + py * s, gy = -px * s + py * c;
                            hits += kind ? inside_heli(gx, gy) : inside_plane(gx, gy);
                        }
                    }
                    fill[y * SPR + x] = (uint8_t)(hits * 255 / 16);
                }
            }
            /* Halo: 1.5 px dilation of the fill for contrast over trails/rings. */
            uint8_t *halo = r->halo[kind][rot];
            for (int y = 0; y < SPR; ++y) {
                for (int x = 0; x < SPR; ++x) {
                    int m = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int xx = x + dx, yy = y + dy;
                            if (xx >= 0 && yy >= 0 && xx < SPR && yy < SPR) {
                                const int v = fill[yy * SPR + xx] * ((dx && dy) ? 3 : 4) / 4;
                                m = v > m ? v : m;
                            }
                        }
                    }
                    halo[y * SPR + x] = (uint8_t)m;
                }
            }
        }
    }
}

static void sprite_at(const ps_radar_t *r, const target_t *t, float cx, float cy, float heading_deg, int kind,
                      bool halo_on, uint32_t c, float alpha)
{
    const int rot = ((int)floorf(heading_deg / 10.0f + 0.5f) % SPR_ROT + SPR_ROT) % SPR_ROT;
    const int ox = (int)floorf(cx - SPR / 2.0f + 0.5f), oy = (int)floorf(cy - SPR / 2.0f + 0.5f);
    if (ox >= t->x1 || oy >= t->y1 || ox + SPR <= t->x0 || oy + SPR <= t->y0) {
        return;
    }
    const uint8_t *fill = r->fill[kind][rot], *halo = r->halo[kind][rot];
    const float scale = halo_on ? 1.0f : 0.0f;
    for (int y = 0; y < SPR; ++y) {
        for (int x = 0; x < SPR; ++x) {
            const uint8_t h = halo[y * SPR + x];
            if (h && scale > 0.0f) {
                blend(t, ox + x, oy + y, COL_HALO, h * (0.75f / 255.0f));
            }
            const uint8_t f = fill[y * SPR + x];
            if (f) {
                blend(t, ox + x, oy + y, c, f * (alpha / 255.0f));
            }
        }
    }
}

static void sprite(const ps_radar_t *r, const target_t *t, const ps_item_t *it, uint32_t c, float alpha)
{
    /* Ground traffic: fill only, so taxiing aircraft stay quiet. */
    sprite_at(r, t, it->x, it->y, it->heading_deg, (it->flags & PS_ITEM_ROTOR) ? 1 : 0,
              !(it->flags & PS_ITEM_GROUND), c, alpha);
}

/* ---------- background ------------------------------------------------------ */

float ps_radar_ring_step(float range_nm)
{
    const float want = range_nm / 4.0f;
    float best = RING_STEPS[0];
    for (size_t i = 1; i < sizeof(RING_STEPS) / sizeof(RING_STEPS[0]); ++i) {
        if (fabsf(RING_STEPS[i] - want) < fabsf(best - want)) {
            best = RING_STEPS[i];
        }
    }
    return best;
}

static void format_nm(char *out, float v)
{
    /* "2.5", "10", "0.5": no printf on the render path. */
    const int tenths = (int)(v * 10.0f + 0.5f);
    char tmp[8];
    int n = 0;
    int whole = tenths / 10;
    do {
        tmp[n++] = (char)('0' + whole % 10);
        whole /= 10;
    } while (whole && n < 6);
    int k = 0;
    while (n) {
        out[k++] = tmp[--n];
    }
    if (tenths % 10) {
        out[k++] = '.';
        out[k++] = (char)('0' + tenths % 10);
    }
    out[k] = '\0';
}

void ps_radar_bake(ps_radar_t *r, const ps_radar_view_t *v, const ps_map_airport_t *aps, unsigned n_aps)
{
    const target_t t = {(uint8_t *)r->bg, PS_RADAR_SIZE * 2, 0, 0, PS_RADAR_SIZE, PS_RADAR_SIZE, false};
    const float cx = PS_RADAR_SIZE / 2.0f, cy = v->center_y;
    const uint16_t bg = to565(COL_BG), dot = to565(COL_DOT);
    for (int y = 0; y < PS_RADAR_SIZE; ++y) {
        for (int x = 0; x < PS_RADAR_SIZE; ++x) {
            const bool d = (x % DOT_PITCH) == DOT_PITCH / 2 && (y % DOT_PITCH) == DOT_PITCH / 2;
            r->bg[y * PS_RADAR_SIZE + x] = d ? dot : bg;
        }
    }
    /* Airports and runways (below the rings). */
    for (unsigned i = 0; i < n_aps; ++i) {
        const ps_map_airport_t *a = &aps[i];
        const float ax = a->x - cx, ay = a->y - cy;
        if (ax * ax + ay * ay > PS_RADAR_RING_PX * PS_RADAR_RING_PX) {
            continue;   /* beyond the range ring: it would show in a screen corner */
        }
        if (a->rwy_dx != 0.0f || a->rwy_dy != 0.0f) {
            line(&t, a->x - a->rwy_dx, a->y - a->rwy_dy, a->x + a->rwy_dx, a->y + a->rwy_dy, 2.5f, COL_RWY, 1.0f);
        } else {
            disc(&t, a->x, a->y, 2.0f, COL_RWY, 1.0f);
        }
        if (a->label) {
            text(&t, &ps_font_small, (int)a->x + 7, (int)a->y + 4, a->icao, COL_APTXT, 1.0f);
        }
    }
    /* Compass mode: faint wedge (about 40 deg) toward the direction faced. */
    if (v->wedge) {
        const uint16_t wc = to565(COL_WEDGE);
        for (int y = (int)(cy - PS_RADAR_RING_PX); y < (int)cy; ++y) {
            if (y < 0) {
                continue;
            }
            const float dy = cy - (float)y, half = dy * 0.364f;    /* tan(20 deg) */
            for (int x = (int)(cx - half); x <= (int)(cx + half); ++x) {
                const float dx = (float)x - cx;
                if (x >= 0 && x < PS_RADAR_SIZE && dx * dx + dy * dy <= PS_RADAR_RING_PX * PS_RADAR_RING_PX &&
                    r->bg[y * PS_RADAR_SIZE + x] == bg) {
                    r->bg[y * PS_RADAR_SIZE + x] = wc;
                }
            }
        }
    }
    /* Range rings: dashed inner rings, solid outer ring, distance labels at 45 deg. */
    const float step = ps_radar_ring_step(v->range_nm), px_nm = PS_RADAR_RING_PX / v->range_nm;
    for (float nm = step; nm < v->range_nm - 1e-3f; nm += step) {
        const float rr = nm * px_nm;
        const int dashes = (int)(2.0f * 3.14159265f * rr / 7.0f);
        for (int k = 0; k < dashes; ++k) {
            const float a0 = (float)k * 7.0f / rr, a1 = a0 + 2.0f / rr;
            line(&t, cx + rr * cosf(a0), cy + rr * sinf(a0), cx + rr * cosf(a1), cy + rr * sinf(a1), 1.0f, COL_RING, 1.0f);
        }
    }
    ring(&t, cx, cy, PS_RADAR_RING_PX, 1.0f, COL_OUTER, 1.0f);
    for (float nm = step; nm <= v->range_nm + 1e-3f; nm += step) {
        char lab[8];
        format_nm(lab, nm);
        const float rr = nm * px_nm;
        text(&t, &ps_font_small, (int)(cx + rr * 0.7071f) + 3, (int)(cy - rr * 0.7071f) - 14, lab, COL_RINGTXT, 1.0f);
    }
    /* Compass ticks and cardinal letters, rotated with the map. */
    for (int d = 0; d < 360; d += 10) {
        const float a = ((float)d - v->rotation_deg) * DEG2RAD, s = sinf(a), c = cosf(a);
        const float r0 = PS_RADAR_RING_PX, r1 = r0 + ((d % 30) ? TICK_MINOR : TICK_MAJOR);
        line(&t, cx + s * r0, cy - c * r0, cx + s * r1, cy - c * r1, (d % 90) ? 1.0f : 2.0f,
             d == 0 ? COL_AMBER : COL_TICK, 1.0f);
    }
    static const char CARD[4] = {'N', 'E', 'S', 'W'};
    for (int k = 0; k < 4; ++k) {
        const float a = ((float)k * 90.0f - v->rotation_deg) * DEG2RAD, rr = PS_RADAR_RING_PX + 18.0f;
        const float x = cx + sinf(a) * rr, y = cy - cosf(a) * rr;
        const char s[2] = {CARD[k], '\0'};
        if (y > 24.0f && y < PS_RADAR_SIZE - 20.0f) {
            text(&t, &ps_font_label, (int)(x - ps_font_label.advance / 2.0f), (int)(y - ps_font_label.ascent * 0.6f),
                 s, k == 0 ? COL_AMBER : COL_CARD, 1.0f);
        }
    }
    /* Home marker. */
    ring(&t, cx, cy, HOME_R, 2.0f, COL_AMBER, 1.0f);
    disc(&t, cx, cy, 1.6f, COL_AMBER, 1.0f);
}

/* ---------- overlay --------------------------------------------------------- */

void ps_radar_render(const ps_radar_t *r, const ps_scene_t *scene, const esp_gsp_canvas_surface_t *surface)
{
    const target_t t = {surface->pixels, surface->stride_bytes, surface->x, surface->y,
                        surface->x + surface->width, surface->y + surface->height,
                        surface->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB888
                       };
    /* 1. Background copy. */
    for (int y = t.y0; y < t.y1; ++y) {
        uint8_t *dst = t.pixels + (size_t)(y - t.y0) * t.stride;
        const uint16_t *src = r->bg + (size_t)y * PS_RADAR_SIZE + t.x0;
        if (!t.rgb888) {
            memcpy(dst, src, (size_t)(t.x1 - t.x0) * 2);
        } else {
            for (int x = 0; x < t.x1 - t.x0; ++x) {
                const uint32_t c = from565(src[x]);
                dst[x * 3] = (uint8_t)(c >> 16);
                dst[x * 3 + 1] = (uint8_t)(c >> 8);
                dst[x * 3 + 2] = (uint8_t)c;
            }
        }
    }
    if (!scene) {
        return;
    }
    /* 2. Trails (selected aircraft keeps the full trail, others the last few points). */
    for (unsigned i = 0; i < scene->count; ++i) {
        const ps_item_t *it = &scene->items[i];
        const bool sel = it->flags & PS_ITEM_SELECTED;
        const uint32_t c = sel ? COL_AMBER : it->color;
        const float alpha = sel ? 0.6f : ((it->flags & PS_ITEM_STALE) ? 0.10f : 0.28f);
        for (unsigned k = 1; k < it->trail_count; ++k) {
            line(&t, it->trail[k - 1][0], it->trail[k - 1][1], it->trail[k][0], it->trail[k][1],
                 sel ? 2.0f : 1.2f, c, alpha);
        }
    }
    /* 3. Aircraft glyphs, emergency pulse and selection ring. */
    const float pulse = (float)(scene->phase_ms % 900u) / 900.0f;
    for (unsigned i = 0; i < scene->count; ++i) {
        const ps_item_t *it = &scene->items[i];
        const bool emerg = it->flags & PS_ITEM_EMERGENCY;
        if (emerg) {
            ring(&t, it->x, it->y, 10.0f + pulse * 16.0f, 2.0f, COL_RED, 1.0f - pulse);
        }
        if (it->flags & PS_ITEM_SELECTED) {
            ring(&t, it->x, it->y, 15.0f, 2.0f, COL_AMBER, 1.0f);
        }
        sprite(r, &t, it, emerg ? COL_RED : it->color, (it->flags & PS_ITEM_STALE) ? 0.35f : 1.0f);
    }
    /* 4. Datablocks. */
    for (unsigned i = 0; i < scene->count; ++i) {
        const ps_item_t *it = &scene->items[i];
        if (!(it->flags & PS_ITEM_LABEL)) {
            continue;
        }
        const bool sel = it->flags & PS_ITEM_SELECTED, emerg = it->flags & PS_ITEM_EMERGENCY;
        const float a = (it->flags & PS_ITEM_STALE) ? 0.4f : 1.0f;
        text(&t, &ps_font_label, it->label_x, it->label_y - 2, it->line1,
             sel ? COL_AMBER : (emerg ? 0xFF6060u : COL_INK), 0.95f * a);
        text(&t, &ps_font_small, it->label_x, it->label_y - 2 + PS_LABEL_LINE_H, it->line2,
             sel ? COL_AMBER : it->color, 0.9f * a);
    }
}

/* ---------- look-up dial ------------------------------------------------------ */

#define COL_DIAL_BG   0x080C10u   /* exact in RGB565, = look box bg */
#define COL_DIAL_RIM  0x1D2A35u
#define COL_DIAL_EL   0x141F28u
#define COL_DIAL_TICK 0x3A4652u
#define COL_DIAL_TXT  0x7C8794u

void ps_radar_dial_render(const ps_radar_t *r, const ps_dial_t *d, const esp_gsp_canvas_surface_t *surface)
{
    const target_t t = {surface->pixels, surface->stride_bytes, surface->x, surface->y,
                        surface->x + surface->width, surface->y + surface->height,
                        surface->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB888
                       };
    const uint16_t bg565 = to565(COL_DIAL_BG);
    for (int y = t.y0; y < t.y1; ++y) {
        uint8_t *row = t.pixels + (size_t)(y - t.y0) * t.stride;
        for (int x = 0; x < t.x1 - t.x0; ++x) {
            if (t.rgb888) {
                row[x * 3] = (uint8_t)(COL_DIAL_BG >> 16);
                row[x * 3 + 1] = (uint8_t)(COL_DIAL_BG >> 8);
                row[x * 3 + 2] = (uint8_t)COL_DIAL_BG;
            } else {
                memcpy(row + x * 2, &bg565, 2);
            }
        }
    }
    const float c = PS_DIAL_SIZE / 2.0f, R = c - 8.0f;
    /* Rim = horizon, inner rings = 30 and 60 degrees, centre = overhead. */
    ring(&t, c, c, R, 2.0f, COL_DIAL_RIM, 1.0f);
    ring(&t, c, c, R * 2.0f / 3.0f, 1.0f, COL_DIAL_EL, 1.0f);
    ring(&t, c, c, R / 3.0f, 1.0f, COL_DIAL_EL, 1.0f);
    for (int i = 0; i < 12; ++i) {
        const float a = (float)i * 30.0f * DEG2RAD, s = sinf(a), k = cosf(a);
        line(&t, c + s * (R - 6.0f), c - k * (R - 6.0f), c + s * R, c - k * R, i % 3 ? 1.0f : 2.0f,
             i == 0 ? COL_AMBER : COL_DIAL_TICK, 1.0f);
    }
    text(&t, &ps_font_small, (int)c - ps_font_small.advance / 2, (int)(c - R + 8.0f), "N", COL_DIAL_TXT, 1.0f);
    if (d && d->valid) {
        const float el = d->elev_deg < 0.0f ? 0.0f : (d->elev_deg > 90.0f ? 90.0f : d->elev_deg);
        const float rr = R * (1.0f - el / 90.0f), a = d->rel_brg_deg * DEG2RAD;
        const float x = c + sinf(a) * rr, y = c - cosf(a) * rr;
        /* Dashed sight line from the observer to the aircraft. */
        const float len = rr, ux = len > 0.5f ? (x - c) / len : 0.0f, uy = len > 0.5f ? (y - c) / len : 0.0f;
        for (float s0 = 0.0f; s0 < len - 8.0f; s0 += 6.0f) {
            const float s1 = fminf(s0 + 3.0f, len - 8.0f);
            line(&t, c + ux * s0, c + uy * s0, c + ux * s1, c + uy * s1, 1.0f, COL_AMBER, 0.5f);
        }
        const bool below = d->elev_deg < 0.0f;
        sprite_at(r, &t, x, y, d->heading_deg, d->rotor ? 1 : 0, true, below ? COL_DIAL_TICK : COL_AMBER, 1.0f);
    }
    disc(&t, c, c, 2.5f, COL_INK, 1.0f);
}

ps_radar_t *ps_radar_create(void)
{
    ps_radar_t *r = calloc(1, sizeof(*r));
    if (!r) {
        return NULL;
    }
    r->bg = malloc((size_t)PS_RADAR_SIZE * PS_RADAR_SIZE * sizeof(uint16_t));
    if (!r->bg) {
        free(r);
        return NULL;
    }
    build_sprites(r);
    return r;
}

void ps_radar_destroy(ps_radar_t *r)
{
    if (r) {
        free(r->bg);
        free(r);
    }
}
