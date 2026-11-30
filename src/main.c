#include "app.h"
#include "internal.h"
#include <errno.h>
#include <getopt.h>
#include <inttypes.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void usage(FILE *f) {
    fputs("wrack " WR_VERSION " -- bytes in, weird out\n\n"
          "  wrack [bend] [options] INPUT...\n"
          "  wrack tui [options] INPUT\n"
          "  wrack inspect [--offset N | --unsafe] INPUT...\n"
          "  wrack effects [NAME]\n"
          "  wrack help\n\n"
          "      --list-effects     list effects, defaults, and parameter bounds\n"
          "      --effect-help NAME show details for one effect\n"
          "      --list-codecs      list raw sample interpretations\n"
          "      --list-presets     list built-in starting recipes\n"
          "  -o, --output PATH      output file, or - for stdout (default)\n"
          "  -d, --out-dir DIR      batch output: NAME.wracked.EXT\n"
          "  -e, --effect LINE      append an effect or recipe directive; repeatable\n"
          "  -r, --recipe PATH      append a .wrack recipe; repeatable\n"
          "  -p, --preset NAME      echo / acid / ghost / crunch / shred / bitrot\n"
          "      --codec NAME       ulaw (default), alaw, u8, s8, s16le, s16be\n"
          "      --rate HZ          interpretation rate (default 44100)\n"
          "      --seed N           repeatable random seed (default 1)\n"
          "      --range A:B        data-relative bytes, %, ms, s, smpl; or all\n"
          "      --buffer 'N A:B'   store a region in buffer 1..9\n"
          "      --use N            select a stored region buffer\n"
          "      --repeat N         repeat last enabled effect N more times\n"
          "      --offset N         manually protect the first N bytes\n"
          "      --unsafe           allow every byte, including headers\n"
          "      --max-bytes N      input size cap, K/M/G suffixes (default 512M)\n"
          "      --save-recipe PATH save recipe; in TUI, choose its save destination\n"
          "      --dry-run          process and report without writing image files\n"
          "      --progress         report per-effect progress on stderr\n"
          "  -f, --force            allow replacing output / recipe files\n"
          "  -q, --quiet            suppress success diagnostics\n"
          "  -h, --help             interactive reference on a terminal; text in pipes\n"
          "      --help-text        print this command-line reference and exit\n"
          "      --version          show version\n\n"
          "Use - as INPUT for stdin. Binary stdout stays clean. Options that append\n"
          "recipe instructions take effect in command-line order. Automatic guards:\n"
          "uncompressed BMP, RIFF/WAV, binary PGM/PPM. Use wrack effects for parameters.\n", f);
}
static bool size_arg(const char *s, size_t *out) {
    if (!*s || *s == '-' || *s == '+') return false;
    errno = 0; char *end; uintmax_t n = strtoumax(s, &end, 0), scale = 1;
    if (errno || end == s) return false;
    if (*end) {
        if (end[1]) return false;
        if (*end == 'K' || *end == 'k') scale = 1024;
        else if (*end == 'M' || *end == 'm') scale = 1024*1024;
        else if (*end == 'G' || *end == 'g') scale = 1024*1024*1024;
        else return false;
    }
    if (n > SIZE_MAX / scale) return false;
    *out = (size_t)(n * scale); return true;
}
static char *batch_path(const char *directory, const char *input) {
    const char *base = strrchr(input, '/'); base = base ? base + 1 : input;
    const char *ext = strrchr(base, '.'); if (ext == base) ext = nullptr;
    size_t stem = ext ? (size_t)(ext - base) : strlen(base);
    size_t n = strlen(directory) + strlen(base) + 16;
    char *path = malloc(n);
    if (path) snprintf(path, n, "%s/%.*s.wracked%s", directory, (int)stem, base, ext ? ext : "");
    return path;
}
static void inspect(const char *name, const wr_document *d) {
    size_t counts[256] = {0}; double entropy = 0;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < d->size; ++i) { hash ^= d->bytes[i]; hash *= UINT64_C(1099511628211); }
    for (size_t i = d->begin; i < d->end; ++i) ++counts[d->bytes[i]];
    size_t n = d->end - d->begin;
    for (size_t i = 0; i < 256; ++i) if (counts[i]) { double p = (double)counts[i]/(double)n; entropy -= p*log2(p); }
    printf("%s\n  format   %s\n  bytes    %zu\n  header   [0, %zu) protected\n"
           "  data     [%zu, %zu) / %zu bytes\n  trailer  [%zu, %zu) protected\n"
           "  entropy  %.5f bits/byte (data)\n  fnv1a64  %016" PRIx64 "\n",
           name, d->format, d->size, d->begin, d->begin, d->end, n, d->end, d->size, entropy, hash);
}
typedef struct { const char *input; double start,last; } cli_progress;
static double elapsed_clock(void) {
    struct timespec t;
    return clock_gettime(CLOCK_MONOTONIC,&t)==0 ? (double)t.tv_sec+(double)t.tv_nsec/1e9 : 0;
}
static void progress(const wr_progress *p, void *user) {
    cli_progress *state=user; double now=elapsed_clock();
    if (p->fraction>0 && p->fraction<1 && now-state->last<0.1) return;
    state->last=now;
    fprintf(stderr,"%s: effect %zu/%zu %s %.0f%% (%.1fs)\n",state->input,p->effect,p->effects,p->name,
        floor(p->fraction*100),fmax(0,now-state->start));
}
int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    enum { BEND, INSPECT, TUI, EFFECTS, HELP } mode = BEND;
    if (argc > 1 && !strcmp(argv[1], "bend")) { --argc; ++argv; }
    else if (argc > 1 && !strcmp(argv[1], "inspect")) { mode = INSPECT; --argc; ++argv; }
    else if (argc > 1 && !strcmp(argv[1], "tui")) { mode = TUI; --argc; ++argv; }
    else if (argc > 1 && !strcmp(argv[1], "effects")) { mode = EFFECTS; --argc; ++argv; }
    else if (argc > 1 && !strcmp(argv[1], "help")) { mode = HELP; --argc; ++argv; }
    enum { OPT_CODEC = 256, OPT_RATE, OPT_SEED, OPT_RANGE, OPT_OFFSET, OPT_UNSAFE,
           OPT_LIMIT, OPT_SAVE, OPT_DRY, OPT_VERSION, OPT_EFFECTS, OPT_EFFECT_HELP, OPT_CODECS, OPT_PRESETS,
           OPT_BUFFER, OPT_USE, OPT_REPEAT, OPT_HELP_TEXT, OPT_PROGRESS };
    static const struct option options[] = {
        {"output",1,nullptr,'o'}, {"out-dir",1,nullptr,'d'}, {"effect",1,nullptr,'e'},
        {"recipe",1,nullptr,'r'}, {"preset",1,nullptr,'p'}, {"codec",1,nullptr,OPT_CODEC},
        {"rate",1,nullptr,OPT_RATE}, {"seed",1,nullptr,OPT_SEED}, {"range",1,nullptr,OPT_RANGE},
        {"buffer",1,nullptr,OPT_BUFFER}, {"use",1,nullptr,OPT_USE}, {"repeat",1,nullptr,OPT_REPEAT},
        {"offset",1,nullptr,OPT_OFFSET}, {"unsafe",0,nullptr,OPT_UNSAFE}, {"max-bytes",1,nullptr,OPT_LIMIT},
        {"save-recipe",1,nullptr,OPT_SAVE}, {"dry-run",0,nullptr,OPT_DRY}, {"force",0,nullptr,'f'},
        {"quiet",0,nullptr,'q'}, {"help",0,nullptr,'h'}, {"version",0,nullptr,OPT_VERSION},
        {"help-text",0,nullptr,OPT_HELP_TEXT},
        {"progress",0,nullptr,OPT_PROGRESS},
        {"list-effects",0,nullptr,OPT_EFFECTS}, {"effect-help",1,nullptr,OPT_EFFECT_HELP},
        {"list-codecs",0,nullptr,OPT_CODECS}, {"list-presets",0,nullptr,OPT_PRESETS}, {nullptr,0,nullptr,0}
    };
    wr_program program = {0}; wr_error error = {0}; wr_guard guard = {WR_AUTO,0};
    const char *output = nullptr, *directory = nullptr, *save = nullptr;
    size_t limit = WR_DEFAULT_LIMIT; bool force = false, quiet = false, dry = false, guard_set = false, recipe_supplied=false;
    bool show_progress=false;
    int option, status = 0;
    while ((option = getopt_long(argc, argv, "o:d:e:r:p:fqh", options, nullptr)) != -1) {
        char line[WR_LINE_SIZE]; const char *directive = nullptr;
        switch (option) {
        case 'o': output = optarg; break;
        case 'd': directory = optarg; break;
        case 'e': if (!wr_program_add(&program, optarg, &error)) goto bad; break;
        case 'r': if (!app_load_recipe(optarg, &program, &error)) goto bad; recipe_supplied=true; break;
        case 'p': if (!app_preset(&program, optarg, &error)) goto bad; break;
        case OPT_CODEC: directive = "codec"; break;
        case OPT_RATE: directive = "rate"; break;
        case OPT_SEED: directive = "seed"; break;
        case OPT_RANGE: directive = "range"; break;
        case OPT_BUFFER: directive = "buffer"; break;
        case OPT_USE: directive = "use"; break;
        case OPT_REPEAT:
            if (!*optarg) { wr_fail(&error,"--repeat needs a count"); goto bad; }
            directive = "repeat"; break;
        case OPT_OFFSET:
            if (guard_set) { wr_fail(&error, "choose one of --offset and --unsafe"); goto bad; }
            if (!size_arg(optarg, &guard.offset)) { wr_fail(&error, "invalid byte offset"); goto bad; }
            guard.mode = WR_OFFSET; guard_set = true; break;
        case OPT_UNSAFE:
            if (guard_set) { wr_fail(&error, "choose one of --offset and --unsafe"); goto bad; }
            guard.mode = WR_UNSAFE; guard_set = true; break;
        case OPT_LIMIT: if (!size_arg(optarg, &limit) || !limit) { wr_fail(&error, "invalid size limit"); goto bad; } break;
        case OPT_SAVE: save = optarg; break;
        case OPT_DRY: dry = true; break;
        case OPT_PROGRESS: show_progress=true; break;
        case 'f': force = true; break;
        case 'q': quiet = true; break;
        case 'h':
#ifdef WR_WITH_TUI
            if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) status=app_help();
            else
#endif
                usage(stdout);
            goto done;
        case OPT_HELP_TEXT: usage(stdout); goto done;
        case OPT_VERSION: puts("wrack " WR_VERSION); goto done;
        case OPT_EFFECTS: app_effects(stdout); goto done;
        case OPT_EFFECT_HELP: if (!app_effect_help(stdout,optarg,&error)) goto bad; goto done;
        case OPT_CODECS:
            puts("ulaw   G.711 mu-law, 1 byte/sample (default)\nalaw   G.711 A-law, 1 byte/sample\nu8     unsigned PCM, 1 byte/sample\ns8     signed PCM, 1 byte/sample\ns16le  signed PCM, 2 bytes/sample, little endian\ns16be  signed PCM, 2 bytes/sample, big endian"); goto done;
        case OPT_PRESETS: puts("echo\nacid\nghost\ncrunch\nshred\nbitrot"); goto done;
        default: status = 2; goto done;
        }
        if (directive) {
            if (snprintf(line, sizeof(line), "%s %s", directive, optarg) >= (int)sizeof(line)) { wr_fail(&error, "option too long"); goto bad; }
            if (!wr_program_add(&program, line, &error)) goto bad;
        }
    }
    if (mode==HELP) {
        if (optind!=argc) { wr_fail(&error,"help takes no input file; use effects NAME for effect details"); goto bad; }
#ifdef WR_WITH_TUI
        if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) status=app_help();
        else
