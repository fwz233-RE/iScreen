#include "iscreen_cards.h"
#include "iscreen_card_assets.h"
#include "asset-inflate.h"

#include <math.h>
#include <string.h>

#include "tal_api.h"
#include "tkl_memory.h"

enum {
    ARRIVE_MS = 420U,
    ICON_MS = 1850U,
    MORPH_MS = 1060U,
    EXIT_MS = 480U,
    ONE = 256,
    CENTER = ISCREEN_CARD_SIDE / 2U,
};

_Static_assert(sizeof(iscreen_card_route_t) == 12U, "iscreen_card_route_t must stay 12 bytes");

typedef struct {
    const iscreen_card_route_t *routes;
    uint16_t count;
    uint16_t source_color;
    uint16_t inks[3];
} active_morph_t;

typedef struct {
    uint16_t *pixels;
    size_t stride;
    int cosine;
    int sine;
} surface_t;

static const uint8_t radius16[16] = {0, 12, 18, 21, 25, 28, 30, 33, 35, 37, 39, 41, 43, 45, 46, 48};
static const uint8_t distance16[4][4] = {
    {0, 16, 32, 48},
    {16, 23, 36, 51},
    {32, 36, 45, 58},
    {48, 51, 58, 68},
};

static iscreen_card_route_t *static_routes;
static iscreen_digit_dot_t *digit_dots;
static iscreen_card_route_t *dynamic_routes;
static iscreen_card_route_t *custom_routes;
static active_morph_t prepared_morph;
static struct {
    uint16_t expected;
    uint16_t received;
    uint16_t hold_ms;
    uint16_t source_color;
    uint16_t inks[3];
    bool ready;
} custom_state;

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int mix_i(int from, int to, int amount)
{
    return (from * (ONE - amount) + to * amount + ONE / 2) >> 8;
}

static uint16_t mix_rgb565(uint16_t a, uint16_t b, int amount)
{
    return (uint16_t)((mix_i(a >> 11, b >> 11, amount) << 11) |
                      (mix_i((a >> 5) & 63, (b >> 5) & 63, amount) << 5) |
                       mix_i(a & 31, b & 31, amount));
}

static int start_position(unsigned int cell)
{
    return ((int)(2U * cell + 1U) * (int)ISCREEN_CARD_SIDE + 64) / 128;
}

static int track_progress(const iscreen_card_route_t *route, int progress)
{
    int time = progress - (int)route->delay;
    if (time <= 0) return 0;
    if (time >= (int)route->duration) return ONE;
    return iscreen_card_ease[time * ONE / (int)route->duration];
}

static void draw_aa_dot(const surface_t *s, int x, int y, int radius, const uint16_t ink[17])
{
    int dx = x - (int)CENTER;
    int dy = y - (int)CENTER;
    int cx = ((int)CENTER * 4096 + 2048 + dx * s->cosine - dy * s->sine) >> 12;
    int cy = ((int)CENTER * 4096 + 2048 + dx * s->sine + dy * s->cosine) >> 12;
    int extent = (radius + 7) / 16;
    if (extent > 3) extent = 3;
    if (cx < extent || cy < extent || cx >= (int)ISCREEN_CARD_SIDE - extent ||
        cy >= (int)ISCREEN_CARD_SIDE - extent) {
        return;
    }
    for (int iy = -extent; iy <= extent; ++iy) {
        uint16_t *row = s->pixels + (size_t)(cy + iy) * s->stride + cx;
        const uint8_t *dist = distance16[iy < 0 ? -iy : iy];
        for (int ix = -extent; ix <= extent; ++ix) {
            int edge = radius + 8 - (int)dist[ix < 0 ? -ix : ix];
            if (edge > 0) row[ix] = ink[edge < 16 ? edge : 16];
        }
    }
}

