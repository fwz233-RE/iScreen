#ifndef ISCREEN_ART_FORMAT_H
#define ISCREEN_ART_FORMAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool iscreen_art_decompress(const uint8_t *input, size_t input_size, uint8_t *output, size_t output_size);

#ifdef __cplusplus
}
#endif

#endif
