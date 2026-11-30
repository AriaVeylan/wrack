#ifndef WRACK_H
#define WRACK_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define WR_VERSION "0.1.0-rc.1"
#define WR_MAX_STEPS 4096
#define WR_LINE_SIZE 512
#define WR_MAX_PARAMS 10

/* libwrack owns no terminal, filesystem paths, or global mutable state. */
typedef struct { char message[256]; } wr_error;
typedef enum { WR_AUTO, WR_OFFSET, WR_UNSAFE } wr_guard_mode;
typedef struct { wr_guard_mode mode; size_t offset; } wr_guard;
typedef struct {
    uint8_t *bytes;             /* caller-owned; never resized */
    size_t size, begin, end;    /* writable half-open interval */
    char format[24];
} wr_document;
typedef enum { WR_ULAW, WR_ALAW, WR_U8, WR_S8, WR_S16LE, WR_S16BE } wr_codec;
typedef enum { WR_BYTES, WR_PERCENT, WR_SAMPLES, WR_MILLISECONDS, WR_SECONDS } wr_unit;
typedef struct { double value; wr_unit unit; } wr_position;
typedef enum { WR_EFFECT, WR_CODEC, WR_RATE, WR_SEED, WR_RANGE, WR_BUFFER, WR_USE, WR_REPEAT } wr_kind;
typedef struct {
    wr_kind kind;
    bool enabled;
    size_t effect;
    unsigned buffer;            /* numbered range register, 1..9 */
    unsigned repeats;           /* WR_REPEAT: additional applications, 1..4096 */
    double params[WR_MAX_PARAMS];
    uint64_t seed;
    wr_position from, to;
    char text[WR_LINE_SIZE];
} wr_instruction;
typedef struct { wr_instruction *items; size_t count, capacity; } wr_program;
typedef struct {
    const char *name;
    double initial, minimum, maximum;
    bool integer;
} wr_parameter;
typedef struct {
    const char *name, *description;
    bool bytewise;
    size_t parameter_count;
    wr_parameter parameters[WR_MAX_PARAMS];
} wr_effect_info;
typedef struct { size_t instructions, effects, changed_bytes; } wr_report;
typedef struct {
    size_t effect, effects;     /* current enabled effect (1-based), total */
    const char *name;           /* registry name; valid during the callback */
    double fraction;           /* current effect, 0..1; not an estimate of time */
} wr_progress;
typedef void (*wr_progress_callback)(const wr_progress *progress, void *user);

bool wr_document_init(wr_document *doc, uint8_t *bytes, size_t size,
                      wr_guard guard, wr_error *error);
const char *wr_codec_name(wr_codec codec);
bool wr_codec_parse(const char *name, wr_codec *codec);
size_t wr_codec_width(wr_codec codec);
double wr_decode(const uint8_t *p, wr_codec codec);
void wr_encode(uint8_t *p, wr_codec codec, double value);

size_t wr_effect_count(void);
const wr_effect_info *wr_effect_at(size_t index);
void wr_program_init(wr_program *program);
void wr_program_free(wr_program *program);
bool wr_program_clone(wr_program *dst, const wr_program *src, wr_error *error);
/* Add one instruction, or a blank/comment line. Parse failures leave it intact. */
bool wr_program_add(wr_program *program, const char *line, wr_error *error);
/* Read appends transactionally. Recipes contain data, never executable code. */
bool wr_program_read(wr_program *program, FILE *stream, wr_error *error);
bool wr_program_write(const wr_program *program, FILE *stream, wr_error *error);
/* Transactional: on error no input bytes change. Output length is invariant. */
bool wr_apply(wr_document *doc, const wr_program *program, wr_report *report,
              wr_error *error);
/* Optional synchronous progress observer. Does not change processing or commit
 * semantics. Do not mutate the document/program from the callback. Each valid
 * enabled effect reports 0 before work, intermediate progress, then 1 on success.
 * A later failure still rolls back the entire recipe. No callbacks for bypassed
 * effects. A null callback is equivalent to wr_apply. */
bool wr_apply_with_progress(wr_document *doc, const wr_program *program, wr_report *report,
                            wr_error *error, wr_progress_callback callback, void *user);

#endif
