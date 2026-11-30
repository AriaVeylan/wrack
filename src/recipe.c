#include "internal.h"
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>

void wr_program_init(wr_program *p) { *p = (wr_program){0}; }
void wr_program_free(wr_program *p) { free(p->items); *p = (wr_program){0}; }
bool wr_program_clone(wr_program *dst, const wr_program *src, wr_error *e) {
    wr_program tmp = {0};
    if (src->count) {
        tmp.items = malloc(src->count * sizeof(*tmp.items));
        if (!tmp.items) return wr_fail(e, "cannot copy recipe");
        memcpy(tmp.items, src->items, src->count * sizeof(*tmp.items));
    }
    tmp.count = tmp.capacity = src->count;
    wr_program_free(dst); *dst = tmp; return true;
}
static bool number(const char *s, double *v) {
    if (!*s || isspace((unsigned char)*s)) return false;
    errno = 0; char *end;
    *v = strtod(s, &end);
    return !errno && !*end && isfinite(*v);
}
bool wr_program_add(wr_program *p, const char *line, wr_error *e) {
    if (!line || strlen(line) >= WR_LINE_SIZE) return wr_fail(e, "recipe line too long (max %d)", WR_LINE_SIZE-1);
    char buf[WR_LINE_SIZE]; strcpy(buf, line);
    char *comment = strchr(buf, '#'); if (comment) *comment = 0;
    char *start = buf; while (isspace((unsigned char)*start)) ++start;
    size_t len = strlen(start);
    while (len && isspace((unsigned char)start[len-1])) start[--len] = 0;
    if (!len) return true;
    wr_instruction s = {.enabled = true};
    strcpy(s.text, start);
    char *save = nullptr, *name = strtok_r(start, " \t\r\n", &save);
    if (!strcmp(name, "off")) {
        s.enabled = false; name = strtok_r(nullptr, " \t\r\n", &save);
        if (!name) return wr_fail(e, "off needs an instruction");
        const char *text = s.text + 3;
        while (*text == ' ' || *text == '\t') ++text;
        memmove(s.text, text, strlen(text)+1);
    }
    char *arg = strtok_r(nullptr, " \t\r\n", &save);
    bool directive = true;
    if (!strcmp(name, "codec")) {
        wr_codec codec;
        if (!arg || !wr_codec_parse(arg, &codec)) return wr_fail(e, "codec: use ulaw, alaw, u8, s8, s16le, s16be");
        s.kind = WR_CODEC; s.params[0] = codec;
    } else if (!strcmp(name, "rate")) {
        s.kind = WR_RATE;
        if (!arg || !number(arg, &s.params[0]) || s.params[0] < 1 || s.params[0] > 768000)
            return wr_fail(e, "rate must be in 1..768000 samples/second");
    } else if (!strcmp(name, "seed")) {
        s.kind = WR_SEED;
        if (!arg || *arg == '-' || *arg == '+') return wr_fail(e, "seed must be an unsigned 64-bit integer");
        errno = 0; char *end; s.seed = strtoull(arg, &end, 0);
        if (errno || !*arg || *end) return wr_fail(e, "invalid seed");
    } else if (!strcmp(name, "repeat")) {
        s.kind=WR_REPEAT; double count=1;
        if (arg && (!number(arg,&count) || count<1 || count>WR_MAX_STEPS || floor(count)!=count))
            return wr_fail(e,"repeat count must be an integer in 1..%d",WR_MAX_STEPS);
        s.repeats=(unsigned)count;
    } else if (!strcmp(name, "use")) {
        s.kind = WR_USE;
        if (!arg || arg[0] < '1' || arg[0] > '9' || arg[1]) return wr_fail(e, "use needs a buffer number 1..9");
        s.buffer = (unsigned)(arg[0]-'0');
    } else if (!strcmp(name, "range") || !strcmp(name, "buffer")) {
        s.kind = !strcmp(name, "buffer") ? WR_BUFFER : WR_RANGE;
        if (s.kind == WR_BUFFER) {
            if (!arg || arg[0] < '1' || arg[0] > '9' || arg[1]) return wr_fail(e, "buffer needs a number 1..9 and a range");
            s.buffer = (unsigned)(arg[0]-'0');
            arg = strtok_r(nullptr, " \t\r\n", &save);
        }
        if (arg && !strcmp(arg, "all")) { s.to = (wr_position){100,WR_PERCENT}; }
        else {
            char *colon = arg ? strchr(arg, ':') : nullptr;
            if (!colon) return wr_fail(e, "range needs START:END (bytes, %%, ms, s, smpl), or all");
            *colon = 0;
            if (!wr_parse_position(arg,&s.from,e) || !wr_parse_position(colon+1,&s.to,e)) return false;
            if (s.from.unit == s.to.unit && s.from.value > s.to.value) return wr_fail(e, "range start exceeds end");
        }
    } else directive = false;
    if (directive) {
        if (strtok_r(nullptr, " \t\r\n", &save)) return wr_fail(e, "unexpected argument after %s", name);
    } else {
        s.kind = WR_EFFECT;
        const wr_effect_info *info = nullptr;
        for (size_t i = 0; i < wr_effect_count(); ++i) {
            if (!strcmp(name, wr_effect_at(i)->name)) { s.effect = i; info = wr_effect_at(i); break; }
        }
        if (!info) return wr_fail(e, "unknown instruction '%s' (see wrack effects)", name);
        bool seen[WR_MAX_PARAMS] = {0};
        for (size_t i = 0; i < info->parameter_count; ++i) s.params[i] = info->parameters[i].initial;
        while (arg) {
            char *eq = strchr(arg, '=');
            if (!eq) return wr_fail(e, "%s: expected name=value, got '%s'", name, arg);
            *eq = 0; size_t i;
            for (i = 0; i < info->parameter_count; ++i) if (!strcmp(arg, info->parameters[i].name)) break;
            if (i == info->parameter_count) return wr_fail(e, "%s: unknown parameter '%s'", name, arg);
            const wr_parameter *param = &info->parameters[i]; double v;
            if (seen[i]) return wr_fail(e, "%s: duplicate parameter '%s'", name, arg);
            if (!number(eq+1, &v) || v < param->minimum || v > param->maximum || (param->integer && floor(v) != v))
                return wr_fail(e, "%s: %s must be %s in %g..%g", name, arg, param->integer ? "an integer" : "a number", param->minimum, param->maximum);
            seen[i] = true; s.params[i] = v;
            arg = strtok_r(nullptr, " \t\r\n", &save);
        }
        if (!strcmp(name, "wah") && s.params[1] > s.params[2]) return wr_fail(e, "wah: low must not exceed high");
    }
    if (p->count == WR_MAX_STEPS) return wr_fail(e, "recipe exceeds %d instructions", WR_MAX_STEPS);
    if (p->count == p->capacity) {
        size_t capacity = p->capacity ? p->capacity * 2 : 16;
        wr_instruction *items = realloc(p->items, capacity * sizeof(*items));
        if (!items) return wr_fail(e, "cannot allocate recipe");
        p->items = items; p->capacity = capacity;
    }
    p->items[p->count++] = s;
    return true;
}
bool wr_program_read(wr_program *p, FILE *stream, wr_error *e) {
    wr_program tmp = {0};
    if (!wr_program_clone(&tmp, p, e)) return false;
    char line[WR_LINE_SIZE]; size_t number = 1, length = 0;
    for (;;) {
        int c = fgetc(stream);
        if (c == 0 || (c != EOF && c != '\n' && length == sizeof(line)-1)) {
            wr_program_free(&tmp);
            return wr_fail(e, "line %zu: %s", number, c == 0 ? "NUL byte in recipe" : "line too long");
        }
        if (c == '\n' || c == EOF) {
            line[length] = 0;
            if (!wr_program_add(&tmp, line, e)) {
                char detail[256]; snprintf(detail, sizeof(detail), "%s", e ? e->message : "invalid instruction");
                wr_program_free(&tmp); return wr_fail(e, "line %zu: %s", number, detail);
            }
            length = 0; ++number;
            if (c == EOF) break;
        } else line[length++] = (char)c;
    }
    if (ferror(stream)) { wr_program_free(&tmp); return wr_fail(e, "error reading recipe"); }
    wr_program_free(p); *p = tmp; return true;
}
bool wr_program_write(const wr_program *p, FILE *f, wr_error *e) {
    if (fputs("# wrack recipe v1\n# ranges are relative to the protected data region\n", f) == EOF)
        return wr_fail(e, "cannot write recipe");
    for (size_t i = 0; i < p->count; ++i) {
        const wr_instruction *s = p->items + i;
        /* text is the original statement; enabled can be toggled by a frontend. */
        const char *text = s->text;
        if (!strncmp(text, "off ", 4) || !strncmp(text, "off\t", 4)) {
            text += 4; while (*text == ' ' || *text == '\t') ++text;
        }
        if (fprintf(f, "%s%s\n", s->enabled ? "" : "off ", text) < 0) return wr_fail(e, "cannot write recipe");
    }
    return true;
}
bool wr_apply(wr_document *d, const wr_program *p, wr_report *report, wr_error *e) {
    return wr_apply_with_progress(d,p,report,e,nullptr,nullptr);
}
bool wr_apply_with_progress(wr_document *d, const wr_program *p, wr_report *report,
                            wr_error *e, wr_progress_callback callback, void *user) {
    if (!d || d->begin > d->end || d->end > d->size || (!d->bytes && d->size)) return wr_fail(e, "invalid document interval");
    if (!p || p->count > WR_MAX_STEPS || (p->count && !p->items)) return wr_fail(e, "invalid program");
    wr_progress_state progress={.callback=callback,.user=user};
    for (size_t i=0;i<p->count;++i) if (p->items[i].enabled) {
        const wr_instruction *s=p->items+i;
        if (s->kind==WR_EFFECT) ++progress.value.effects;
        else if (s->kind==WR_REPEAT) {
            if (!s->repeats || s->repeats>WR_MAX_STEPS) return wr_fail(e,"invalid repeat count");
            progress.value.effects+=s->repeats;
        }
        if (progress.value.effects>WR_MAX_STEPS) return wr_fail(e,"recipe exceeds %d effect applications",WR_MAX_STEPS);
    }
    size_t length = d->end - d->begin;
    uint8_t *work = malloc(length ? length : 1);
    if (!work) return wr_fail(e, "cannot allocate transactional data buffer");
    if (length) memcpy(work, d->bytes + d->begin, length);
    wr_codec codec = WR_ULAW; double rate = 44100;
    uint64_t seed = 1; size_t effect_number = 0;
    wr_position from = {0,WR_BYTES}, to = {100,WR_PERCENT};
    wr_instruction buffers[10] = {0};
    wr_report result = {0};
    const wr_instruction *last=nullptr;
    size_t last_begin=0,last_end=0; wr_codec last_codec=codec;
    double last_rate=rate; uint64_t last_seed=seed;
    for (size_t i = 0; i < p->count; ++i) {
        const wr_instruction *s = p->items + i;
        if (!s->enabled) continue;
        ++result.instructions;
        switch (s->kind) {
        case WR_CODEC:
            if (!isfinite(s->params[0]) || s->params[0] < (double)WR_ULAW || s->params[0] > (double)WR_S16BE || floor(s->params[0]) != s->params[0]) {
                wr_fail(e, "invalid codec"); goto fail;
            }
            codec = (wr_codec)s->params[0]; break;
        case WR_RATE:
            if (!isfinite(s->params[0]) || s->params[0] < 1 || s->params[0] > 768000) { wr_fail(e, "invalid sample rate"); goto fail; }
            rate = s->params[0]; break;
        case WR_SEED: seed = s->seed; effect_number = 0; break;
        case WR_RANGE: case WR_BUFFER: {
            wr_position captured_from,captured_to;
            if (!wr_capture_position(s->from,codec,rate,&captured_from,e) ||
                !wr_capture_position(s->to,codec,rate,&captured_to,e)) goto fail;
            if (s->kind == WR_BUFFER) {
                if (s->buffer < 1 || s->buffer > 9) { wr_fail(e, "invalid buffer number"); goto fail; }
                buffers[s->buffer] = *s;
                buffers[s->buffer].from=captured_from; buffers[s->buffer].to=captured_to;
            } else { from=captured_from; to=captured_to; }
            break;
        }
        case WR_USE:
            if (s->buffer < 1 || s->buffer > 9 || !buffers[s->buffer].enabled) {
                wr_fail(e, "buffer %u is empty", s->buffer); goto fail;
            }
            from = buffers[s->buffer].from; to = buffers[s->buffer].to;
            break;
        case WR_REPEAT:
            if (!last) { wr_fail(e,"no enabled effect to repeat"); goto fail; }
            for (unsigned j=0;j<s->repeats;++j) {
                if (callback) {
                    progress.value.effect=result.effects+1; progress.value.name=wr_effect_at(last->effect)->name;
                    progress.value.fraction=0; progress.next=4096; callback(&progress.value,user);
                }
                if (!wr_run_effect(work+last_begin,last_end-last_begin,last,last_codec,last_rate,last_seed,e,callback ? &progress : nullptr)) goto fail;
                if (callback) { progress.value.fraction=1; callback(&progress.value,user); }
                ++result.effects;
            }
            break;
        case WR_EFFECT: {
            size_t begin = 0, end = 0;
            if (!wr_resolve_position(from,length,&begin,e) || !wr_resolve_position(to,length,&end,e)) goto fail;
            if (begin > end) { wr_fail(e, "resolved range start exceeds end"); goto fail; }
            const wr_effect_info *info = wr_effect_at(s->effect);
            if (!info) { wr_fail(e, "invalid effect index"); goto fail; }
            for (size_t j = 0; j < info->parameter_count; ++j) {
                double v = s->params[j]; const wr_parameter *param = info->parameters+j;
                if (!isfinite(v) || v < param->minimum || v > param->maximum || (param->integer && floor(v) != v)) {
                    wr_fail(e, "invalid %s parameter: %s", info->name, param->name); goto fail;
                }
            }
            if (!info->bytewise) {
                size_t width = wr_codec_width(codec);
                /* Only complete samples aligned to the start of the data region. */
                if (begin % width && begin < end) ++begin;
                end -= end % width;
                if (end < begin) end = begin;
            }
            uint64_t random_seed = seed + (uint64_t)effect_number++ * UINT64_C(0x9e3779b97f4a7c15);
            last=s; last_begin=begin; last_end=end; last_codec=codec; last_rate=rate; last_seed=random_seed;
            if (callback) {
                progress.value.effect=result.effects+1; progress.value.name=info->name;
                progress.value.fraction=0; progress.next=4096;
                callback(&progress.value,user);
            }
            if (!wr_run_effect(work + begin, end - begin, s, codec, rate, random_seed, e,callback ? &progress : nullptr)) goto fail;
            if (callback) { progress.value.fraction=1; callback(&progress.value,user); }
            ++result.effects; break;
        }
        default: wr_fail(e, "invalid recipe instruction"); goto fail;
        }
    }
    for (size_t i = 0; i < length; ++i) if (d->bytes[d->begin+i] != work[i]) ++result.changed_bytes;
    if (length) memcpy(d->bytes + d->begin, work, length);
    if (report) *report = result;
    free(work); return true;
fail:
    free(work); return false;
}