static void render_morph(const active_morph_t *motion, iscreen_card_pose_t pose,
                         int32_t angle_tenths, bool swap_bytes,
                         uint16_t *pixels, size_t stride_pixels)
{
    if (!pixels || !motion || !motion->routes || !motion->count ||
        stride_pixels < ISCREEN_CARD_SIDE || pose.progress > ONE) {
        return;
    }
    memset(pixels, 0, ISCREEN_CARD_SIDE * stride_pixels * sizeof(*pixels));
    const int progress = pose.stage == ISCREEN_CARD_STAGE_REVEAL ? (int)pose.progress :
                         (pose.stage >= ISCREEN_CARD_STAGE_TEXT ? ONE : 0);
    int light = ONE;
    if (pose.stage == ISCREEN_CARD_STAGE_ARRIVE) light = iscreen_card_ease[pose.progress];
    if (pose.stage == ISCREEN_CARD_STAGE_EXIT) light = ONE - iscreen_card_ease[pose.progress];
    if (!light) return;

    uint16_t inks[3][17];
    for (unsigned int run = 0; run < 3U; ++run) {
        uint16_t color = mix_rgb565(motion->source_color, motion->inks[run], iscreen_card_ease[progress]);
        for (int alpha = 0; alpha <= 16; ++alpha) {
            uint16_t c = mix_rgb565(0, color, (alpha * light + 8) / 16);
            inks[run][alpha] = swap_bytes ? __builtin_bswap16(c) : c;
        }
    }
    const float radians = (float)angle_tenths * (3.14159265f / 1800.0f);
    surface_t s = {
        .pixels = pixels,
        .stride = stride_pixels,
        .cosine = (int)lroundf(cosf(radians) * 4096.0f),
        .sine = (int)lroundf(sinf(radians) * 4096.0f),
    };
    for (unsigned int i = 0; i < motion->count; ++i) {
        const iscreen_card_route_t *r = &motion->routes[i];
        const unsigned int ink_idx = r->ink < 3U ? r->ink : 0U;
        const int t = track_progress(r, progress);
        const int bend = (t * (ONE - t) + 32) >> 6;
        const int x = mix_i(start_position(r->start & 63U), r->x, t) + ((int)r->bend_x * bend + 128) / ONE;
        const int y = mix_i(start_position((r->start >> 6) & 63U), r->y, t) + ((int)r->bend_y * bend + 128) / ONE;
        const int radius = mix_i(radius16[(r->start >> 12) & 15U], r->radius, t);
        draw_aa_dot(&s, x, y, radius, inks[ink_idx]);
    }
}

bool iscreen_cards_init(void)
{
    if (static_routes) return true;
    uint8_t *blob = tkl_system_psram_malloc(ISCREEN_BLOB_RAW_BYTES);
    static_routes = tkl_system_psram_malloc(ISCREEN_TOTAL_STATIC_ROUTES * sizeof(*static_routes));
    digit_dots = tkl_system_psram_malloc(ISCREEN_TOTAL_DIGIT_DOTS * sizeof(*digit_dots));
    dynamic_routes = tkl_system_psram_malloc(ISCREEN_MAX_DYNAMIC_ROUTES * sizeof(*dynamic_routes));
    custom_routes = tkl_system_psram_malloc(ISCREEN_MAX_CUSTOM_ROUTES * sizeof(*custom_routes));
    if (!blob || !static_routes || !digit_dots || !dynamic_routes || !custom_routes) {
        if (blob) tkl_system_psram_free(blob);
        return false;
    }
    if (!iscreen_scene_inflate(iscreen_card_blob_deflate, ISCREEN_COMPRESSED_BYTES,
                               blob, ISCREEN_BLOB_RAW_BYTES)) {
        tkl_system_psram_free(blob);
        PR_ERR("iScreen: failed to inflate notification card assets");
        return false;
    }
    const size_t n = ISCREEN_TOTAL_STATIC_ROUTES;
    const uint8_t *p_cov = blob;
    const uint8_t *p_drow = p_cov + n;
    const uint8_t *p_dcol = p_drow + n;
    const uint8_t *p_dx = p_dcol + n;
    const uint8_t *p_dy = p_dx + n;
    const uint8_t *p_flags = p_dy + n;
    const uint8_t *p_rad = p_flags + n;
    const uint8_t *p_delay = p_rad + n;
    const uint8_t *p_dbx = p_delay + n;
    const uint8_t *p_dby = p_dbx + n;
    const uint8_t *p_dig = p_dby + n;

    uint8_t row = 0, col = 0, x_lo = 0, y_lo = 0, bx_u = 0, by_u = 0;
    for (size_t i = 0; i < n; ++i) {
        row = (uint8_t)((row + p_drow[i]) & 63U);
        col = (uint8_t)((col + p_dcol[i]) & 63U);
        x_lo = (uint8_t)(x_lo + p_dx[i]);
        y_lo = (uint8_t)(y_lo + p_dy[i]);
        bx_u = (uint8_t)(bx_u + p_dbx[i]);
        by_u = (uint8_t)(by_u + p_dby[i]);
        const uint8_t fl = p_flags[i];
        static_routes[i] = (iscreen_card_route_t){
            .start = (uint16_t)(((uint16_t)(p_cov[i] & 15U) << 12) | ((uint16_t)row << 6) | col),
            .x = (uint16_t)(x_lo | ((uint16_t)(fl & 1U) << 8)),
            .y = (uint16_t)(y_lo | ((uint16_t)((fl >> 1) & 1U) << 8)),
            .radius = p_rad[i],
            .ink = (uint8_t)((fl >> 2) & 3U),
            .delay = p_delay[i],
            .duration = (fl & 16U) ? 174U : 193U,
            .bend_x = (int8_t)bx_u,
            .bend_y = (int8_t)by_u,
        };
    }
    for (size_t i = 0; i < ISCREEN_TOTAL_DIGIT_DOTS; ++i) {
        digit_dots[i] = (iscreen_digit_dot_t){
            .dx = (int8_t)p_dig[i * 3U],
            .dy = (int8_t)p_dig[i * 3U + 1U],
            .radius = p_dig[i * 3U + 2U],
        };
    }
    tkl_system_psram_free(blob);
    PR_NOTICE("iScreen: inflated %u card morph routes (%u B Flash -> PSRAM)",
              (unsigned int)n, (unsigned int)ISCREEN_COMPRESSED_BYTES);
    return true;
}

