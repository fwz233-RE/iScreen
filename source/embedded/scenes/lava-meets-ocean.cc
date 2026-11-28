/* Native port of ASCII Magic's lava-meets-ocean.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com).
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "pilot-scene-native.h"

namespace {
using namespace pilot;
constexpr double pi = 3.14159265358979323846;
constexpr int edge = 76, first_row = 50, flow_rows = edge + 3 - first_row;
constexpr int sky = 1, rock = 3, sea = 5;
#include "lava-meets-ocean.inc"

struct Channel {
    double outlet;
    uint8_t left[flow_rows], right[flow_rows];
};
struct State {
    Painting painting;
    uint8_t layer[N];
    Channel channels[4];
    double shore_height[150];
};

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    Painting &f = s.painting;
    f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
    if (!f.valid_background) return;
    constexpr double drift[] = {.5, -.3, .7, -.5};
    const Color glow = color(0xf86a3a);
    for (int k = 0; k < 4; ++k) {
        Channel &channel = s.channels[k];
        for (int i = 0; i < flow_rows; ++i) {
            const int y = first_row + i;
            const double x = (k % 2 ? 104 : 42) + (k > 1 ? 9 * sin((y - 50) / 9.0) : 0) +
                fbm(y / 9.0, k * 3, 2, k + 2) * 18 - 9 + (y - 50) * drift[k];
            const double width = 1 + clamp(noise(y / 5.0, k * 7, 4)) * 2.5;
            channel.left[i] = int(fmax(0, floor(x - width)));
            channel.right[i] = int(fmin(W, ceil(x + width)));
            channel.outlet = x;
            if (y % 3 != 0) continue;
            // The source limits these fixed glows to rock. The moving flow
            // rectangles lie entirely inside the distinct lava mask.
            for (int yy = y - 4; yy <= y + 4; ++yy) {
                for (int xx = int(floor(x - 4)); xx <= x + 4; ++xx) {
                    if (xx < 0 || xx >= W || s.layer[yy * W + xx] != rock) continue;
                    const double distance = hypot(xx + .5 - x, yy + .5 - y);
                    if (distance >= 4) continue;
                    const double alpha = distance == 0 ? 1 : .2 * pow(1 - distance / 4, 1.6);
                    float *pixel = f.background + (yy * W + xx) * 3;
                    pixel[0] = float(lerp(pixel[0], glow.r, alpha));
                    pixel[1] = float(lerp(pixel[1], glow.g, alpha));
                    pixel[2] = float(lerp(pixel[2], glow.b, alpha));
                }
            }
        }
    }
    for (int x = 0; x < 150; ++x) s.shore_height[x] = sin(x * .2);
}

void steam(Painting &f, double t, double outlet, int channel)
{
    for (int i = 0; i < 9; ++i) {
        const double age = fmod(t / 7 + i / 9.0 + channel * .37, 1);
        const double radius = 3 + age * 9;
        const double x = outlet + age * 22 + sin(i * 2.3 + t * .3) * 4;
        const double y = edge + 6 - age * 52;
        const Color tint = color(age < .3 ? 0xffd8b0 : 0xf8e0e4);
        const float scale = float((1 - age) * .6), inverse_radius = float(1 / radius);
        const int left = int(fmax(0, floor(x - radius * 1.3)));
        const int right = int(fmin(W - 1, floor(x + radius * 1.3)));
        const int top = int(fmax(0, floor(y - radius)));
        const int bottom = int(fmin(H - 1, floor(y + radius)));
        for (int yy = top; yy <= bottom; ++yy) {
            const float dy = (yy - float(y)) * inverse_radius;
            for (int xx = left; xx <= right; ++xx) {
                const float dx = (xx - float(x)) * (inverse_radius / 1.3f);
                const float squared = dx * dx + dy * dy;
                if (squared < 1) f.add_cell(yy * W + xx, tint, (1 - sqrtf(squared)) * scale);
            }
        }
    }
}

bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    for (int k = 0; k < 4; ++k) {
        const Channel &channel = s.channels[k];
        for (int i = 0; i < flow_rows; ++i) {
            const int y = first_row + i;
            const double pulse = sin((y - t * 7) * .45 + k * 2) * .5 + .5;
            const Color tint = color(pulse > .78 ? 0xfff4c8 : pulse > .42 ? 0xffd27a : 0xffa04a);
            for (int x = channel.left[i]; x < channel.right[i]; ++x) f.put(x, y, tint);
        }
    }
    for (int k = 0; k < 2; ++k) {
        const double x = s.channels[k].outlet;
        for (int y = edge + 3; y < edge + 9; ++y) {
            f.rect(x - 1, y, x + 2, y + 1, color(sin((y - t * 14) * .9) > 0 ? 0xfff4c8 : 0xffa04a));
        }
        for (int j = 0; j < 16; ++j) {
            const double angle = j / 16.0 * pi * 2 + t * 2, radius = 3 + sin(t * 5 + j) * 1.5;
            f.add(x + cos(angle) * radius * 1.6, edge + 10 + sin(angle) * radius * .5,
                  color(0xffffff), .75, s.layer, sea, true);
        }
    }
    for (int k = 0; k < 2; ++k) steam(f, t, s.channels[k].outlet, k);
    const double wave = fmod(t, 5) / 5, line = lerp(H - 4, edge + 7, wave);
    for (int x = 0; x < 150; ++x) {
        f.add(x, line + s.shore_height[x], color(0xffffff), wave < .8 ? .7 : (1 - wave) * 3.5,
              s.layer, sea, true);
    }
    const double flight = fmod(fmod(t / 17, 1) + 1, 1);
    for (int i = 0; i < 2; ++i) {
        const int x = roundjs(lerp(W + 12, -30, flight) + i * 5);
        const int y = roundjs(20 + sin(flight * 6) * 4 + i + sin(t * 2 + i * .7));
        const int wing = y - (sin(t * 9 + i * .7) > 0);
        const Color tint = color(0x2a2428);
        f.add(x, y, tint, 1, s.layer, sky, true);
        f.add(x - 1, wing, tint, 1, s.layer, sky, true);
        f.add(x + 1, wing, tint, 1, s.layer, sky, true);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_lava_meets_ocean = {
    "lava-meets-ocean", sizeof(State), reset, render,
};
