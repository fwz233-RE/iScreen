/* Bounded raw DEFLATE decoder for scene assets (RFC 1951). */
#include "asset-inflate.h"

#define MAX_BITS 15U
#define LITERAL_CODES 288U
#define DISTANCE_CODES 32U

typedef struct {
    const uint8_t *src;
    size_t size;
    size_t pos;
    unsigned int bits;
    unsigned int available;
} bit_reader_t;

/* Symbols sorted by code length, then by symbol number. Counts and symbols
 * need only 16 bits; even the fixed literal alphabet has just 288 entries. */
typedef struct {
    uint16_t count[MAX_BITS + 1U];
    uint16_t symbol[LITERAL_CODES];
} huffman_t;

static bool read_bits(bit_reader_t *reader, unsigned int count, unsigned int *value)
{
    /* All callers request at most 16 bits. Never prefetch beyond that request,
     * so the final byte position also gives an exact stream length check. */
    while (reader->available < count) {
        if (reader->pos == reader->size) return false;
        reader->bits |= (unsigned int)reader->src[reader->pos++] << reader->available;
        reader->available += 8U;
    }
    *value = reader->bits & ((1U << count) - 1U);
    reader->bits >>= count;
    reader->available -= count;
    return true;
}

static bool build_tree(huffman_t *tree, const uint8_t *lengths,
                       unsigned int size, bool code_length_tree)
{
    uint16_t offset[MAX_BITS + 1U];
    unsigned int used = 0;
    int remaining = 1;

    if (size > LITERAL_CODES) return false;
    for (unsigned int i = 0; i <= MAX_BITS; ++i) tree->count[i] = 0;
    for (unsigned int i = 0; i < size; ++i) {
        if (lengths[i] > MAX_BITS) return false;
        ++tree->count[lengths[i]];
        if (lengths[i] != 0) ++used;
    }
    /* Reject oversubscribed trees. RFC/zlib allow an incomplete literal or
     * distance tree only for one symbol of length one (or empty distances).
     * Code-length alphabets must be complete. Empty distances fail if used. */
    for (unsigned int bits = 1; bits <= MAX_BITS; ++bits) {
        remaining = remaining * 2 - tree->count[bits];
        if (remaining < 0) return false;
    }
    if (remaining != 0 &&
        (code_length_tree || (used != 0 && (used != 1 || tree->count[1] != 1)))) {
        return false;
    }
    offset[1] = 0;
    for (unsigned int bits = 1; bits < MAX_BITS; ++bits) {
        offset[bits + 1U] = (uint16_t)(offset[bits] + tree->count[bits]);
    }
    for (unsigned int i = 0; i < size; ++i) {
        if (lengths[i] != 0) tree->symbol[offset[lengths[i]]++] = (uint16_t)i;
    }
    return true;
}

static bool read_symbol(bit_reader_t *reader, const huffman_t *tree,
                        unsigned int *symbol)
{
    unsigned int code = 0, first = 0, index = 0, bit;

    /* Huffman codes arrive most-significant bit first, unlike other fields.
     * Canonical intervals avoid a large lookup table or pointer tree. */
    for (unsigned int length = 1; length <= MAX_BITS; ++length) {
        if (!read_bits(reader, 1, &bit)) return false;
        code = (code << 1) | bit;
        if (code >= first && code - first < tree->count[length]) {
            *symbol = tree->symbol[index + code - first];
            return true;
        }
        index += tree->count[length];
        first = (first + tree->count[length]) << 1;
    }
    return false;
}