static size_t build_wechat_dynamic_count(uint8_t count)
{
    const iscreen_card_template_meta_t *wechat_meta = &iscreen_card_templates[3];
    const iscreen_card_route_t *base = &static_routes[wechat_meta->offset];
    uint16_t src_starts[512];
    int8_t src_bx[512], src_by[512];
    size_t src_n = 0;
    size_t out_n = 0;

    uint16_t prev_start = UINT16_MAX;
    for (uint16_t i = 0; i < wechat_meta->count; ++i) {
        if (base[i].ink == 0U) {
            if (base[i].start != prev_start && src_n < 512U) {
                src_starts[src_n] = base[i].start;
                src_bx[src_n] = base[i].bend_x;
                src_by[src_n] = base[i].bend_y;
                ++src_n;
                prev_start = base[i].start;
            }
        } else if (out_n < ISCREEN_MAX_DYNAMIC_ROUTES) {
            dynamic_routes[out_n++] = base[i];
        }
    }
    if (!src_n) return 0;

    uint16_t tx[640], ty[640];
    uint8_t trad[640];
    size_t tgt_n = 0;
    if (count < 10U) {
        const iscreen_digit_glyph_t g = iscreen_digits[count];
        for (uint16_t i = 0; i < g.count && tgt_n < 640U; ++i) {
            const iscreen_digit_dot_t d = digit_dots[g.offset + i];
            tx[tgt_n] = (uint16_t)(110 + (int)d.dx);
            ty[tgt_n] = (uint16_t)(231 + (int)d.dy);
            trad[tgt_n] = d.radius;
            ++tgt_n;
        }
    } else {
        /* Scale hero single-digit glyphs cleanly to 62% for two-digit counts 10..99 */
        const unsigned int tens = (count / 10U) % 10U;
        const unsigned int ones = count % 10U;
        const iscreen_digit_glyph_t g1 = iscreen_digits[tens];
        const iscreen_digit_glyph_t g2 = iscreen_digits[ones];
        const int w1 = ((int)g1.width_px * 159 + 128) >> 8;
        const int w2 = ((int)g2.width_px * 159 + 128) >> 8;
        const int gap = 7;
        const int total_w = w1 + gap + w2;
        const int c1 = 104 - total_w / 2 + w1 / 2;
        const int c2 = 104 + total_w / 2 - w2 / 2;
        for (unsigned int pass = 0; pass < 2U; ++pass) {
            const iscreen_digit_glyph_t g = pass == 0U ? g1 : g2;
            const int cx = pass == 0U ? c1 : c2;
            for (uint16_t i = 0; i < g.count && tgt_n < 640U; i += 2U) {
                const iscreen_digit_dot_t d = digit_dots[g.offset + i];
                int px = cx + (((int)d.dx * 159) >> 8);
                int py = 231 + (((int)d.dy * 159) >> 8);
                int pr = ((int)d.radius * 185 + 128) >> 8;
                if (px < 36) px = 36;
                tx[tgt_n] = (uint16_t)px;
                ty[tgt_n] = (uint16_t)py;
                trad[tgt_n] = (uint8_t)(pr > 10 ? pr : 10);
                ++tgt_n;
            }
        }
    }
    if (!tgt_n) return 0;

    uint16_t xmin = tx[0], xmax = tx[0];
    for (size_t i = 1; i < tgt_n; ++i) {
        if (tx[i] < xmin) xmin = tx[i];
        if (tx[i] > xmax) xmax = tx[i];
    }
    const unsigned int xspan = xmax > xmin ? (unsigned int)(xmax - xmin) : 1U;
    const size_t pairs = src_n > tgt_n ? src_n : tgt_n;
    for (size_t i = 0; i < pairs && out_n < ISCREEN_MAX_DYNAMIC_ROUTES; ++i) {
        const size_t si = i * src_n / pairs;
        const size_t ti = i * tgt_n / pairs;
        const uint8_t delay = (uint8_t)((16U * (unsigned int)(tx[ti] - xmin)) / xspan);
        dynamic_routes[out_n++] = (iscreen_card_route_t){
            .start = src_starts[si],
            .x = tx[ti],
            .y = ty[ti],
            .radius = trad[ti],
            .ink = 0U,
            .delay = delay,
            .duration = 174U,
            .bend_x = src_bx[si],
            .bend_y = src_by[si],
        };
    }
    return out_n;
}

