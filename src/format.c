#include "internal.h"
#include <ctype.h>
#include <limits.h>

static_assert(CHAR_BIT == 8, "wrack needs 8-bit bytes");

bool wr_fail(wr_error *error, const char *format, ...) {
    if (error) {
        va_list args;
        va_start(args, format);
        vsnprintf(error->message, sizeof(error->message), format, args);
        va_end(args);
    }
    return false;
}
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (unsigned)p[1] << 8); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static bool bmp(wr_document *d, wr_error *e) {
    const uint8_t *b = d->bytes;
    if (d->size < 26) return wr_fail(e, "truncated BMP header");
    size_t dib = le32(b + 14), start = le32(b + 10), header;
    if (ckd_add(&header, dib, 14) || header > d->size || start < header || start > d->size)
        return wr_fail(e, "invalid BMP pixel offset or DIB length");
    size_t width, height, bits, colors = 0, extra = 0;
    uint32_t compression = 0;
    if (dib == 12) {
        width = le16(b + 18); height = le16(b + 20); bits = le16(b + 24);
        if (le16(b + 22) != 1) return wr_fail(e, "invalid BMP planes");
        if (bits <= 8) colors = (size_t)1 << bits;
        if (ckd_mul(&extra, colors, 3)) return wr_fail(e, "BMP palette overflow");
    } else if (dib == 40 || dib == 52 || dib == 56 || dib == 108 || dib == 124) {
        uint32_t w = le32(b + 18), h = le32(b + 22);
        if (!w || w > INT32_MAX || !h || h == UINT32_C(0x80000000))
            return wr_fail(e, "invalid BMP dimensions");
        width = w; height = h > INT32_MAX ? (size_t)(UINT32_MAX - h) + 1 : h;
        bits = le16(b + 28); compression = le32(b + 30);
        if (le16(b + 26) != 1) return wr_fail(e, "invalid BMP planes");
        if (compression != 0 && compression != 3 && compression != 6)
            return wr_fail(e, "compressed BMP: use an uncompressed bitmap, --offset, or --unsafe");
        if (compression && bits != 16 && bits != 32)
            return wr_fail(e, "invalid BMP bitfields depth");
        if (compression == 6 && dib == 52) return wr_fail(e, "BMP alpha mask missing");
        colors = le32(b + 46);
        if (bits <= 8) {
            if (!colors) colors = (size_t)1 << bits;
            if (colors > ((size_t)1 << bits)) return wr_fail(e, "invalid BMP palette size");
        }
        if (ckd_mul(&extra, colors, 4)) return wr_fail(e, "BMP palette overflow");
        if (dib == 40 && compression) {
            if (ckd_add(&extra, extra, compression == 6 ? 16 : 12)) return wr_fail(e, "BMP mask overflow");
        }
    } else return wr_fail(e, "unsupported BMP DIB header (%zu bytes); use --offset or --unsafe", dib);
    if (!width || !height || !(bits == 1 || bits == 4 || bits == 8 || bits == 16 || bits == 24 || bits == 32))
        return wr_fail(e, "unsupported BMP dimensions or pixel depth");
    if (ckd_add(&header, header, extra) || start < header) return wr_fail(e, "BMP pixels overlap palette/masks");
    size_t stride, length, end;
    if (ckd_mul(&stride, width, bits) || ckd_add(&stride, stride, 31)) return wr_fail(e, "BMP row overflow");
    stride = (stride / 32) * 4;
    if (ckd_mul(&length, stride, height) || ckd_add(&end, start, length) || end > d->size)
        return wr_fail(e, "truncated BMP pixels");
    uint32_t declared = le32(b + 2);
    if (declared && (declared < end || declared > d->size)) return wr_fail(e, "invalid BMP file size");
    if (dib == 124) {
        size_t profile = le32(b + 126), plen = le32(b + 130), pend;
        if (plen && (ckd_add(&profile, profile, 14) || ckd_add(&pend, profile, plen) ||
                     pend > d->size || (profile < end && pend > start)))
            return wr_fail(e, "invalid or overlapping BMP color profile");
    }
    d->begin = start; d->end = end;
    snprintf(d->format, sizeof(d->format), "BMP/%zu", bits);
    return true;
}
static bool wave(wr_document *d, wr_error *e) {
    size_t limit;
    if (ckd_add(&limit, le32(d->bytes + 4), 8) || limit > d->size || limit < 12)
        return wr_fail(e, "truncated RIFF container");
    bool found = false, format = false;
    for (size_t p = 12; p < limit;) {
        if (limit - p < 8) return wr_fail(e, "truncated WAV chunk header");
        size_t n = le32(d->bytes + p + 4), end;
        if (ckd_add(&end, p + 8, n) || end > limit) return wr_fail(e, "truncated WAV chunk");
        if (!memcmp(d->bytes + p, "fmt ", 4)) {
            if (n < 16 || format) return wr_fail(e, "invalid WAV format chunk");
            format = true;
        }
        if (!memcmp(d->bytes + p, "data", 4)) {
            if (found) return wr_fail(e, "multiple WAV data chunks need an explicit --offset");
            found = true; d->begin = p + 8; d->end = end;
        }
        if (ckd_add(&p, end, n & 1) || p > limit) return wr_fail(e, "missing WAV chunk padding");
    }
    if (!found || !format) return wr_fail(e, "WAV needs fmt and data chunks");
    snprintf(d->format, sizeof(d->format), "WAV");
    return true;
}
static bool pnm_number(const uint8_t *b, size_t size, size_t *p, size_t *value) {
    while (*p < size) {
        if (isspace(b[*p])) { ++*p; continue; }
        if (b[*p] == '#') { while (*p < size && b[*p] != '\n') ++*p; continue; }
        break;
    }
    if (*p == size || !isdigit(b[*p])) return false;
    *value = 0;
    while (*p < size && isdigit(b[*p])) {
        if (ckd_mul(value, *value, 10) || ckd_add(value, *value, b[(*p)++] - '0')) return false;
    }
    return true;
}
static bool pnm(wr_document *d, wr_error *e) {
    size_t p = 2, w, h, max, n, end;
    if (!pnm_number(d->bytes, d->size, &p, &w) || !pnm_number(d->bytes, d->size, &p, &h) ||
        !pnm_number(d->bytes, d->size, &p, &max) || !w || !h || !max || max > 65535 ||
        p == d->size || !isspace(d->bytes[p])) return wr_fail(e, "invalid binary PGM/PPM header");
    /* Exactly one separator: a pixel can itself be whitespace or '#'. */
    ++p;
    if (ckd_mul(&n, w, h) || ckd_mul(&n, n, d->bytes[1] == '6' ? 3 : 1) ||
        ckd_mul(&n, n, max > 255 ? 2 : 1) || ckd_add(&end, p, n) || end > d->size)
        return wr_fail(e, "truncated PGM/PPM pixels");
    d->begin = p; d->end = end;
    snprintf(d->format, sizeof(d->format), "%s", d->bytes[1] == '6' ? "PPM" : "PGM");
    return true;
}
bool wr_document_init(wr_document *d, uint8_t *bytes, size_t size, wr_guard guard, wr_error *e) {
    if (!d || (!bytes && size)) return wr_fail(e, "invalid document buffer");
    *d = (wr_document){.bytes = bytes, .size = size, .end = size};
    if (guard.mode == WR_UNSAFE) { strcpy(d->format, "RAW/UNSAFE"); return true; }
    if (guard.mode == WR_OFFSET) {
        if (guard.offset > size) return wr_fail(e, "offset exceeds file size");
        d->begin = guard.offset; strcpy(d->format, "RAW/OFFSET"); return true;
    }
    if (guard.mode != WR_AUTO) return wr_fail(e, "invalid protection mode");
    if (size >= 2 && !memcmp(bytes, "BM", 2)) return bmp(d, e);
    if (size >= 12 && !memcmp(bytes, "RIFF", 4) && !memcmp(bytes + 8, "WAVE", 4)) return wave(d, e);
    if (size >= 3 && bytes[0] == 'P' && (bytes[1] == '5' || bytes[1] == '6') && isspace(bytes[2])) return pnm(d, e);
    return wr_fail(e, "unrecognized format: specify --offset BYTES or --unsafe (BMP, WAV, PGM/PPM are automatic)");
}
