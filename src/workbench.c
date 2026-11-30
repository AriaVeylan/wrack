#include "workbench.h"
#include "internal.h"
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>

#define SEED_STEP UINT64_C(0x9e3779b97f4a7c15)
void wb_init(wb_model *m) {
    *m = (wb_model){.selection={{0,WR_BYTES},{100,WR_PERCENT},true},.codec=WR_ULAW,.rate=44100,.seed=1};
}
void wb_free(wb_model *m) { free(m->actions); wb_init(m); }
bool wb_clone(wb_model *dst, const wb_model *src, wr_error *e) {
    wb_model copy = *src; copy.actions = nullptr;
    if (src->count) {
        copy.actions = malloc(src->count*sizeof(*copy.actions));
        if (!copy.actions) return wr_fail(e,"cannot copy workbench");
        memcpy(copy.actions,src->actions,src->count*sizeof(*copy.actions));
    }
    wb_free(dst); *dst=copy; return true;
}
static bool push(wb_model *m, wb_action action, wr_error *e) {
    if (m->count >= WR_MAX_STEPS) return wr_fail(e,"too many effects");
    wb_action *a = realloc(m->actions,(m->count+1)*sizeof(*a));
    if (!a) return wr_fail(e,"cannot allocate effect");
    m->actions=a; m->actions[m->count++]=action; return true;
}
wb_region wb_bytes(size_t begin, size_t end) {
    return (wb_region){{(double)begin,WR_BYTES},{(double)end,WR_BYTES},true};
}
void wb_region_text(wb_region r, char *text, size_t size) {
    snprintf(text,size,"%.17g%s:%.17g%s",r.from.value,r.from.unit==WR_PERCENT ? "%" : "",r.to.value,r.to.unit==WR_PERCENT ? "%" : "");
}
bool wb_resolve(wb_region r, size_t length, size_t *begin, size_t *end, wr_error *e) {
    wr_position positions[]={r.from,r.to}; size_t values[2];
    if (!r.set) return wr_fail(e,"empty selection buffer");
    for (size_t i=0;i<2;++i) {
        if (!wr_resolve_position(positions[i],length,values+i,e)) return false;
    }
    if (values[0]>values[1]) return wr_fail(e,"region start exceeds end");
    *begin=values[0]; *end=values[1]; return true;
}
bool wb_import(wb_model *m, const wr_program *p, wr_error *e) {
    wb_model tmp; wb_init(&tmp);
    for (size_t i=0;i<p->count;++i) {
        wr_instruction s=p->items[i];
        if (s.kind==WR_EFFECT) {
            if (!push(&tmp,(wb_action){s,tmp.selection,tmp.codec,tmp.rate,tmp.seed},e)) goto fail;
            if (s.enabled) tmp.seed+=SEED_STEP;
            continue;
        }
        if (!s.enabled) continue;
        switch (s.kind) {
        case WR_CODEC: tmp.codec=(wr_codec)s.params[0]; break;
        case WR_RATE: tmp.rate=s.params[0]; break;
        case WR_SEED: tmp.seed=s.seed; break;
        case WR_RANGE: case WR_BUFFER: {
            wb_region region={.set=true};
            if (!wr_capture_position(s.from,tmp.codec,tmp.rate,&region.from,e) ||
                !wr_capture_position(s.to,tmp.codec,tmp.rate,&region.to,e)) goto fail;
            if (s.kind==WR_RANGE) { tmp.selection=region; break; }
            if (s.buffer<1 || s.buffer>9) { wr_fail(e,"invalid buffer number"); goto fail; }
            tmp.buffers[s.buffer]=region; break;
        }
        case WR_REPEAT:
            if (!s.repeats || s.repeats>WR_MAX_STEPS) { wr_fail(e,"invalid repeat count"); goto fail; }
            for (unsigned j=0;j<s.repeats;++j) if (!wb_repeat_effect(&tmp,e)) goto fail;
            break;
        case WR_USE:
            if (s.buffer<1 || s.buffer>9 || !tmp.buffers[s.buffer].set) { wr_fail(e,"buffer %u is empty",s.buffer); goto fail; }
            tmp.selection=tmp.buffers[s.buffer]; break;
        default: wr_fail(e,"invalid instruction"); goto fail;
        }
    }
    wb_free(m); *m=tmp; return true;
fail: wb_free(&tmp); return false;
}
bool wb_effect_text(const wr_instruction *s, char *line, size_t size, wr_error *e) {
    const wr_effect_info *info=wr_effect_at(s->effect);
    if (!info) return wr_fail(e,"invalid effect");
    int n=snprintf(line,size,"%s%s",s->enabled ? "" : "off ",info->name);
    if (n<0 || (size_t)n>=size) return wr_fail(e,"effect line too long");
    size_t used=(size_t)n;
    for (size_t j=0;j<info->parameter_count;++j) {
        n=snprintf(line+used,size-used," %s=%.17g",info->parameters[j].name,s->params[j]);
        if (n<0 || (size_t)n>=size-used) return wr_fail(e,"effect line too long");
        used+=(size_t)n;
    }
    return true;
}
[[gnu::format(printf, 3, 4)]]
static bool emit(wr_program *p, wr_error *e, const char *format, ...) {
    char line[WR_LINE_SIZE]; va_list args;
    va_start(args,format); int n=vsnprintf(line,sizeof(line),format,args); va_end(args);
    if (n<0 || n>=(int)sizeof(line)) return wr_fail(e,"recipe line too long");
    return wr_program_add(p,line,e);
}
bool wb_export(const wb_model *m, wr_program *p, wr_error *e) {
    wr_program tmp={0}; char region[128],effect[WR_LINE_SIZE];
    for (unsigned i=1;i<=9;++i) if (m->buffers[i].set) {
        wb_region_text(m->buffers[i],region,sizeof(region));
        if (!emit(&tmp,e,"buffer %u %s",i,region)) goto fail;
    }
    wr_codec codec=WR_ULAW; double rate=44100;
    for (size_t i=0;i<m->count;++i) {
        const wb_action *a=m->actions+i;
        if (a->codec!=codec && !emit(&tmp,e,"codec %s",wr_codec_name(a->codec))) goto fail;
        if (a->rate!=rate && !emit(&tmp,e,"rate %.17g",a->rate)) goto fail;
        codec=a->codec; rate=a->rate;
        wb_region_text(a->region,region,sizeof(region));
        if (!emit(&tmp,e,"range %s",region) || !emit(&tmp,e,"seed %" PRIu64,a->seed) ||
            !wb_effect_text(&a->effect,effect,sizeof(effect),e) || !wr_program_add(&tmp,effect,e)) goto fail;
    }
    /* Trailing context restores the next-edit settings when reopened in the TUI. */
    wb_region_text(m->selection,region,sizeof(region));
    if (!emit(&tmp,e,"codec %s",wr_codec_name(m->codec)) || !emit(&tmp,e,"rate %.17g",m->rate) ||
        !emit(&tmp,e,"seed %" PRIu64,m->seed) || !emit(&tmp,e,"range %s",region)) goto fail;
    wr_program_free(p); *p=tmp; return true;
fail: wr_program_free(&tmp); return false;
}
bool wb_add_effect(wb_model *m, const char *text, wb_region region, wr_error *e) {
    wr_program p={0};
    bool ok=wr_program_add(&p,text,e);
    if (ok && (p.count!=1 || p.items[0].kind!=WR_EFFECT)) ok=wr_fail(e,"enter one effect; use :codec, :rate, :seed, or :select for settings");
    if (ok) {
        ok=push(m,(wb_action){p.items[0],region,m->codec,m->rate,m->seed},e);
        if (ok && p.items[0].enabled) m->seed+=SEED_STEP;
    }
    wr_program_free(&p); return ok;
}
bool wb_repeat_effect(wb_model *m, wr_error *e) {
    for (size_t i=m->count;i>0;--i) if (m->actions[i-1].effect.enabled) {
        wb_action action=m->actions[i-1];
        return push(m,action,e);
    }
    return wr_fail(e,"no enabled effect to repeat");
}
bool wb_location(const wb_model *m, const char *text, size_t length, size_t *value, wr_error *e) {
    wr_position p,captured;
    return wr_parse_position(text,&p,e) && wr_capture_position(p,m->codec,m->rate,&captured,e) &&
        wr_resolve_position(captured,length,value,e);
}
bool wb_select(wb_model *m, const char *text, size_t length, wr_error *e) {
    if (!strcmp(text,"all")) { m->selection=(wb_region){{0,WR_PERCENT},{100,WR_PERCENT},true}; return true; }
    char copy[128]; if (strlen(text)>=sizeof(copy)) return wr_fail(e,"selection too long");
    strcpy(copy,text); char *colon=strchr(copy,':');
    if (!colon) return wr_fail(e,"select START:END, for example 10%%:40%% or 250ms:1s");
    *colon=0; size_t a,b;
    if (!wb_location(m,copy,length,&a,e) || !wb_location(m,colon+1,length,&b,e)) return false;
    if (a>b) return wr_fail(e,"selection start exceeds end");
    /* Preserve percentages for portable recipes; convert time using current codec/rate. */
    wb_region r=wb_bytes(a,b);
    if (strchr(copy,'%')) r.from=(wr_position){strtod(copy,nullptr),WR_PERCENT};
    if (strchr(colon+1,'%')) r.to=(wr_position){strtod(colon+1,nullptr),WR_PERCENT};
    m->selection=r; return true;
}