static size_t build_wechat_hidden_preview(void)
{
    const iscreen_card_template_meta_t *w_meta = &iscreen_card_templates[3];
    const iscreen_card_template_meta_t *m_meta = &iscreen_card_templates[5];
    const iscreen_card_route_t *w_base = &static_routes[w_meta->offset];
    const iscreen_card_route_t *m_base = &static_routes[m_meta->offset];
    uint16_t starts[1200];
    size_t src_n = 0;
    for (uint16_t i = 0; i < w_meta->count && src_n < 1200U; ++i) {
        if (i == 0 || w_base[i].start != w_base[i - 1U].start) {
            starts[src_n++] = w_base[i].start;
        }
    }
    if (!src_n || !m_meta->count) return 0;
    const size_t pairs = src_n > m_meta->count ? src_n : m_meta->count;
    size_t out_n = 0;
    for (size_t i = 0; i < pairs && out_n < ISCREEN_MAX_DYNAMIC_ROUTES; ++i) {
        const size_t si = i * src_n / pairs;
        const size_t ti = i * m_meta->count / pairs;
        iscreen_card_route_t r = m_base[ti];
        r.start = starts[si];
        dynamic_routes[out_n++] = r;
    }
    return out_n;
}

bool iscreen_cards_prepare(const iscreen_card_spec_t *spec)
{
    if (!spec || !static_routes) return false;
    if (spec->template_id == ISCREEN_CARD_CUSTOM_ID) {
        if (!custom_state.ready || !custom_state.received) return false;
        prepared_morph = (active_morph_t){
            .routes = custom_routes,
            .count = custom_state.received,
            .source_color = spec->accent_rgb565 ? spec->accent_rgb565 : custom_state.source_color,
            .inks = {custom_state.inks[0],
                     spec->accent_rgb565 ? spec->accent_rgb565 : custom_state.inks[1],
                     custom_state.inks[2]},
        };
        return true;
    }
    const unsigned int tid = spec->template_id < ISCREEN_BUILTIN_CARD_COUNT ? spec->template_id : 4U;
    const iscreen_card_template_meta_t *meta = &iscreen_card_templates[tid];
    prepared_morph = (active_morph_t){
        .routes = &static_routes[meta->offset],
        .count = meta->count,
        .source_color = meta->source_color,
        .inks = {meta->inks[0], meta->inks[1], meta->inks[2]},
    };

    if (tid == 3U && spec->count == 0U) {
        const size_t n = build_wechat_hidden_preview();
        if (n) {
            prepared_morph.routes = dynamic_routes;
            prepared_morph.count = (uint16_t)n;
            prepared_morph.inks[0] = iscreen_card_templates[5].inks[0];
            prepared_morph.inks[1] = 0x1ECEU;
            prepared_morph.inks[2] = 0U;
        }
    } else if (tid == 3U && spec->count != 3U && spec->count <= 99U) {
        const size_t n = build_wechat_dynamic_count(spec->count);
        if (n) {
            prepared_morph.routes = dynamic_routes;
            prepared_morph.count = (uint16_t)n;
        }
    } else if (tid >= 4U && spec->accent_rgb565) {
        prepared_morph.source_color = spec->accent_rgb565;
        prepared_morph.inks[1] = spec->accent_rgb565;
    }
    return true;
}

uint32_t iscreen_cards_duration_ms(uint16_t hold_ms)
{
    const uint32_t hold = hold_ms ? hold_ms : 4400U;
    return ARRIVE_MS + ICON_MS + MORPH_MS + hold + EXIT_MS;
}

