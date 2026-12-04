// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>

#include "app_codec.h"

#define RANGE_MAX_NM 250.0f     /* both services cap the radius here */
#define NETWORK_BACKOFF_S 5u    /* no reply at all: try the other source first */
#define REFUSED_BACKOFF_S 600u  /* 401/403/404: access refused or the API moved */

int codec_source_pick(const codec_sources_t *s, uint32_t now_ms, uint32_t *wait_ms)
{
    uint32_t soonest = UINT32_MAX;
    for (int i = 0; i < CODEC_SRC_COUNT; ++i) {
        const int32_t left = (int32_t)(s->until_ms[i] - now_ms);
        if (!s->backing_off[i] || left <= 0) {
            if (wait_ms) {
                *wait_ms = 0;
            }
            return i;
        }
        if ((uint32_t)left < soonest) {
            soonest = (uint32_t)left;
        }
    }
    if (wait_ms) {
        *wait_ms = soonest;
    }
    return -1;
}

void codec_source_result(codec_sources_t *s, codec_src_t src, int http_status, uint32_t retry_after_s,
                         uint32_t now_ms)
{
    if ((unsigned)src >= CODEC_SRC_COUNT) {
        return;
    }
    uint32_t backoff_s = 0;
    if (http_status == 429 || http_status >= 500) {
        backoff_s = retry_after_s ? retry_after_s : CODEC_BACKOFF_DEFAULT_S;
        if (backoff_s > CODEC_BACKOFF_MAX_S) {
            backoff_s = CODEC_BACKOFF_MAX_S;
        }
    } else if (http_status == 0) {
        backoff_s = NETWORK_BACKOFF_S;
    } else if (http_status >= 400) {
        backoff_s = REFUSED_BACKOFF_S;
    }
    s->backing_off[src] = backoff_s != 0;
    s->until_ms[src] = now_ms + backoff_s * 1000u;
}

size_t codec_source_url(codec_src_t src, float lat_deg, float lon_deg, float range_nm, char *out, size_t cap)
{
    const double nm = range_nm > RANGE_MAX_NM ? RANGE_MAX_NM : (range_nm < 1.0f ? 1.0f : range_nm);
    int n;
    switch (src) {
    case CODEC_SRC_ADSBLOL:
        n = snprintf(out, cap, "https://api.adsb.lol/v2/lat/%.4f/lon/%.4f/dist/%.0f", (double)lat_deg,
                     (double)lon_deg, nm);
        break;
    case CODEC_SRC_ADSBFI:
        n = snprintf(out, cap, "https://opendata.adsb.fi/api/v3/lat/%.4f/lon/%.4f/dist/%.0f", (double)lat_deg,
                     (double)lon_deg, nm);
        break;
    default:
        return 0;
    }
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}

const char *codec_source_name(codec_src_t src)
{
    return src == CODEC_SRC_ADSBLOL ? "adsb.lol" : (src == CODEC_SRC_ADSBFI ? "adsb.fi" : "?");
}
