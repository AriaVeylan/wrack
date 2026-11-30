#include "internal.h"
#include <stdbit.h>

const char *wr_codec_name(wr_codec c) {
    static const char *const names[] = {"ulaw", "alaw", "u8", "s8", "s16le", "s16be"};
    return (unsigned)c < sizeof(names) / sizeof(*names) ? names[c] : "unknown";
}
bool wr_codec_parse(const char *s, wr_codec *c) {
    for (int i = WR_ULAW; i <= WR_S16BE; ++i) {
        if (!strcmp(s, wr_codec_name((wr_codec)i))) { *c = (wr_codec)i; return true; }
    }
    return false;
}
size_t wr_codec_width(wr_codec c) { return c == WR_S16LE || c == WR_S16BE ? 2 : 1; }
static int decode_ulaw(uint8_t v) {
    unsigned u = (unsigned)(uint8_t)~v;
    int x = (int)(((u & 15) * 8 + 132) << ((u >> 4) & 7)) - 132;
    return u & 128 ? -x : x;
}
static int decode_alaw(uint8_t v) {
    unsigned a = v ^ 0x55, exponent = (a >> 4) & 7;
    int x = (int)((a & 15) << 4);
    if (!exponent) x += 8;
    else { x += 264; x <<= exponent - 1; }
    return a & 128 ? x : -x;
}
double wr_decode(const uint8_t *p, wr_codec c) {
    int x;
    switch (c) {
    case WR_ULAW: return decode_ulaw(*p) / 32768.0;
    case WR_ALAW: return decode_alaw(*p) / 32768.0;
    case WR_U8: return ((int)*p - 128) / 128.0;
    case WR_S8: return (*p > 127 ? (int)*p - 256 : *p) / 128.0;
    case WR_S16LE: x = (int)p[0] | (int)p[1] << 8; break;
    case WR_S16BE: x = (int)p[1] | (int)p[0] << 8; break;
    default: return 0;
    }
    return (x > 32767 ? x - 65536 : x) / 32768.0;
}
void wr_encode(uint8_t *p, wr_codec c, double value) {
    if (!isfinite(value)) value = 0;
    value = wr_clamp(value, -1, 1);
    int x = (int)lrint(wr_clamp(value * 32768, -32768, 32767));
    if (c == WR_ULAW) {
        unsigned sign = x < 0 ? 0x80 : 0;
        unsigned magnitude = (unsigned)(x < 0 ? -x : x);
        if (magnitude > 32635) magnitude = 32635;
        magnitude += 132;
        unsigned exponent = stdc_bit_width(magnitude) - 8;
        *p = (uint8_t)~(sign | exponent << 4 | ((magnitude >> (exponent + 3)) & 15));
    } else if (c == WR_ALAW) {
        unsigned mask = x >= 0 ? 0xd5 : 0x55;
        unsigned magnitude = (unsigned)(x >= 0 ? x : -x - 1);
        unsigned exponent = magnitude < 256 ? 0 : stdc_bit_width(magnitude) - 8;
        unsigned mantissa = (magnitude >> (exponent ? exponent + 3 : 4)) & 15;
        *p = (uint8_t)((exponent << 4 | mantissa) ^ mask);
    } else if (c == WR_U8 || c == WR_S8) {
        int v = (int)lrint(wr_clamp(value * 128, -128, 127));
        *p = (uint8_t)(c == WR_U8 ? v + 128 : v);
    } else {
        uint16_t v = (uint16_t)x;
        p[c == WR_S16BE ? 1 : 0] = (uint8_t)v;
        p[c == WR_S16BE ? 0 : 1] = (uint8_t)(v >> 8);
    }
}
