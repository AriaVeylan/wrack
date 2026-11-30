#include "internal.h"
#include <ctype.h>
#include <errno.h>

bool wr_parse_position(const char *text, wr_position *p, wr_error *e) {
    if (!*text || isspace((unsigned char)*text) || *text=='-') return wr_fail(e,"expected bytes, %%, ms, s, or smpl");
    errno=0; char *end; double value=strtod(text,&end);
    if (errno || end==text || !isfinite(value) || value<0) return wr_fail(e,"invalid location");
    wr_unit unit;
    if (!*end || !strcmp(end,"b")) unit=WR_BYTES;
    else if (!strcmp(end,"%")) unit=WR_PERCENT;
    else if (!strcmp(end,"smpl")) unit=WR_SAMPLES;
    else if (!strcmp(end,"ms")) unit=WR_MILLISECONDS;
    else if (!strcmp(end,"s")) unit=WR_SECONDS;
    else return wr_fail(e,"units: bytes (b), percent (%%), milliseconds (ms), seconds (s), samples (smpl)");
    *p=(wr_position){value,unit};
    wr_position checked;
    /* Validate syntax without imposing a particular document's duration. */
    if (unit==WR_PERCENT && value>100) return wr_fail(e,"percentage exceeds 100");
    if ((unit==WR_BYTES || unit==WR_SAMPLES) && floor(value)!=value) return wr_fail(e,"byte/sample count must be integral");
    return unit==WR_BYTES ? wr_capture_position(*p,WR_U8,1,&checked,e) : true;
}
bool wr_capture_position(wr_position p, wr_codec codec, double rate, wr_position *captured, wr_error *e) {
    if (!isfinite(p.value) || p.value<0 || p.unit<WR_BYTES || p.unit>WR_SECONDS)
        return wr_fail(e,"invalid range endpoint");
    if (p.unit==WR_PERCENT) {
        if (p.value>100) return wr_fail(e,"percentage exceeds 100");
        *captured=p; return true;
    }
    long double value=p.value;
    if (p.unit==WR_BYTES || p.unit==WR_SAMPLES) {
        if (floorl(value)!=value) return wr_fail(e,"byte/sample count must be integral");
    }
    if (p.unit!=WR_BYTES) {
        if (codec<WR_ULAW || codec>WR_S16BE || !isfinite(rate) || rate<1 || rate>768000)
            return wr_fail(e,"invalid codec/rate for time selection");
        if (p.unit==WR_MILLISECONDS) value=value*rate/1000;
        else if (p.unit==WR_SECONDS) value*=rate;
        /* Compensate for decimal rounding at exact sample boundaries. */
        if (p.unit!=WR_SAMPLES) value=floorl(value+1e-9L);
        value*=wr_codec_width(codec);
    }
    long double maximum=sizeof(size_t)<8 ? (long double)SIZE_MAX : 0x1.fffffffffffffp52L;
    if (!isfinite(value) || value>maximum) return wr_fail(e,"location exceeds supported byte range");
    *captured=(wr_position){(double)value,WR_BYTES}; return true;
}
bool wr_resolve_position(wr_position p, size_t length, size_t *value, wr_error *e) {
    wr_position checked;
    if (p.unit!=WR_BYTES && p.unit!=WR_PERCENT) return wr_fail(e,"range must capture time/sample units first");
    if (!wr_capture_position(p,WR_U8,1,&checked,e)) return false;
    if (p.unit==WR_PERCENT) *value=(size_t)((long double)length*p.value/100);
    else {
        if ((long double)p.value>(long double)length) return wr_fail(e,"location exceeds data region (%zu bytes)",length);
        *value=(size_t)p.value;
    }
    return true;
}
