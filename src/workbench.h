#ifndef WR_WORKBENCH_H
#define WR_WORKBENCH_H
#include "wrack.h"

/* UI model, independent of curses. Ranges are relative to the protected data. */
typedef struct { wr_position from, to; bool set; } wb_region;
typedef struct {
    wr_instruction effect;
    wb_region region;
    wr_codec codec;
    double rate;
    uint64_t seed;
} wb_action;
typedef struct {
    wb_action *actions;
    size_t count;
    wb_region selection, buffers[10];
    wr_codec codec;
    double rate;
    uint64_t seed;
} wb_model;

void wb_init(wb_model *m);
void wb_free(wb_model *m);
bool wb_clone(wb_model *dst, const wb_model *src, wr_error *e);
bool wb_import(wb_model *m, const wr_program *p, wr_error *e);
bool wb_export(const wb_model *m, wr_program *p, wr_error *e);
bool wb_effect_text(const wr_instruction *effect, char *line, size_t size, wr_error *e);
bool wb_add_effect(wb_model *m, const char *text, wb_region region, wr_error *e);
/* Append the last enabled action, retaining its captured context. */
bool wb_repeat_effect(wb_model *m, wr_error *e);
bool wb_resolve(wb_region r, size_t length, size_t *begin, size_t *end, wr_error *e);
/* Locations accept bytes (bare or b), samples (smpl), %, milliseconds, seconds. */
bool wb_location(const wb_model *m, const char *text, size_t length, size_t *value, wr_error *e);
bool wb_select(wb_model *m, const char *text, size_t length, wr_error *e);
wb_region wb_bytes(size_t begin, size_t end);
void wb_region_text(wb_region region, char *text, size_t size);
#endif
