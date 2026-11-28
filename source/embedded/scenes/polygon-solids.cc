/* Native ports of Studio library/pieces/{rotating-cube,icosahedron,octahedron,
 * pyramid,rotating-dodecahedron,cylinder,rotating-star}.js. Geometry, face order, palettes,
 * projection, lighting and animation follow those sources. Immutable object
 * vertices and outward normals replace construction and normalization per frame.
 * No frame data or animation sequences are stored. Triangle hot loops use float;
 * dodecahedron edges retain JS precision to resolve shared-edge depth ties.
 *
 * MIT License
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "iscreen_scene.h"
#include <algorithm>
#include <cmath>

namespace {
struct Vec { float x, y, z; };
struct Face { uint8_t count; uint8_t ids[32]; Vec normal; uint8_t family; };
struct Mesh {
    const Vec *vertices;
    const Face *faces;
    const uint32_t *palette;
    unsigned vertex_count, face_count, cols, rows;
    float distance, scale, y_offset;
};
enum Kind { Cube, Icosahedron, Octahedron, Pyramid, Dodecahedron, Cylinder };
// Each program advertises only its actual cell/depth storage requirement.
// The largest scene is 64x32; vertices live briefly on the render stack.
template<unsigned N> struct State {
    iscreen_scene_cell_t cells[N];
    float depth[N];
};
// Object-space geometry and palettes evaluated from the original JS constructors.
// rotating-cube.js SHA-256: ff3ce6d58a63bd18b31ae7a185e806349b6c696e6db0841eb5fafc8f9a155a14
constexpr Vec vertices_0[] = {
    {-1.000000000f,-1.000000000f,-1.000000000f},
    {1.000000000f,-1.000000000f,-1.000000000f},
    {1.000000000f,1.000000000f,-1.000000000f},
    {-1.000000000f,1.000000000f,-1.000000000f},
    {-1.000000000f,-1.000000000f,1.000000000f},
    {1.000000000f,-1.000000000f,1.000000000f},
    {1.000000000f,1.000000000f,1.000000000f},
    {-1.000000000f,1.000000000f,1.000000000f}
};
constexpr Face faces_0[] = {
    {4,{0,1,2,3},{0.000000000f,0.000000000f,-1.000000000f},0},
    {4,{4,5,6,7},{0.000000000f,0.000000000f,1.000000000f},0},
    {4,{0,1,5,4},{0.000000000f,-1.000000000f,0.000000000f},0},
    {4,{2,3,7,6},{0.000000000f,1.000000000f,0.000000000f},0},
    {4,{1,2,6,5},{1.000000000f,0.000000000f,0.000000000f},0},
    {4,{0,3,7,4},{-1.000000000f,0.000000000f,0.000000000f},0}
};
constexpr uint32_t palette_0[] = {0x0d1b2e,0x132c4a,0x193d65,0x204f81,0x2c659c,0x397bb7,0x4e93cf,0x6baee4,0x88c9fa,0xa8dbff,0xc9e9ff,0xeaf7ff,0xf5fbff};
// icosahedron.js SHA-256: b69f2d335e2e54bae081155e3f61824d9e0d17e572111b5d36ae97d56c07f844
constexpr Vec vertices_1[] = {
    {0.000000000f,-0.5257311121f,-0.8506508084f},
    {-0.5257311121f,-0.8506508084f,0.000000000f},
    {-0.8506508084f,0.000000000f,-0.5257311121f},
    {0.000000000f,-0.5257311121f,0.8506508084f},
    {-0.5257311121f,0.8506508084f,0.000000000f},
    {0.8506508084f,0.000000000f,-0.5257311121f},
    {0.000000000f,0.5257311121f,-0.8506508084f},
    {0.5257311121f,-0.8506508084f,0.000000000f},
    {-0.8506508084f,0.000000000f,0.5257311121f},
    {0.000000000f,0.5257311121f,0.8506508084f},
    {0.5257311121f,0.8506508084f,0.000000000f},
    {0.8506508084f,0.000000000f,0.5257311121f}
};
constexpr Face faces_1[] = {
    {3,{0,1,2},{-0.5773502692f,-0.5773502692f,-0.5773502692f},0},
    {3,{0,1,7},{0.000000000f,-0.9341723590f,-0.3568220898f},0},
    {3,{0,2,6},{-0.3568220898f,0.000000000f,-0.9341723590f},0},
    {3,{0,5,6},{0.3568220898f,0.000000000f,-0.9341723590f},0},
    {3,{0,5,7},{0.5773502692f,-0.5773502692f,-0.5773502692f},0},
    {3,{1,2,8},{-0.9341723590f,-0.3568220898f,0.000000000f},0},
    {3,{1,3,7},{0.000000000f,-0.9341723590f,0.3568220898f},0},
    {3,{1,3,8},{-0.5773502692f,-0.5773502692f,0.5773502692f},0},
    {3,{2,4,6},{-0.5773502692f,0.5773502692f,-0.5773502692f},0},
    {3,{2,4,8},{-0.9341723590f,0.3568220898f,0.000000000f},0},
    {3,{3,7,11},{0.5773502692f,-0.5773502692f,0.5773502692f},0},
    {3,{3,8,9},{-0.3568220898f,0.000000000f,0.9341723590f},0},
    {3,{3,9,11},{0.3568220898f,0.000000000f,0.9341723590f},0},
    {3,{4,6,10},{0.000000000f,0.9341723590f,-0.3568220898f},0},
    {3,{4,8,9},{-0.5773502692f,0.5773502692f,0.5773502692f},0},
    {3,{4,9,10},{0.000000000f,0.9341723590f,0.3568220898f},0},
    {3,{5,6,10},{0.5773502692f,0.5773502692f,-0.5773502692f},0},
    {3,{5,7,11},{0.9341723590f,-0.3568220898f,0.000000000f},0},
    {3,{5,10,11},{0.9341723590f,0.3568220898f,0.000000000f},0},
    {3,{9,10,11},{0.5773502692f,0.5773502692f,0.5773502692f},0}
};
constexpr uint32_t palette_1[] = {0x062226,0x093237,0x0d4348,0x10555a,0x166c6d,0x1c8380,0x2b9c94,0x44b6a9,0x5cd0bd,0x85e1d0,0xb4f0e4,0xe3fff7,0xf2fffb};
// octahedron.js SHA-256: b6c675316d30d534a919a66cc6c04957c3ae912b228fb54b2c0e60a5776e4114
constexpr Vec vertices_2[] = {
    {1.000000000f,0.000000000f,0.000000000f},
    {-1.000000000f,0.000000000f,0.000000000f},
    {0.000000000f,1.250000000f,0.000000000f},
    {0.000000000f,-1.250000000f,0.000000000f},
    {0.000000000f,0.000000000f,1.000000000f},
    {0.000000000f,0.000000000f,-1.000000000f}
};
constexpr Face faces_2[] = {
    {3,{0,2,4},{0.6154574549f,0.4923659639f,0.6154574549f},0},
    {3,{0,2,5},{0.6154574549f,0.4923659639f,-0.6154574549f},1},
    {3,{0,3,4},{0.6154574549f,-0.4923659639f,0.6154574549f},1},
    {3,{0,3,5},{0.6154574549f,-0.4923659639f,-0.6154574549f},0},
    {3,{1,2,4},{-0.6154574549f,0.4923659639f,0.6154574549f},1},
    {3,{1,2,5},{-0.6154574549f,0.4923659639f,-0.6154574549f},0},
    {3,{1,3,4},{-0.6154574549f,-0.4923659639f,0.6154574549f},0},
    {3,{1,3,5},{-0.6154574549f,-0.4923659639f,-0.6154574549f},1}
};
constexpr uint32_t palette_2[] = {0x1a0a2e,0x2b124c,0x3d196a,0x502388,0x6735a8,0x7e46c8,0x955edf,0xac7ced,0xc39afb,0xd5b7ff,0xe6d2ff,0xf6eeff,0x0a1d2e,0x0e2d4a,0x133e65,0x185082,0x2169a1,0x2a82c0,0x409cd9,0x63b6ea,0x86d0fb,0xa9e0ff,0xcbecff,0xeef9ff,0xffffff};
// pyramid.js SHA-256: 9f5dee47468db62ec03668d90f1e4a9a1e84f5647a608b37ca79a2fe025479bd
constexpr Vec vertices_3[] = {
    {-1.000000000f,-0.7500000000f,-1.000000000f},
    {1.000000000f,-0.7500000000f,-1.000000000f},
    {1.000000000f,-0.7500000000f,1.000000000f},
    {-1.000000000f,-0.7500000000f,1.000000000f},
    {0.000000000f,1.150000000f,0.000000000f}
};
constexpr Face faces_3[] = {
    {4,{0,1,2,3},{0.000000000f,-1.000000000f,0.000000000f},0},
    {3,{0,1,4},{0.000000000f,0.4657464328f,-0.8849182224f},0},
    {3,{1,2,4},{0.8849182224f,0.4657464328f,0.000000000f},0},
    {3,{2,3,4},{0.000000000f,0.4657464328f,0.8849182224f},0},
    {3,{3,0,4},{-0.8849182224f,0.4657464328f,0.000000000f},0}
};
constexpr uint32_t palette_3[] = {0x2a1a0c,0x422913,0x59391b,0x724922,0x8e5d2a,0xa97031,0xc0853e,0xd29c50,0xe4b262,0xeec882,0xf7dca5,0xfff1c9,0xfff8e6,0x1c140c,0x2a1f14};
// rotating-dodecahedron.js SHA-256: 2fe9b6dc5816b75a6633004b09b4610b25f6ef8c5699d03e6dde9df7be58c162
constexpr Vec vertices_4[] = {
    {-1.000000000f,-1.000000000f,-1.000000000f},
    {-1.000000000f,-1.000000000f,1.000000000f},
    {-1.000000000f,1.000000000f,-1.000000000f},
    {-1.000000000f,1.000000000f,1.000000000f},
    {1.000000000f,-1.000000000f,-1.000000000f},
    {1.000000000f,-1.000000000f,1.000000000f},
    {1.000000000f,1.000000000f,-1.000000000f},
    {1.000000000f,1.000000000f,1.000000000f},
    {0.000000000f,-0.6180339887f,-1.618033989f},
    {-0.6180339887f,-1.618033989f,0.000000000f},
    {-1.618033989f,0.000000000f,-0.6180339887f},
    {0.000000000f,-0.6180339887f,1.618033989f},
    {-0.6180339887f,1.618033989f,0.000000000f},
    {1.618033989f,0.000000000f,-0.6180339887f},
    {0.000000000f,0.6180339887f,-1.618033989f},
    {0.6180339887f,-1.618033989f,0.000000000f},
    {-1.618033989f,0.000000000f,0.6180339887f},
    {0.000000000f,0.6180339887f,1.618033989f},
    {0.6180339887f,1.618033989f,0.000000000f},
    {1.618033989f,0.000000000f,0.6180339887f}
};
constexpr Face faces_4[] = {
    {5,{4,15,9,0,8},{0.000000000f,-0.8506508084f,-0.5257311121f},0},
    {5,{14,8,0,10,2},{-0.5257311121f,0.000000000f,-0.8506508084f},0},
    {5,{0,9,1,16,10},{-0.8506508084f,-0.5257311121f,0.000000000f},0},
    {5,{18,6,14,2,12},{0.000000000f,0.8506508084f,-0.5257311121f},0},
    {5,{11,17,3,16,1},{-0.5257311121f,0.000000000f,0.8506508084f},1},
    {5,{13,19,5,15,4},{0.8506508084f,-0.5257311121f,0.000000000f},1},
    {5,{15,5,11,1,9},{0.000000000f,-0.8506508084f,0.5257311121f},1},
    {5,{6,13,4,8,14},{0.5257311121f,0.000000000f,-0.8506508084f},1},
    {5,{3,12,2,10,16},{-0.8506508084f,0.5257311121f,0.000000000f},2},
    {5,{7,18,12,3,17},{0.000000000f,0.8506508084f,0.5257311121f},2},
    {5,{5,19,7,17,11},{0.5257311121f,0.000000000f,0.8506508084f},2},
    {5,{19,13,6,18,7},{0.8506508084f,0.5257311121f,0.000000000f},2}
};
constexpr uint32_t palette_4[] = {0x0b1a2a,0x102f48,0x164566,0x1f618b,0x2a80b1,0x449fd1,0x6fbeeb,0x9adaff,0xc4eaff,0xeffaff,0x1e0d06,0x401a0a,0x62270f,0x8c3d19,0xb95724,0xda753a,0xef9759,0xffb77c,0xffd4ae,0xfff0e0,0x0c1e10,0x14391c,0x1c5329,0x28753b,0x359850,0x52b86d,0x7fd593,0xa9ecb7,0xccf6d5,0xf0fff2,0xffffff,0xc9d6e3};
// cylinder.js SHA-256: 8f9f895d69072ee8286944d453a3c542326be092b9d09bee9322f0baaf335cf7
constexpr Vec vertices_5[] = {
    {0.8500000000f,1.100000000f,0.000000000f},
    {0.8336674883f,1.100000000f,0.1658267737f},
    {0.7852976026f,1.100000000f,0.3252809175f},
    {0.7067491705f,1.100000000f,0.4722346981f},
    {0.6010407640f,1.100000000f,0.6010407640f},
    {0.4722346981f,1.100000000f,0.7067491705f},
    {0.3252809175f,1.100000000f,0.7852976026f},
    {0.1658267737f,1.100000000f,0.8336674883f},
    {0.000000000f,1.100000000f,0.8500000000f},
    {-0.1658267737f,1.100000000f,0.8336674883f},
    {-0.3252809175f,1.100000000f,0.7852976026f},
    {-0.4722346981f,1.100000000f,0.7067491705f},
    {-0.6010407640f,1.100000000f,0.6010407640f},
    {-0.7067491705f,1.100000000f,0.4722346981f},
    {-0.7852976026f,1.100000000f,0.3252809175f},
    {-0.8336674883f,1.100000000f,0.1658267737f},
    {-0.8500000000f,1.100000000f,0.000000000f},
    {-0.8336674883f,1.100000000f,-0.1658267737f},
    {-0.7852976026f,1.100000000f,-0.3252809175f},
    {-0.7067491705f,1.100000000f,-0.4722346981f},
    {-0.6010407640f,1.100000000f,-0.6010407640f},
    {-0.4722346981f,1.100000000f,-0.7067491705f},
    {-0.3252809175f,1.100000000f,-0.7852976026f},
    {-0.1658267737f,1.100000000f,-0.8336674883f},
    {0.000000000f,1.100000000f,-0.8500000000f},
    {0.1658267737f,1.100000000f,-0.8336674883f},
    {0.3252809175f,1.100000000f,-0.7852976026f},
    {0.4722346981f,1.100000000f,-0.7067491705f},
    {0.6010407640f,1.100000000f,-0.6010407640f},
    {0.7067491705f,1.100000000f,-0.4722346981f},
    {0.7852976026f,1.100000000f,-0.3252809175f},
    {0.8336674883f,1.100000000f,-0.1658267737f},
    {0.8500000000f,-1.100000000f,0.000000000f},
    {0.8336674883f,-1.100000000f,0.1658267737f},
    {0.7852976026f,-1.100000000f,0.3252809175f},
    {0.7067491705f,-1.100000000f,0.4722346981f},
    {0.6010407640f,-1.100000000f,0.6010407640f},
    {0.4722346981f,-1.100000000f,0.7067491705f},
    {0.3252809175f,-1.100000000f,0.7852976026f},
    {0.1658267737f,-1.100000000f,0.8336674883f},
    {0.000000000f,-1.100000000f,0.8500000000f},
    {-0.1658267737f,-1.100000000f,0.8336674883f},
    {-0.3252809175f,-1.100000000f,0.7852976026f},
    {-0.4722346981f,-1.100000000f,0.7067491705f},
    {-0.6010407640f,-1.100000000f,0.6010407640f},
    {-0.7067491705f,-1.100000000f,0.4722346981f},
    {-0.7852976026f,-1.100000000f,0.3252809175f},
    {-0.8336674883f,-1.100000000f,0.1658267737f},
    {-0.8500000000f,-1.100000000f,0.000000000f},
    {-0.8336674883f,-1.100000000f,-0.1658267737f},
    {-0.7852976026f,-1.100000000f,-0.3252809175f},
    {-0.7067491705f,-1.100000000f,-0.4722346981f},
    {-0.6010407640f,-1.100000000f,-0.6010407640f},
    {-0.4722346981f,-1.100000000f,-0.7067491705f},
    {-0.3252809175f,-1.100000000f,-0.7852976026f},
    {-0.1658267737f,-1.100000000f,-0.8336674883f},
    {0.000000000f,-1.100000000f,-0.8500000000f},
    {0.1658267737f,-1.100000000f,-0.8336674883f},
    {0.3252809175f,-1.100000000f,-0.7852976026f},
    {0.4722346981f,-1.100000000f,-0.7067491705f},
    {0.6010407640f,-1.100000000f,-0.6010407640f},
    {0.7067491705f,-1.100000000f,-0.4722346981f},
    {0.7852976026f,-1.100000000f,-0.3252809175f},
    {0.8336674883f,-1.100000000f,-0.1658267737f}
};
constexpr Face faces_5[] = {
    {4,{0,1,33,32},{0.9951847267f,0.000000000f,0.09801714033f},0},
    {4,{1,2,34,33},{0.9569403357f,0.000000000f,0.2902846773f},0},
    {4,{2,3,35,34},{0.8819212643f,0.000000000f,0.4713967368f},1},
    {4,{3,4,36,35},{0.7730104534f,0.000000000f,0.6343932842f},1},
    {4,{4,5,37,36},{0.6343932842f,0.000000000f,0.7730104534f},0},
    {4,{5,6,38,37},{0.4713967368f,0.000000000f,0.8819212643f},0},
    {4,{6,7,39,38},{0.2902846773f,0.000000000f,0.9569403357f},1},
    {4,{7,8,40,39},{0.09801714033f,0.000000000f,0.9951847267f},1},
    {4,{8,9,41,40},{-0.09801714033f,0.000000000f,0.9951847267f},0},
    {4,{9,10,42,41},{-0.2902846773f,0.000000000f,0.9569403357f},0},
    {4,{10,11,43,42},{-0.4713967368f,0.000000000f,0.8819212643f},1},
    {4,{11,12,44,43},{-0.6343932842f,0.000000000f,0.7730104534f},1},
    {4,{12,13,45,44},{-0.7730104534f,0.000000000f,0.6343932842f},0},
    {4,{13,14,46,45},{-0.8819212643f,0.000000000f,0.4713967368f},0},
    {4,{14,15,47,46},{-0.9569403357f,0.000000000f,0.2902846773f},1},
    {4,{15,16,48,47},{-0.9951847267f,0.000000000f,0.09801714033f},1},
    {4,{16,17,49,48},{-0.9951847267f,0.000000000f,-0.09801714033f},0},
    {4,{17,18,50,49},{-0.9569403357f,0.000000000f,-0.2902846773f},0},
    {4,{18,19,51,50},{-0.8819212643f,0.000000000f,-0.4713967368f},1},
    {4,{19,20,52,51},{-0.7730104534f,0.000000000f,-0.6343932842f},1},
    {4,{20,21,53,52},{-0.6343932842f,0.000000000f,-0.7730104534f},0},
    {4,{21,22,54,53},{-0.4713967368f,0.000000000f,-0.8819212643f},0},
    {4,{22,23,55,54},{-0.2902846773f,0.000000000f,-0.9569403357f},1},
    {4,{23,24,56,55},{-0.09801714033f,0.000000000f,-0.9951847267f},1},
    {4,{24,25,57,56},{0.09801714033f,0.000000000f,-0.9951847267f},0},
    {4,{25,26,58,57},{0.2902846773f,0.000000000f,-0.9569403357f},0},
    {4,{26,27,59,58},{0.4713967368f,0.000000000f,-0.8819212643f},1},
    {4,{27,28,60,59},{0.6343932842f,0.000000000f,-0.7730104534f},1},
    {4,{28,29,61,60},{0.7730104534f,0.000000000f,-0.6343932842f},0},
    {4,{29,30,62,61},{0.8819212643f,0.000000000f,-0.4713967368f},0},
    {4,{30,31,63,62},{0.9569403357f,0.000000000f,-0.2902846773f},1},
    {4,{31,0,32,63},{0.9951847267f,0.000000000f,-0.09801714033f},1},
    {32,{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31},{0.000000000f,1.000000000f,0.000000000f},1},
    {32,{32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63},{0.000000000f,-1.000000000f,0.000000000f},1}
};
constexpr uint32_t palette_5[] = {0x2a0608,0x430a0e,0x5b0f14,0x76141a,0x941b21,0xb32228,0xcd3235,0xe34b46,0xf96458,0xff8a7e,0xffb5ab,0xffe0d8,0x2a2418,0x433b29,0x5b513b,0x76694e,0x948767,0xb3a580,0xcbbd97,0xdcd0ad,0xeee3c3,0xf6eed7,0xfaf7eb,0xffffff};
constexpr Mesh meshes[] = {
    {vertices_0,faces_0,palette_0,sizeof(vertices_0)/sizeof(Vec),sizeof(faces_0)/sizeof(Face),56,28,6.000000000f,14.00000000f,0.000000000f},
    {vertices_1,faces_1,palette_1,sizeof(vertices_1)/sizeof(Vec),sizeof(faces_1)/sizeof(Face),56,28,6.000000000f,20.00000000f,0.000000000f},
    {vertices_2,faces_2,palette_2,sizeof(vertices_2)/sizeof(Vec),sizeof(faces_2)/sizeof(Face),48,30,6.000000000f,19.00000000f,0.000000000f},
    {vertices_3,faces_3,palette_3,sizeof(vertices_3)/sizeof(Vec),sizeof(faces_3)/sizeof(Face),56,28,6.000000000f,17.00000000f,-1.000000000f},
    {vertices_4,faces_4,palette_4,sizeof(vertices_4)/sizeof(Vec),sizeof(faces_4)/sizeof(Face),64,32,7.000000000f,15.19000000f,0.000000000f},
    {vertices_5,faces_5,palette_5,sizeof(vertices_5)/sizeof(Vec),sizeof(faces_5)/sizeof(Face),56,30,6.000000000f,15.00000000f,0.000000000f}
};

Vec app(const float *m, Vec v) {
    return {m[0]*v.x + m[1]*v.y + m[2]*v.z,
            m[3]*v.x + m[4]*v.y + m[5]*v.z,
            m[6]*v.x + m[7]*v.y + m[8]*v.z};
}
// Three source rotation orders, composed once per frame rather than per vertex.
void matrix(Kind kind, float t, float *m) {
    float x, y, z;
    if (kind == Cube) { x = t*.57f+.4f; y = t*.83f; z = t*.31f; }
    else if (kind == Icosahedron) { x = .35f+t*.27f; y = t*.6f; z = 0; }
    else if (kind == Octahedron) { x = .25f+std::sin(t*.6f)*.15f; y = t*.9f; z = std::sin(t*.45f)*.12f; }
    else if (kind == Pyramid) { x = .32f+std::sin(t*.5f)*.08f; y = t*.7f; z = 0; }
    else if (kind == Dodecahedron) { x = t*.47f+.3f; y = t*.71f; z = t*.23f; }
    else { x = .5f+std::sin(t*.4f)*.35f; y = t*.9f; z = .35f+std::sin(t*.3f)*.3f; }
    const float a = std::cos(x), b = std::sin(x), c = std::cos(y), d = std::sin(y);
    const float e = std::cos(z), f = std::sin(z);
    if (kind == Cube) { // Rx * Ry * Rz
        const float v[] = {c*e,-c*f,d, a*f+b*d*e,a*e-b*d*f,-b*c, b*f-a*d*e,b*e+a*d*f,a*c};
        std::copy(v, v+9, m);
    } else if (kind == Dodecahedron) { // Rz * Ry * Rx
        const float v[] = {e*c,e*d*b-f*a,e*d*a+f*b, f*c,f*d*b+e*a,f*d*a-e*b, -d,c*b,c*a};
        std::copy(v, v+9, m);
    } else { // Rz * Rx * Ry (z=0 for icosahedron and pyramid)
        const float v[] = {e*c-f*b*d,-f*a,e*d+f*b*c, f*c+e*b*d,e*a,f*d-e*b*c, -a*d,b,a*c};
        std::copy(v, v+9, m);
    }
}
float lighting(Vec n, bool dodeca) {
    // Unit vectors from the two original source lights.
    const Vec light = dodeca ? Vec{-0.5498625515f,.6198450581f,-.5598600525f}
                            : Vec{-0.7209739723f,.5507440066f,-.4205681505f};
    const float d = n.x*light.x + n.y*light.y + n.z*light.z;
    const float rz = 2*d*n.z-light.z;
    float spec = 0;
    if (d > 0 && rz < 0) {
        const float r2 = rz*rz, r4 = r2*r2, r8 = r4*r4, r16 = r8*r8;
        spec = dodeca ? r16*r8*r2 : r16*r2; // powers 26 and 18
    }
    return dodeca ? std::min(.9f, .32f+std::max(0.0f,d)*.68f*.88f+spec*.45f)
                  : std::min(1.0f, .1f+std::max(0.0f,d)*.9f*.78f+spec*.55f*.6f);
}
template<unsigned N>
void put_z(State<N> &s, const Mesh &mesh, int x, int y, float z, iscreen_scene_cell_t cell) {
    if (x < 0 || y < 0 || x >= int(mesh.cols) || y >= int(mesh.rows)) return;
    const unsigned i = unsigned(x)+unsigned(y)*mesh.cols;
    if (z <= s.depth[i]) return;
    s.depth[i] = z;
    s.cells[i] = cell;
}
template<unsigned N>
void triangle(State<N> &s, const Mesh &mesh, Vec a, Vec b, Vec c, iscreen_scene_cell_t cell) {
    const float area = (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
    if (std::abs(area) < 1e-6f) return;
    const int x0 = std::max(0, int(std::floor(std::min(a.x,std::min(b.x,c.x)))));
    const int x1 = std::min(int(mesh.cols)-1, int(std::ceil(std::max(a.x,std::max(b.x,c.x)))));
    const int y0 = std::max(0, int(std::floor(std::min(a.y,std::min(b.y,c.y)))));
    const int y1 = std::min(int(mesh.rows)-1, int(std::ceil(std::max(a.y,std::max(b.y,c.y)))));
    const float inv = 1/area;
    // Reciprocal hoisted out of the cell loop; preserve the source's -0.02
    // barycentric tolerance, fan order and strict larger-depth-wins rule.
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        const float px = x+.5f, py = y+.5f;
        const float w0 = ((b.x-px)*(c.y-py)-(b.y-py)*(c.x-px))*inv;
        const float w1 = ((c.x-px)*(a.y-py)-(c.y-py)*(a.x-px))*inv;
        const float w2 = 1-w0-w1;
        if (w0 < -.02f || w1 < -.02f || w2 < -.02f) continue;
        put_z(s,mesh,x,y,w0*a.z+w1*b.z+w2*c.z,cell);
    }
}
struct EdgePoint { double x, y, z; };
// Dodecahedron faces share independently drawn edges. JS keeps projected
// endpoints and comparisons in double while storing depth in Float32Array.
// These few edge samples need that precision to preserve the winning colour.
template<unsigned N>
void dodeca_segment(State<N> &s, const Mesh &mesh, EdgePoint a, EdgePoint b, uint32_t rgb) {
    const double dx = b.x-a.x, dy = b.y-a.y;
    const int steps = std::max(1, int(std::ceil(std::max(std::abs(dx),std::abs(dy))*1.5)));
    const double angle = std::atan2(dy*2,dx);
    const uint32_t ch = std::abs(std::sin(angle)) < .38 ? 0x2500 :
                        std::abs(std::cos(angle)) < .38 ? 0x2502 :
                        (dx > 0) == (dy > 0) ? 0x2572 : 0x2571;
    const iscreen_scene_cell_t cell = {rgb,iscreen_scene_ink(ch)};
    for (int i = 0; i <= steps; ++i) {
        const double f = double(i)/steps, z = a.z+(b.z-a.z)*f+.01;
        const int x = int(std::floor(a.x+dx*f)), y = int(std::floor(a.y+dy*f));
        if (x < 0 || y < 0 || x >= int(mesh.cols) || y >= int(mesh.rows)) continue;
        const unsigned index = unsigned(x)+unsigned(y)*mesh.cols;
        if (z > s.depth[index]) { s.depth[index] = float(z); s.cells[index] = cell; }
    }
}
template<unsigned N>
void segment(State<N> &s, const Mesh &mesh, Vec a, Vec b, uint32_t rgb, float bias) {
    const float dx = b.x-a.x, dy = b.y-a.y;
    const int steps = std::max(1, int(std::ceil(std::max(std::abs(dx),std::abs(dy))*1.5f)));
    // Equivalent to slopeChar's abs(sin/cos(atan2(2dy,dx))) thresholds.
    const float len2 = dx*dx+4*dy*dy;
    const uint32_t ch = 4*dy*dy < .1444f*len2 ? 0x2500 :
                        dx*dx < .1444f*len2 ? 0x2502 :
                        (dx > 0) == (dy > 0) ? 0x2572 : 0x2571;
    const iscreen_scene_cell_t cell = {rgb,iscreen_scene_ink(ch)};
    for (int i = 0; i <= steps; ++i) {
        const float f = float(i)/steps;
        put_z(s,mesh,int(std::floor(a.x+dx*f)),int(std::floor(a.y+dy*f)),a.z+(b.z-a.z)*f+bias,cell);
    }
}
template<Kind K, unsigned N>
void reset(void *p) {
    State<N> &s = *static_cast<State<N> *>(p);
    for (unsigned i = 0; i < N; ++i) { s.cells[i] = {ISCREEN_SCENE_EMPTY,0}; s.depth[i] = -INFINITY; }
}
template<Kind K, unsigned N>
bool render(void *p, uint32_t time_us, uint8_t *grid) {
    State<N> &s = *static_cast<State<N> *>(p);
    const Mesh &mesh = meshes[K];
    reset<K,N>(p);
    if (K == Dodecahedron) {
        const float ink = iscreen_scene_ink(0x2591);
        for (unsigned y = 0; y < mesh.rows; ++y) for (unsigned x = 0; x < mesh.cols; ++x) {
            const float dx = (float(x)-mesh.cols*.5f)/mesh.cols;
            const float dy = (float(y)-mesh.rows*.5f)/mesh.rows*.6f;
            if (dx*dx+dy*dy > .36f*.36f) s.cells[x+y*mesh.cols] = {mesh.palette[0],ink};
        }
    }
    if (K == Pyramid) {
        const float sy = mesh.rows*.5f-1+.95f*mesh.scale*.5f+2.2f;
        for (int y = int(std::floor(sy-2)); y <= sy+2; ++y) for (unsigned x = 0; x < mesh.cols; ++x) {
            const float dx = (x+.5f-mesh.cols*.5f)/20, dy = (y+.5f-sy)/2.4f;
            const float d2 = dx*dx+dy*dy;
            if (d2 < 1 && y >= 0 && y < int(mesh.rows))
                s.cells[x+unsigned(y)*mesh.cols] = {mesh.palette[d2 < .36f ? 14 : 13],iscreen_scene_ink(d2 < .36f ? 0x2592 : 0x2591)};
        }
    }
    float m[9];
    matrix(K,time_us/1000000.0f,m);
    Vec projected[64];
    EdgePoint edge_points[K == Dodecahedron ? 20 : 1];
    if (K == Dodecahedron) {
        const double t = time_us/1000000.0;
        const double a = std::cos(t*.47+.3), b = std::sin(t*.47+.3);
        const double c = std::cos(t*.71), d = std::sin(t*.71);
        const double e = std::cos(t*.23), f = std::sin(t*.23);
        const double dm[] = {e*c,e*d*b-f*a,e*d*a+f*b,f*c,f*d*b+e*a,f*d*a-e*b,-d,c*b,c*a};
        const double phi = (1+std::sqrt(5.0))/2, q = 1/phi;
        for (unsigned i = 0; i < 20; ++i) {
            const Vec v = mesh.vertices[i];
            const auto exact = [phi,q](float value) -> double {
                if (std::abs(value) > 1.5f) return value < 0 ? -phi : phi;
                if (std::abs(value) > .5f && std::abs(value) < .7f) return value < 0 ? -q : q;
                return value;
            };
            const double x = exact(v.x), y = exact(v.y), z = exact(v.z);
            const double vx = dm[0]*x+dm[1]*y+dm[2]*z;
            const double vy = dm[3]*x+dm[4]*y+dm[5]*z;
            const double vz = dm[6]*x+dm[7]*y+dm[8]*z;
            const double k = 7/(vz+7);
            edge_points[i] = {32+vx*k*15.5*.98,16-vy*k*15.5*.5*.98,k};
        }
    }
    for (unsigned i = 0; i < mesh.vertex_count; ++i) {
        const Vec v = app(m,mesh.vertices[i]);
        const float k = mesh.distance/(v.z+mesh.distance);
        projected[i] = {mesh.cols*.5f+v.x*k*mesh.scale,
                        mesh.rows*.5f+mesh.y_offset-v.y*k*mesh.scale*.5f,k};
    }
    constexpr char ramp[] = ":-=+*#%@@@";
    for (unsigned f = 0; f < mesh.face_count; ++f) {
        const Face &face = mesh.faces[f];
        const Vec n = app(m,face.normal);
        if (K == Dodecahedron && n.z > .02f) continue;
        const float l = lighting(n,K == Dodecahedron);
        const unsigned color = K == Dodecahedron ? face.family*10+std::min(8,int((.1f+l*.9f)*9.4f))
                                               : face.family*12+std::min(11,int((.2f+l*.8f)*12));
        const uint32_t ch = K == Dodecahedron ? (l < .2f ? 0x2591 : l < .42f ? 0x2592 : l < .68f ? 0x2593 : 0x2588)
                                             : uint32_t(ramp[std::min(9,int((.12f+l*.88f)*10))]);
        const iscreen_scene_cell_t cell = {mesh.palette[color],iscreen_scene_ink(ch)};
        for (unsigned i = 1; i+1 < face.count; ++i)
            triangle(s,mesh,projected[face.ids[0]],projected[face.ids[i]],projected[face.ids[i+1]],cell);
        if (K == Pyramid || K == Dodecahedron) {
            const uint32_t edge = mesh.palette[K == Pyramid ? 12 : l > .5f ? 30 : 31];
            for (unsigned i = 0; i < face.count; ++i) {
                if (K == Dodecahedron)
                    dodeca_segment(s,mesh,edge_points[face.ids[i]],edge_points[face.ids[(i+1)%face.count]],edge);
                else
                    segment(s,mesh,projected[face.ids[i]],projected[face.ids[(i+1)%face.count]],edge,.012f);
            }
        }
    }
    const iscreen_scene_tone_t tone = {mesh.cols,mesh.rows,false,0,0,0,-1,0,0};
    iscreen_scene_halftone(s.cells,&tone,grid);
    return true;
}

namespace star {
constexpr unsigned cols = 56, rows = 30;
constexpr uint32_t palette[] = {
    0x2a1800, 0x472a00, 0x643c00, 0x825001, 0xa16707, 0xc07e0d,
    0xd9971b, 0xeab030, 0xfbca45, 0xffda6c, 0xffe89a, 0xfff6c8,
};
constexpr Mesh screen = {nullptr, nullptr, palette, 22, 30, cols, rows, 6, 17, 0};
struct State {
    ::State<cols * rows> scene;
    Vec vertices[22];
    Vec normals[30];
};

void face_indices(int wedge, int side, int (&ids)[4]) {
    const int next = (wedge + 1) % 10;
    if (side == 0) { ids[0] = 20; ids[1] = wedge; ids[2] = next; }
    else if (side == 1) { ids[0] = 21; ids[1] = 10 + next; ids[2] = 10 + wedge; }
    else { ids[0] = wedge; ids[1] = next; ids[2] = 10 + next; ids[3] = 10 + wedge; }
}

void reset(void *memory) {
    State &s = *static_cast<State *>(memory);
    for (int i = 0; i < 10; ++i) {
        const double angle = double(i) / 10 * 6.28318530717958647692;
        const double radius = i % 2 ? 0.46 : 1.15;
        const float x = float(std::sin(angle) * radius), y = float(std::cos(angle) * radius);
        s.vertices[i] = {x, y, -0.26f};
        s.vertices[10 + i] = {x, y, 0.26f};
    }
    s.vertices[20] = {0, 0, -0.48f};
    s.vertices[21] = {0, 0, 0.48f};
    for (int i = 0; i < 10; ++i) for (int side = 0; side < 3; ++side) {
        int ids[4];
        face_indices(i, side, ids);
        const Vec a = s.vertices[ids[0]], b = s.vertices[ids[1]], c = s.vertices[ids[2]];
        const Vec ab = {b.x - a.x, b.y - a.y, b.z - a.z};
        const Vec ac = {c.x - a.x, c.y - a.y, c.z - a.z};
        const Vec n = {ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z, ab.x * ac.y - ab.y * ac.x};
        const float orientation = n.x * a.x + n.y * a.y + n.z * a.z;
        const float factor = (orientation < 0 ? -1.0f : 1.0f) / std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        s.normals[i * 3 + side] = {n.x * factor, n.y * factor, n.z * factor};
    }
}

bool render(void *memory, uint32_t us, uint8_t *out) {
    State &s = *static_cast<State *>(memory);
    std::fill_n(s.scene.cells, cols * rows, iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0});
    std::fill_n(s.scene.depth, cols * rows, -INFINITY);
    const float t = us / 1000000.0f, phase = t * 0.9f + 1.4f;
    const float yaw = phase - 0.42f * std::sin(2 * phase), pitch = std::sin(t * 0.7f) * 0.25f;
    const float cx = std::cos(pitch), sx = std::sin(pitch), cy = std::cos(yaw), sy = std::sin(yaw);
    const float rotation[] = {cy, 0, sy, sx * sy, cx, -sx * cy, -cx * sy, sx, cx * cy};
    Vec projected[22];
    for (int i = 0; i < 22; ++i) {
        const Vec v = app(rotation, s.vertices[i]);
        const float depth = screen.distance / (v.z + screen.distance);
        projected[i] = {cols * 0.5f + v.x * depth * screen.scale,
                        rows * 0.5f - v.y * depth * screen.scale * 0.5f, depth};
    }
    constexpr char ramp[] = ":-=+*#%@@@";
    for (int i = 0; i < 10; ++i) for (int side = 0; side < 3; ++side) {
        int ids[4];
        face_indices(i, side, ids);
        const float shade = lighting(app(rotation, s.normals[i * 3 + side]), false);
        const int color = std::min(11, int((0.2f + shade * 0.8f) * 12));
        const int glyph = std::min(9, int((0.12f + shade * 0.88f) * 10));
        const iscreen_scene_cell_t cell = {palette[color], iscreen_scene_ink(ramp[glyph])};
        triangle(s.scene, screen, projected[ids[0]], projected[ids[1]], projected[ids[2]], cell);
        if (side == 2) triangle(s.scene, screen, projected[ids[0]], projected[ids[2]], projected[ids[3]], cell);
    }
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.scene.cells, &tone, out);
    return true;
}
}
} // namespace

extern "C" const iscreen_scene_program_t iscreen_scene_rotating_star =
    {"rotating-star", sizeof(star::State), star::reset, star::render};
extern "C" const iscreen_scene_program_t iscreen_scene_rotating_cube =
    {"rotating-cube",sizeof(State<56*28>),reset<Cube,56*28>,render<Cube,56*28>};
extern "C" const iscreen_scene_program_t iscreen_scene_icosahedron =
    {"icosahedron",sizeof(State<56*28>),reset<Icosahedron,56*28>,render<Icosahedron,56*28>};
extern "C" const iscreen_scene_program_t iscreen_scene_octahedron =
    {"octahedron",sizeof(State<48*30>),reset<Octahedron,48*30>,render<Octahedron,48*30>};
extern "C" const iscreen_scene_program_t iscreen_scene_pyramid =
    {"pyramid",sizeof(State<56*28>),reset<Pyramid,56*28>,render<Pyramid,56*28>};
extern "C" const iscreen_scene_program_t iscreen_scene_rotating_dodecahedron =
    {"rotating-dodecahedron",sizeof(State<64*32>),reset<Dodecahedron,64*32>,render<Dodecahedron,64*32>};
extern "C" const iscreen_scene_program_t iscreen_scene_cylinder =
    {"cylinder",sizeof(State<56*30>),reset<Cylinder,56*30>,render<Cylinder,56*30>};
