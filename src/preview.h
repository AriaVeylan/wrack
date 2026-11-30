#ifndef WR_PREVIEW_H
#define WR_PREVIEW_H
#include "workbench.h"

/* Application-side raster decoding and byte-to-pixel mapping; no terminal state. */
typedef struct {
    size_t width, height, offset, end, stride, bits, palette, colors, entry;
    unsigned maximum, channels;
    uint32_t masks[3];
    bool image, bmp, bottom_up;
} pv_layout;
typedef struct { size_t begin, end; } pv_range;
typedef struct {
    pv_range selection, cursor, effects[WR_MAX_STEPS];
    size_t count;
} pv_marks;
typedef struct { uint8_t rgb[3]; unsigned heat; bool selected, cursor; } pv_cell;
typedef enum { PV_TEXT, PV_KITTY, PV_ITERM, PV_OFF } pv_backend;

/* Unknown/damaged formats get a labeled byte map, never guessed image geometry. */
void pv_identify(pv_layout *layout, const wr_document *doc, const uint8_t *bytes);
void pv_mark(pv_marks *marks, const wr_document *doc, const wb_model *model, size_t cursor);
pv_cell pv_sample(const pv_layout *layout, const uint8_t *bytes, size_t size,
                  const pv_marks *marks, size_t x, size_t y, size_t width, size_t height);
void pv_tint(pv_cell cell, bool selection, bool heat, uint8_t rgb[3]);
/* Bounded, aspect-preserving cell dimensions. cell_ratio = cell height / width. */
void pv_fit(const pv_layout *layout, int columns, int rows, double cell_ratio, int *width, int *height);
pv_backend pv_detect(void);
const char *pv_backend_name(pv_backend backend);
/* Graphics output preserves the terminal cursor; callers own clearing/redrawing. */
bool pv_send(FILE *out, pv_backend backend, uint32_t id, const uint8_t *rgb,
             unsigned width, unsigned height, int row, int col, int columns, int rows);
void pv_remove(FILE *out, pv_backend backend, uint32_t id, int row, int col, int columns, int rows);
#endif
