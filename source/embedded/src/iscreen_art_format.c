#include "iscreen_art_format.h"

#include <string.h>

// A raw LZ4 block stores an extra byte sequence for lengths of 15 or more.
static bool read_length(const uint8_t **input, const uint8_t *end, size_t *length)
{
    if (*length != 15U) return true;
    unsigned int next;
    do {
        if (*input == end || *length > SIZE_MAX - 255U) return false;
        next = *(*input)++;
        *length += next;
    } while (next == 255U);
    return true;
}

bool iscreen_art_decompress(const uint8_t *input, size_t input_size, uint8_t *output, size_t output_size)
{
    const uint8_t *end = input + input_size;
    size_t written = 0;
    while (input < end) {
        const unsigned int token = *input++;
        size_t length = token >> 4;
        if (!read_length(&input, end, &length) || length > (size_t)(end - input) ||
            length > output_size - written) return false;
        memcpy(output + written, input, length);
        input += length;
        written += length;
        if (input == end) return written == output_size && !(token & 15U);
        if (end - input < 2) return false;
        const size_t offset = input[0] | (unsigned int)input[1] << 8;
        input += 2;
        if (!offset || offset > written || output_size - written < 4U) return false;
        length = token & 15U;
        if (!read_length(&input, end, &length) || length > output_size - written - 4U) return false;
        length += 4U;
        // Short backreferences repeat patterns and can overlap the destination.
        if (offset >= length) {
            memcpy(output + written, output + written - offset, length);
            written += length;
        } else {
            while (length--) {
                output[written] = output[written - offset];
                ++written;
            }
        }
    }
    return false;
}