static bool read_trees(bit_reader_t *reader, huffman_t *literal,
                       huffman_t *distance, bool fixed)
{
    static const uint8_t order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    uint8_t lengths[LITERAL_CODES + DISTANCE_CODES];
    unsigned int literals, distances, codes, value;

    if (fixed) {
        for (unsigned int i = 0; i < LITERAL_CODES; ++i) {
            lengths[i] = (uint8_t)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
        }
        for (unsigned int i = 0; i < DISTANCE_CODES; ++i) {
            lengths[LITERAL_CODES + i] = 5;
        }
        literals = LITERAL_CODES;
        distances = DISTANCE_CODES;
    } else {
        if (!read_bits(reader, 5, &value)) return false;
        literals = value + 257U;
        if (literals > 286U) return false;
        if (!read_bits(reader, 5, &value)) return false;
        distances = value + 1U;
        if (!read_bits(reader, 4, &value)) return false;
        codes = value + 4U;
        for (unsigned int i = 0; i < 19; ++i) lengths[i] = 0;
        for (unsigned int i = 0; i < codes; ++i) {
            if (!read_bits(reader, 3, &value)) return false;
            lengths[order[i]] = (uint8_t)value;
        }
        /* Reuse the literal table for the temporary code-length alphabet. */
        if (!build_tree(literal, lengths, 19, true)) return false;
        for (unsigned int i = 0; i < literals + distances;) {
            unsigned int repeat, extra, length;
            if (!read_symbol(reader, literal, &value)) return false;
            if (value < 16) {
                lengths[i++] = (uint8_t)value;
                continue;
            }
            if (value == 16) {
                if (i == 0) return false;
                length = lengths[i - 1U];
                repeat = 3;
                extra = 2;
            } else if (value == 17 || value == 18) {
                length = 0;
                repeat = value == 17 ? 3U : 11U;
                extra = value == 17 ? 3U : 7U;
            } else {
                return false;
            }
            if (!read_bits(reader, extra, &value)) return false;
            repeat += value;
            if (repeat > literals + distances - i) return false;
            while (repeat-- != 0) lengths[i++] = (uint8_t)length;
        }
    }
    if (lengths[256] == 0) return false; /* Every block needs an end code. */
    return build_tree(literal, lengths, literals, false) &&
           build_tree(distance, lengths + literals, distances, false);
}

static bool compressed_block(bit_reader_t *reader, const huffman_t *literal,
                             const huffman_t *distance, uint8_t *dst,
                             size_t outlen, size_t *written)
{
    static const uint16_t length_base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const uint8_t length_extra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const uint16_t distance_base[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577
    };
    static const uint8_t distance_extra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    unsigned int symbol, extra;

    for (;;) {
        if (!read_symbol(reader, literal, &symbol)) return false;
        if (symbol < 256) {
            if (*written == outlen) return false;
            dst[(*written)++] = (uint8_t)symbol;
        } else if (symbol == 256) {
            return true;
        } else {
            size_t length, back;
            if (symbol > 285) return false;
            symbol -= 257U;
            if (!read_bits(reader, length_extra[symbol], &extra)) return false;
            length = length_base[symbol] + extra;
            if (!read_symbol(reader, distance, &symbol) || symbol >= 30) return false;
            if (!read_bits(reader, distance_extra[symbol], &extra)) return false;
            back = distance_base[symbol] + extra;
            if (back > *written || length > outlen - *written) return false;
            /* Forward copy deliberately supports overlapping LZ77 matches. */
            while (length-- != 0) {
                dst[*written] = dst[*written - back];
                ++*written;
            }
        }
    }
}

bool iscreen_scene_inflate(const uint8_t *src, size_t inlen,
                           uint8_t *dst, size_t outlen)
{
    bit_reader_t reader = {src, inlen, 0, 0, 0};
    huffman_t literal, distance;
    size_t written = 0;
    unsigned int final, type;

    if (src == NULL || (dst == NULL && outlen != 0)) return false;
    do {
        if (!read_bits(&reader, 1, &final) || !read_bits(&reader, 2, &type)) return false;
        if (type == 0) {
            unsigned int length, complement;
            reader.bits = 0; /* Stored blocks start on the next byte boundary. */
            reader.available = 0;
            if (!read_bits(&reader, 16, &length) ||
                !read_bits(&reader, 16, &complement) ||
                (length ^ complement) != 65535U) return false;
            if (length > reader.size - reader.pos || length > outlen - written) return false;
            for (unsigned int i = 0; i < length; ++i) dst[written++] = src[reader.pos++];
        } else if (type == 1 || type == 2) {
            if (!read_trees(&reader, &literal, &distance, type == 1) ||
                !compressed_block(&reader, &literal, &distance, dst, outlen, &written)) {
                return false;
            }
        } else {
            return false;
        }
    } while (final == 0);
    return written == outlen && reader.pos == inlen;
}