#endif
            usage(stdout);
        goto done;
    }
    if (mode == EFFECTS) {
        if (argc-optind>1) { wr_fail(&error,"effects accepts at most one effect name"); goto bad; }
        if (optind<argc) { if (!app_effect_help(stdout,argv[optind],&error)) goto bad; }
        else app_effects(stdout);
        goto done;
    }
    if (optind == argc) { usage(stderr); status = 2; goto done; }
    if (mode==INSPECT && (program.count || output || directory || save || dry || force || show_progress)) {
        wr_fail(&error,"inspect accepts input/guard options, --max-bytes, and --quiet; processing/output options require bend or tui"); goto bad;
    }
    if (directory && output) { wr_fail(&error, "--output and --out-dir are mutually exclusive"); goto bad; }
    if (mode == TUI && (argc - optind != 1 || !strcmp(argv[optind], "-") || directory || dry)) {
        wr_fail(&error, "tui needs one named input file (no stdin, --out-dir, or --dry-run)"); goto bad;
    }
    if (mode == BEND && argc - optind > 1 && !directory && !dry) {
        wr_fail(&error, "multiple inputs require --out-dir (or --dry-run)"); goto bad;
    }
    if (directory) for (int i = optind; i < argc; ++i) if (!strcmp(argv[i], "-")) {
        wr_fail(&error, "batch mode needs named files"); goto bad;
    }
    bool has_effect = false;
    for (size_t i = 0; i < program.count; ++i) if (program.items[i].kind == WR_EFFECT || program.items[i].kind == WR_REPEAT) has_effect = true;
    if (mode == BEND && !has_effect && !recipe_supplied) { wr_fail(&error, "choose -e EFFECT, -r RECIPE, or --preset NAME"); goto bad; }
    if (save && !strcmp(save, "-")) { wr_fail(&error, "--save-recipe needs a named path"); goto bad; }
    if (mode == BEND && !dry && !directory && (!output || !strcmp(output, "-")) && isatty(STDOUT_FILENO)) {
        wr_fail(&error, "binary output needs -o FILE or a pipe / redirect"); goto bad;
    }
    if (mode == TUI && output && !strcmp(output, "-")) { wr_fail(&error, "tui output needs a named path"); goto bad; }
    /* Recipes and images are distinct outputs, even with --force. Check before
     * saving a recipe, which otherwise could destroy an unread input. */
    if (save) {
        for (int i=optind;i<argc;++i) if (strcmp(argv[i],"-") && app_same_destination(save,argv[i])) {
            wr_fail(&error,"recipe output would overwrite an input: %s",save); goto bad;
        }
        if (output && strcmp(output,"-") && app_same_destination(save,output)) {
            wr_fail(&error,"image and recipe need different output paths"); goto bad;
        }
        if (directory) for (int i=optind;i<argc;++i) {
            char *path=batch_path(directory,argv[i]);
            if (!path) { wr_fail(&error,"cannot allocate output name"); goto bad; }
            bool collision=app_same_destination(save,path); free(path);
            if (collision) { wr_fail(&error,"recipe output collides with a batch image: %s",save); goto bad; }
        }
    }
    if (directory && !dry) {
        struct stat st;
        if (stat(directory, &st)) {
            if (errno != ENOENT || mkdir(directory, 0755)) { wr_fail(&error, "%s: %s", directory, strerror(errno)); goto bad; }
        } else if (!S_ISDIR(st.st_mode)) { wr_fail(&error, "%s is not a directory", directory); goto bad; }
        /* Catch duplicate derived names before publishing any batch results. */
        for (int i = optind; i < argc; ++i) for (int j = optind; j < i; ++j) {
            const char *a = strrchr(argv[i], '/'), *b = strrchr(argv[j], '/');
            a = a ? a+1 : argv[i]; b = b ? b+1 : argv[j];
            if (!strcmp(a,b)) { wr_fail(&error, "batch output collision: %s", a); goto bad; }
        }
        /* Even --force must not overwrite an input that the batch has yet to read. */
        for (int i = optind; i < argc; ++i) {
            char *path = batch_path(directory, argv[i]);
            if (!path) { wr_fail(&error, "cannot allocate output name"); goto bad; }
            if (save && app_same_destination(save,path)) {
                wr_fail(&error,"recipe output collides with a batch image: %s",save); free(path); goto bad;
            }
            struct stat destination;
            if (!stat(path, &destination)) for (int j = optind; j < argc; ++j) {
                struct stat source;
                if (!stat(argv[j], &source) && source.st_dev == destination.st_dev && source.st_ino == destination.st_ino) {
                    wr_fail(&error, "batch output would overwrite an input: %s", path); free(path); goto bad;
                }
            }
            free(path);
        }
    }
    if (save && mode!=TUI && !app_save_recipe(save, &program, force, &error)) goto bad;
    for (int i = optind; i < argc; ++i) {
        uint8_t *data = nullptr; size_t size = 0; wr_document doc;
        if (!app_read(argv[i], limit, &data, &size, &error)) { fprintf(stderr, "wrack: %s\n", error.message); status = 1; continue; }
        if (!wr_document_init(&doc, data, size, guard, &error)) {
            fprintf(stderr, "wrack: %s: %s\n", argv[i], error.message); free(data); status = 1; continue;
        }
        if (mode == INSPECT) inspect(argv[i], &doc);
        else if (mode == TUI) status = app_tui(&doc, &program, argv[i], output, save, force);
        else {
            wr_report report;
            cli_progress progress_state={.input=argv[i],.start=elapsed_clock()};
            if (!wr_apply_with_progress(&doc,&program,&report,&error,show_progress ? progress : nullptr,&progress_state)) {
                fprintf(stderr, "wrack: %s: %s\n", argv[i], error.message); free(data); status = 1; continue;
            }
            char *batch = directory ? batch_path(directory, argv[i]) : nullptr;
            const char *destination = directory ? batch : output ? output : "-";
            if (!destination) { fprintf(stderr, "wrack: cannot allocate output name\n"); status = 1; }
            else if (!dry && !app_write(destination, data, size, force, &error)) { fprintf(stderr, "wrack: %s\n", error.message); status = 1; }
            else if (!quiet) fprintf(stderr, "%s: %s, data [%zu,%zu), %zu effects, %zu/%zu bytes changed%s%s\n",
                     argv[i], doc.format, doc.begin, doc.end, report.effects, report.changed_bytes,
                     doc.end-doc.begin, dry ? " (dry run)" : " -> ", dry ? "" : destination);
            free(batch);
        }
        free(data);
    }
    goto done;
bad:
    fprintf(stderr, "wrack: %s\n", error.message); status = 2;
done:
    if (fflush(stdout) || ferror(stdout)) {
        if (!status) { fputs("wrack: stdout write error\n", stderr); status = 1; }
    }
    wr_program_free(&program); return status;
}
