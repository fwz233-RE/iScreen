#ifndef ISCREEN_SCENE_ASSET_INFLATE_H
#define ISCREEN_SCENE_ASSET_INFLATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Decode one raw RFC 1951 stream into exactly outlen bytes.
 * No allocation, SDK dependencies, or shared mutable state. Buffers must not
 * overlap; src must cover inlen bytes and dst must cover outlen bytes. NULL dst
 * is allowed only for outlen == 0. Trailing bytes are rejected; unused bits in
 * the final byte are ignored as RFC 1951 padding. On failure dst may contain
 * partial output. Raw DEFLATE has no checksum: valid-but-altered data cannot
 * be detected here. Intended for trusted build-time assets.
 */
bool iscreen_scene_inflate(const uint8_t *src, size_t inlen,
                           uint8_t *dst, size_t outlen);

#ifdef __cplusplus
}
#endif

#endif