iscreen_card_pose_t iscreen_cards_pose_at(uint16_t hold_ms, uint32_t elapsed_ms)
{
    const uint16_t hold = hold_ms ? hold_ms : 4400U;
    const uint16_t durations[5] = {ARRIVE_MS, ICON_MS, MORPH_MS, hold, EXIT_MS};
    for (unsigned int stage = ISCREEN_CARD_STAGE_ARRIVE; stage <= ISCREEN_CARD_STAGE_EXIT; ++stage) {
        if (elapsed_ms < durations[stage]) {
            const unsigned int progress = (stage == ISCREEN_CARD_STAGE_ICON || stage == ISCREEN_CARD_STAGE_TEXT)
                                          ? (unsigned int)ONE
                                          : (elapsed_ms * (unsigned int)ONE) / durations[stage];
            return (iscreen_card_pose_t){(uint16_t)stage, (uint16_t)progress};
        }
        elapsed_ms -= durations[stage];
    }
    return (iscreen_card_pose_t){ISCREEN_CARD_STAGE_EXIT, ONE};
}

void iscreen_cards_render_prepared(iscreen_card_pose_t pose, int32_t angle_tenths,
                                   bool swap_bytes, uint16_t *pixels, size_t stride_pixels)
{
    render_morph(&prepared_morph, pose, angle_tenths, swap_bytes, pixels, stride_pixels);
}

uint16_t iscreen_cards_demo_hold_ms(unsigned int demo_index)
{
    if (demo_index >= ISCREEN_DEMO_CARD_COUNT) return 4400U;
    return iscreen_card_templates[demo_index].default_hold_ms;
}

void iscreen_cards_render_demo(unsigned int demo_index, iscreen_card_pose_t pose,
                               int32_t angle_tenths, bool swap_bytes,
                               uint16_t *pixels, size_t stride_pixels)
{
    if (!static_routes || demo_index >= ISCREEN_DEMO_CARD_COUNT) return;
    const iscreen_card_template_meta_t *meta = &iscreen_card_templates[demo_index];
    const active_morph_t demo = {
        .routes = &static_routes[meta->offset],
        .count = meta->count,
        .source_color = meta->source_color,
        .inks = {meta->inks[0], meta->inks[1], meta->inks[2]},
    };
    render_morph(&demo, pose, angle_tenths, swap_bytes, pixels, stride_pixels);
}

bool iscreen_cards_custom_begin(uint16_t total_routes, uint16_t hold_ms,
                                uint16_t source_color, const uint16_t inks[3])
{
    if (!custom_routes || !total_routes || total_routes > ISCREEN_MAX_CUSTOM_ROUTES) return false;
    custom_state.expected = total_routes;
    custom_state.received = 0;
    custom_state.hold_ms = hold_ms ? hold_ms : 4400U;
    custom_state.source_color = source_color ? source_color : 0xFD68U;
    custom_state.inks[0] = inks[0] ? inks[0] : 0xC699U;
    custom_state.inks[1] = inks[1] ? inks[1] : custom_state.source_color;
    custom_state.inks[2] = inks[2];
    custom_state.ready = false;
    return true;
}

bool iscreen_cards_custom_append(const uint8_t *packed_routes, size_t byte_len)
{
    if (!custom_routes || !packed_routes || !byte_len || (byte_len % 12U) != 0U) return false;
    const size_t count = byte_len / 12U;
    if (custom_state.received + count > custom_state.expected) return false;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = packed_routes + i * 12U;
        uint16_t x = le16(p + 2U), y = le16(p + 4U);
        if (x >= ISCREEN_CARD_SIDE || y >= ISCREEN_CARD_SIDE) return false;
        uint8_t delay = p[8], dur = p[9];
        if (!dur || (unsigned int)delay + (unsigned int)dur > 256U) return false;
        custom_routes[custom_state.received++] = (iscreen_card_route_t){
            .start = le16(p),
            .x = x,
            .y = y,
            .radius = p[6] <= 48U ? p[6] : 48U,
            .ink = p[7] < 3U ? p[7] : 0U,
            .delay = delay,
            .duration = dur,
            .bend_x = (int8_t)p[10],
            .bend_y = (int8_t)p[11],
        };
    }
    if (custom_state.received == custom_state.expected) {
        custom_state.ready = true;
    }
    return true;
}

bool iscreen_cards_custom_ready(uint16_t *out_hold_ms)
{
    if (!custom_state.ready) return false;
    if (out_hold_ms) *out_hold_ms = custom_state.hold_ms;
    return true;
}
