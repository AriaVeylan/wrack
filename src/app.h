#ifndef WR_APP_H
#define WR_APP_H
#include "wrack.h"

#define WR_DEFAULT_LIMIT ((size_t)512 * 1024 * 1024)
bool app_read(const char *path, size_t limit, uint8_t **data, size_t *size, wr_error *e);
bool app_write(const char *path, const uint8_t *data, size_t size, bool force, wr_error *e);
bool app_save_recipe(const char *path, const wr_program *p, bool force, wr_error *e);
bool app_load_recipe(const char *path, wr_program *p, wr_error *e);
bool app_preset(wr_program *p, const char *name, wr_error *e);
void app_effects(FILE *out);
bool app_effect_help(FILE *out, const char *name, wr_error *e);
bool app_same_destination(const char *a, const char *b);
int app_help(void);
int app_tui(wr_document *doc, wr_program *p, const char *input, const char *output, const char *recipe, bool force);
#endif
