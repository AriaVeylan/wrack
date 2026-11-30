#include "app.h"
#include "internal.h"
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

bool app_same_destination(const char *a, const char *b) {
    if (!strcmp(a,b)) return true;
    struct stat sa,sb;
    if (!stat(a,&sa) && !stat(b,&sb) && sa.st_dev==sb.st_dev && sa.st_ino==sb.st_ino) return true;
    const char *aa=strrchr(a,'/'), *bb=strrchr(b,'/');
    if (strcmp(aa ? aa+1 : a,bb ? bb+1 : b)) return false;
    char *da=aa ? strndup(a,(size_t)(aa==a ? 1 : aa-a)) : strdup(".");
    char *db=bb ? strndup(b,(size_t)(bb==b ? 1 : bb-b)) : strdup(".");
    /* Allocation failure must not weaken a preflight collision check. */
    bool same=!da || !db || (!stat(da,&sa) && !stat(db,&sb) && sa.st_dev==sb.st_dev && sa.st_ino==sb.st_ino);
    free(da); free(db); return same;
}

bool app_read(const char *path, size_t limit, uint8_t **data, size_t *size, wr_error *e) {
    bool standard_input=!strcmp(path,"-");
    FILE *f = standard_input ? stdin : fopen(path, "rb");
    if (!f) return wr_fail(e, "%s: %s", path, strerror(errno));
    size_t capacity = limit < 65536 ? limit : 65536, used = 0;
    uint8_t *bytes = malloc(capacity ? capacity : 1);
    if (!bytes) { if (!standard_input) fclose(f); return wr_fail(e, "cannot allocate input"); }
    bool ok = true;
    for (;;) {
        if (ferror(f) || feof(f)) break;
        if (used == capacity) {
            if (used == limit) {
                int c = fgetc(f);
                if (c != EOF) ok = wr_fail(e, "%s exceeds --max-bytes (%zu)", path, limit);
                break;
            }
            size_t next = capacity > limit / 2 ? limit : capacity * 2;
            if (!next) next = 1;
            uint8_t *grown = realloc(bytes, next);
            if (!grown) { ok = wr_fail(e, "cannot grow input buffer"); break; }
            bytes = grown; capacity = next;
        }
        size_t got = fread(bytes + used, 1, capacity - used, f);
        used += got;
        if (!got) break;
    }
    if (ferror(f)) ok = wr_fail(e, "%s: read error", path);
    if (!standard_input && fclose(f)) ok = wr_fail(e, "%s: close error", path);
    if (!ok) { free(bytes); return false; }
    *data = bytes; *size = used; return true;
}
typedef struct { FILE *stream; char *temporary; const char *path; bool stdout_mode; } output;
static bool output_open(output *o, const char *path, wr_error *e) {
    *o = (output){.path = path};
    if (!strcmp(path, "-")) { o->stream = stdout; o->stdout_mode = true; return true; }
    size_t n;
    if (ckd_add(&n, strlen(path), sizeof(".tmp.XXXXXX"))) { wr_fail(e,"output path too long"); return false; }
    o->temporary = malloc(n);
    if (!o->temporary) { wr_fail(e,"cannot allocate output path"); return false; }
    snprintf(o->temporary, n, "%s.tmp.XXXXXX", path);
    int fd = mkstemp(o->temporary);
    if (fd < 0) { free(o->temporary); o->temporary = nullptr; wr_fail(e,"%s: %s",path,strerror(errno)); return false; }
    o->stream = fdopen(fd, "wb");
    if (!o->stream) {
        int saved = errno; close(fd); unlink(o->temporary); free(o->temporary);
        wr_fail(e,"%s: %s",path,strerror(saved)); return false;
    }
    return true;
}
static bool output_close(output *o, bool ok, bool force, wr_error *e) {
    if (fflush(o->stream)) ok = wr_fail(e, "%s: flush failed: %s", o->path, strerror(errno));
    if (o->stdout_mode) return ok;
    if (ok && fsync(fileno(o->stream))) ok = wr_fail(e, "%s: sync failed: %s", o->path, strerror(errno));
    if (fclose(o->stream)) ok = wr_fail(e, "%s: close failed", o->path);
    if (ok) {
        /* link is an atomic no-clobber publication; rename is an explicit replacement. */
        int status = force ? rename(o->temporary, o->path) : link(o->temporary, o->path);
        if (status) ok = wr_fail(e, "%s: %s%s", o->path, strerror(errno), errno == EEXIST ? " (use --force to replace)" : "");
    }
    unlink(o->temporary); free(o->temporary); return ok;
}
bool app_write(const char *path, const uint8_t *data, size_t size, bool force, wr_error *e) {
    output o;
    if (!output_open(&o, path, e)) return false;
    bool ok = fwrite(data, 1, size, o.stream) == size;
    if (!ok) wr_fail(e, "%s: write failed", path);
    return output_close(&o, ok, force, e);
}
bool app_save_recipe(const char *path, const wr_program *p, bool force, wr_error *e) {
    output o;
    if (!output_open(&o, path, e)) return false;
    return output_close(&o, wr_program_write(p, o.stream, e), force, e);
}
bool app_load_recipe(const char *path, wr_program *p, wr_error *e) {
    FILE *f = fopen(path, "rb");
    if (!f) return wr_fail(e, "%s: %s", path, strerror(errno));
    bool ok = wr_program_read(p, f, e);
    fclose(f); return ok;
}
bool app_preset(wr_program *p, const char *name, wr_error *e) {
    const char *recipe;
    if (!strcmp(name, "echo")) recipe = "codec ulaw\necho delay=12 feedback=0.55 mix=0.65\n";
    else if (!strcmp(name, "acid")) recipe = "codec alaw\nchebyshev order=5 mix=0.7\nwah rate=3 low=120 high=6000 q=3 mix=0.65\n";
    else if (!strcmp(name, "ghost")) recipe = "codec ulaw\nphaser rate=0.8 depth=0.9 feedback=0.6 stages=8 mix=0.7\necho delay=28 feedback=0.7 mix=0.4\n";
    else if (!strcmp(name, "crunch")) recipe = "codec ulaw\ndistort drive=12 mix=0.8\nbitcrush bits=4 hold=3 mix=0.75\n";
    else if (!strcmp(name, "shred")) recipe = "shuffle block=192\nstutter block=48 repeats=3\n";
    else if (!strcmp(name, "bitrot")) recipe = "bitrot probability=0.025\n";
    else return wr_fail(e, "unknown preset '%s': echo, acid, ghost, crunch, shred, bitrot", name);
    FILE *f = fmemopen((void *)recipe, strlen(recipe), "r");
    if (!f) return wr_fail(e, "cannot open preset");
    bool ok = wr_program_read(p, f, e); fclose(f); return ok;
}
void app_effects(FILE *f) {
    fputs("sample effects (codec + rate apply); byte effects ignore the codec\n\n", f);
    for (size_t i = 0; i < wr_effect_count(); ++i) {
        const wr_effect_info *info = wr_effect_at(i);
        fprintf(f, "%-10s [%s] %s\n", info->name, info->bytewise ? "bytes " : "sample", info->description);
        for (size_t j = 0; j < info->parameter_count; ++j) {
            const wr_parameter *p = info->parameters + j;
            fprintf(f, "  %s=%g  (%g..%g%s)\n", p->name, p->initial, p->minimum, p->maximum, p->integer ? ", integer" : "");
        }
    }
}
bool app_effect_help(FILE *f, const char *name, wr_error *e) {
    for (size_t i=0;i<wr_effect_count();++i) {
        const wr_effect_info *info=wr_effect_at(i);
        if (strcmp(info->name,name)) continue;
        fprintf(f,"%s [%s]\n%s\n",info->name,info->bytewise ? "bytes" : "samples",info->description);
        for (size_t j=0;j<info->parameter_count;++j) {
            const wr_parameter *p=info->parameters+j;
            fprintf(f,"  %s=%g  (%g..%g%s)\n",p->name,p->initial,p->minimum,p->maximum,p->integer ? ", integer" : "");
        }
        if (!info->parameter_count) fputs("  no parameters\n",f);
        fprintf(f,"example: wrack -e '%s' input.bmp -o output.bmp\n",info->name);
        return true;
    }
    return wr_fail(e,"unknown effect '%s' (see --list-effects)",name);
}
