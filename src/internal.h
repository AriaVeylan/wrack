#ifndef WR_INTERNAL_H
#define WR_INTERNAL_H
#include "wrack.h"
#include <math.h>
#include <stdarg.h>
#include <stdckdint.h>
#include <stdlib.h>
#include <string.h>

#define WR_PI 3.14159265358979323846
[[gnu::format(printf, 2, 3)]]
bool wr_fail(wr_error *error, const char *format, ...);
bool wr_parse_position(const char *text, wr_position *position, wr_error *error);
bool wr_capture_position(wr_position position, wr_codec codec, double rate, wr_position *captured, wr_error *error);
bool wr_resolve_position(wr_position position, size_t length, size_t *value, wr_error *error);
typedef struct {
    wr_progress_callback callback;
    void *user;
    wr_progress value;
    size_t next;
} wr_progress_state;
/* Keep callback overhead bounded without clocks or frontend state in libwrack.
 * Frontends may further throttle painting. Endpoints are sent by wr_apply. */
static inline void wr_progress_tick(wr_progress_state *p, size_t done, size_t total) {
    if (!p || done<p->next || !total) return;
    size_t stride=total/1000;
    if (stride<4096) stride=4096;
    p->next=total-done<stride ? total : done+stride;
    p->value.fraction=(double)done/(double)total;
    p->callback(&p->value,p->user);
}
bool wr_run_effect(uint8_t *bytes, size_t length, const wr_instruction *instruction,
                   wr_codec codec, double rate, uint64_t seed, wr_error *error, wr_progress_state *progress);
bool wr_reverb(uint8_t *bytes, size_t samples, wr_codec codec, double rate, const double *p, wr_error *e, wr_progress_state *progress);
bool wr_delay(uint8_t *bytes, size_t samples, wr_codec codec, double rate, const double *p, wr_error *e, wr_progress_state *progress);
bool wr_pitch(uint8_t *bytes, size_t samples, wr_codec codec, double rate, const double *p, wr_error *e, wr_progress_state *progress);
bool wr_moddelay(uint8_t *bytes, size_t samples, wr_codec codec, double rate, const double *p, bool chorus, wr_error *e, wr_progress_state *progress);
static inline double wr_clamp(double x, double lo, double hi) {
    return x < lo ? lo : x > hi ? hi : x;
}
/* SplitMix64: local deterministic random streams, independent of libc rand(). */
static inline uint64_t wr_random(uint64_t *state) {
    uint64_t z = (*state += UINT64_C(0x9e3779b97f4a7c15));
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}
static inline double wr_random_unit(uint64_t *state) {
    return (double)(wr_random(state) >> 11) * 0x1.0p-53;
}
#endif
