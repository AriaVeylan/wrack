#include "app.h"
#include "internal.h"
#include "workbench.h"
#include "preview.h"
#include <unistd.h>

#ifdef WR_WITH_TUI
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <locale.h>
#include <ncurses.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include "tui_help.h"

#define HISTORY 24
#define COMMAND_HISTORY 32
#define PREVIEW_IDLE_MS 200
#define QUIT_HINT_MS 3000
#define PROGRESS_MS 100

typedef enum { NORMAL, VISUAL, CHAIN, BUFFERS, EFFECTS, PARAMETERS, COMMAND } mode;
enum { C_WAVE=1, C_SELECT, C_LOCK, C_MODE, C_BUFFER, C_DIM, C_ERROR, C_TITLE, C_WARM, C_HOT };
typedef struct {
    uint64_t revision;
    pv_range selection, cursor;
    bool original, selection_on, heat_on;
} image_content;
typedef struct {
    wr_document *doc;
    const char *input;
    wb_model model, undo[HISTORY], redo[HISTORY];
    size_t undo_count, redo_count, cursor, anchor, origin, span, selected, buffer_row;
    wb_region before_visual, target;
    mode mode;
    uint8_t *rendered;
    bool original, dirty, colors, force, running, error, editing;
    bool output_saved, recipe_saved;
    uint64_t output_revision;
    wr_report report;
    wr_instruction draft;
    size_t effect_row, parameter;
    unsigned count;
    int prefix;
    char filter[80], message[320], output[1024], recipe[1024];
    char commands[COMMAND_HISTORY][WR_LINE_SIZE];
    size_t command_count;
    pv_backend backend, displayed_backend;
    pv_layout image_layout;
    pv_marks marks;
    uint32_t image_id;
    bool large_preview, overlay_selection, overlay_heat, image_visible, image_pending;
    bool saved_overlay_selection, saved_overlay_heat;
    int image_row, image_col, image_columns, image_rows;
    int displayed_row, displayed_col, displayed_columns, displayed_rows;
    bool preview_immediate, image_dirty, image_requested;
    uint64_t render_revision, last_input_ms, quit_hint_until;
    bool terminal_ready;
    uint64_t processing_started, progress_painted;
    unsigned progress_frame;
    image_content requested_image;
    double cell_ratio;
} editor;
static volatile sig_atomic_t interrupted, cancel_requested;
static void stop_tui(int sig) {
    if (sig==SIGINT) cancel_requested=1;
    else interrupted=1;
}
static size_t length(const editor *ui) { return ui->doc->end-ui->doc->begin; }
static uint64_t monotonic_ms(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC,&now)!=0) return 0;
    return (uint64_t)now.tv_sec*1000+(uint64_t)now.tv_nsec/1000000;
}
static int read_key(editor *ui) {
    int c=cancel_requested ? ERR : getch();
    /* Handle terminal SIGINT and literal Ctrl-C identically in every input
     * loop. Curses and editor state are touched here, never in the handler. */
    if (cancel_requested || c==3) {
        /* An external interrupt cancels typeahead too. A typed Ctrl-C stays
         * ordered with the surrounding keys and only cancels that input. */
        if (cancel_requested) flushinp();
        cancel_requested=0;
        ui->quit_hint_until=monotonic_ms()+QUIT_HINT_MS;
        return 27;
    }
    if (c!=ERR && c!=KEY_RESIZE) ui->quit_hint_until=0;
    return c;
}
[[gnu::format(printf, 3, 4)]]
static void say(editor *ui, bool error, const char *format, ...) {
    va_list args; va_start(args,format); vsnprintf(ui->message,sizeof(ui->message),format,args); va_end(args);
    ui->error=error;
}
static void paint(const editor *ui, int pair, int attrs) {
    attr_set((attr_t)attrs,(short)(ui->colors ? pair : 0),nullptr);
}
[[gnu::format(printf, 7, 8)]]
static void text_at(const editor *ui, int row, int col, int width, int pair, int attrs, const char *fmt, ...) {
    if (row<0 || row>=LINES || col<0 || col>=COLS || width<=0) return;
    char text[1024]; va_list args; va_start(args,fmt); vsnprintf(text,sizeof(text),fmt,args); va_end(args);
    if (width>COLS-col) width=COLS-col;
    paint(ui,pair,attrs); mvaddnstr(row,col,text,width); attrset(A_NORMAL);
}
static const char *mode_name(mode m) {
    static const char *names[]={"NORMAL","VISUAL","CHAIN","BUFFERS","EFFECTS","PARAMETERS","COMMAND"};
    return names[m];
}
static void clear_image(editor *ui) {
    if (!ui->image_visible) return;
    /* Clamp the old footprint after a terminal resize. */
    int rows=ui->displayed_rows, columns=ui->displayed_columns;
    if (rows>LINES-ui->displayed_row) rows=LINES-ui->displayed_row;
    if (columns>COLS-ui->displayed_col) columns=COLS-ui->displayed_col;
    pv_remove(stdout,ui->displayed_backend,ui->image_id,ui->displayed_row,ui->displayed_col,columns,rows);
    if (ui->displayed_backend==PV_ITERM) touchwin(stdscr);
    ui->image_visible=false;
}
static bool same_image(image_content a, image_content b) {
    return a.revision==b.revision && a.original==b.original && a.selection_on==b.selection_on && a.heat_on==b.heat_on &&
        a.selection.begin==b.selection.begin && a.selection.end==b.selection.end &&
        a.cursor.begin==b.cursor.begin && a.cursor.end==b.cursor.end;
}
static void prepare_image(editor *ui) {
    if (!ui->image_pending) {
        clear_image(ui); ui->image_dirty=false; ui->image_requested=false; return;
    }
    if (ui->image_visible && (ui->backend!=ui->displayed_backend || ui->image_row!=ui->displayed_row ||
        ui->image_col!=ui->displayed_col || ui->image_columns!=ui->displayed_columns || ui->image_rows!=ui->displayed_rows))
        clear_image(ui);
    image_content next={.revision=ui->original && !ui->overlay_heat ? 0 : ui->render_revision,
        .original=ui->original,.selection_on=ui->overlay_selection,.heat_on=ui->overlay_heat};
    if (ui->overlay_selection) { next.selection=ui->marks.selection; next.cursor=ui->marks.cursor; }
    /* Command prompts and unrelated text redraws must not upload the image again. */
    if (!ui->image_visible || !ui->image_requested || !same_image(next,ui->requested_image)) ui->image_dirty=true;
    ui->requested_image=next; ui->image_requested=true;
}
static void draw_overview(editor *ui, int row, int col, int width, int height) {
    const uint8_t *bytes=ui->original ? ui->doc->bytes : ui->rendered;
    pv_identify(&ui->image_layout,ui->doc,bytes);
    pv_mark(&ui->marks,ui->doc,&ui->model,ui->cursor);
    pv_layout *l=&ui->image_layout;
    if (l->image) text_at(ui,row,col,width,C_WAVE,A_BOLD,"IMAGE / %zux%zu",l->width,l->height);
    else text_at(ui,row,col,width,C_DIM,A_BOLD,"BYTE MAP / not an image");
    if (!ui->overlay_selection && !ui->overlay_heat) text_at(ui,row+1,col,width,C_DIM,0,"CLEAN / :overlay on");
    else {
        text_at(ui,row+1,col,width,ui->overlay_selection ? C_SELECT : C_DIM,A_BOLD,"sel");
        text_at(ui,row+1,col+4,width-4,ui->overlay_heat ? C_BUFFER : C_DIM,A_BOLD,"1");
        text_at(ui,row+1,col+6,width-6,ui->overlay_heat ? C_WARM : C_DIM,A_BOLD,"2");
        text_at(ui,row+1,col+8,width-8,ui->overlay_heat ? C_HOT : C_DIM,A_BOLD,"3+");
        text_at(ui,row+1,col+11,width-11,ui->overlay_selection ? C_MODE : C_DIM,A_BOLD,"+ cursor");
    }
    if (ui->backend==PV_OFF) { text_at(ui,row+2,col,width,C_DIM,0,"preview off / :preview auto"); return; }
    int w,h; pv_fit(l,width,height-3,ui->cell_ratio,&w,&h);
    if (w<1 || h<1) return;
    int left=col+(width-w)/2, top=row+2+(height-3-h)/2;
    bool native=l->image && (ui->backend==PV_KITTY || ui->backend==PV_ITERM);
    if (native) {
        ui->image_row=top; ui->image_col=left; ui->image_columns=w; ui->image_rows=h; ui->image_pending=true;
    } else {
        static const char ramp[]=" .:-=+*#%@";
        for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
            pv_cell c=pv_sample(l,bytes,ui->doc->size,&ui->marks,(size_t)x,(size_t)y,(size_t)w,(size_t)h);
            unsigned light=((unsigned)c.rgb[0]*3+(unsigned)c.rgb[1]*6+c.rgb[2])/10;
            chtype symbol=(chtype)ramp[light*9/255]; int pair=C_DIM,attrs=0;
            if (ui->overlay_heat && c.heat) { pair=c.heat==1 ? C_BUFFER : c.heat==2 ? C_WARM : C_HOT; if (!ui->colors) symbol=c.heat>2 ? '3' : (chtype)('0'+c.heat); }
            if (ui->overlay_selection && c.selected) { pair=C_SELECT; attrs=A_REVERSE; }
            if (ui->overlay_selection && c.cursor) { pair=C_MODE; symbol='+'; attrs=A_BOLD; }
            paint(ui,pair,attrs); mvaddch(top+y,left+x,symbol);
        }
        attrset(A_NORMAL);
    }
    text_at(ui,row+height-1,col,width,C_DIM,0,"%s / p/P %s",native ? pv_backend_name(ui->backend) : "text",ui->large_preview ? "shrink" : "expand");
}
static void send_image(editor *ui) {
    if (!ui->image_pending || !ui->image_dirty) return;
    uint64_t now=monotonic_ms();
    if (ui->image_visible && !ui->preview_immediate && now && now-ui->last_input_ms<PREVIEW_IDLE_MS) return;
    /* Consume this request even on allocation failure; do not retry every poll. */
    ui->image_dirty=false;
    const pv_layout *l=&ui->image_layout;
    double scale=fmin((double)(ui->image_columns*8)/(double)l->width,
                      (double)ui->image_rows*8*ui->cell_ratio/(double)l->height);
    scale=fmin(scale,fmin(640.0/(double)l->width,480.0/(double)l->height));
    unsigned w=(unsigned)fmax(1,round((double)l->width*scale)), h=(unsigned)fmax(1,round((double)l->height*scale));
    uint8_t *rgb=malloc((size_t)w*h*3);
    if (!rgb) { say(ui,true,"cannot allocate image thumbnail; :preview text"); return; }
    const uint8_t *bytes=ui->original ? ui->doc->bytes : ui->rendered;
    /* Coverage is aggregated at terminal-cell resolution, so even a one-byte
     * selection remains visible when a large image is reduced to a thumbnail. */
    size_t cells=(size_t)ui->image_rows*(size_t)ui->image_columns;
    pv_cell *coverage=malloc(cells*sizeof(*coverage));
    if (!coverage) { free(rgb); say(ui,true,"cannot allocate preview coverage; :preview text"); return; }
    for (int cy=0;cy<ui->image_rows;++cy) for (int cx=0;cx<ui->image_columns;++cx)
        coverage[(size_t)cy*(size_t)ui->image_columns+(size_t)cx]=pv_sample(l,bytes,ui->doc->size,&ui->marks,
            (size_t)cx,(size_t)cy,(size_t)ui->image_columns,(size_t)ui->image_rows);
    for (int cy=0;cy<ui->image_rows;++cy) for (int cx=0;cx<ui->image_columns;++cx) {
        size_t at=(size_t)cy*(size_t)ui->image_columns+(size_t)cx;
        pv_cell mark=coverage[at];
        bool top=cy==0 || !coverage[at-(size_t)ui->image_columns].selected;
        bool bottom=cy+1==ui->image_rows || !coverage[at+(size_t)ui->image_columns].selected;
        bool left=cx==0 || !coverage[at-1].selected;
        bool right=cx+1==ui->image_columns || !coverage[at+1].selected;
        unsigned x0=(unsigned)((size_t)cx*w/(size_t)ui->image_columns), x1=(unsigned)((size_t)(cx+1)*w/(size_t)ui->image_columns);
        unsigned y0=(unsigned)((size_t)cy*h/(size_t)ui->image_rows), y1=(unsigned)((size_t)(cy+1)*h/(size_t)ui->image_rows);
        for (unsigned y=y0;y<y1;++y) for (unsigned x=x0;x<x1;++x) {
            pv_cell c=pv_sample(l,bytes,ui->doc->size,nullptr,x,y,w,h);
            c.selected=mark.selected; c.cursor=mark.cursor; c.heat=mark.heat;
            uint8_t *pixel=rgb+((size_t)y*w+x)*3;
            pv_tint(c,ui->overlay_selection,ui->overlay_heat,pixel);
            if (ui->overlay_selection && mark.selected && !mark.cursor &&
                ((top && y==y0) || (bottom && y+1==y1) || (left && x==x0) || (right && x+1==x1))) {
                pixel[0]=0; pixel[1]=240; pixel[2]=255;
            }
        }
    }
    /* Keep the old frame on screen until its replacement is ready. */
    clear_image(ui); refresh();
    ui->image_visible=pv_send(stdout,ui->backend,ui->image_id,rgb,w,h,ui->image_row,ui->image_col,ui->image_columns,ui->image_rows);
    ui->displayed_backend=ui->backend;
    ui->displayed_row=ui->image_row; ui->displayed_col=ui->image_col;
    ui->displayed_columns=ui->image_columns; ui->displayed_rows=ui->image_rows;
    free(coverage); free(rgb);
}
static void header(editor *ui) {
    paint(ui,C_TITLE,A_BOLD); mvhline(0,0,' ',COLS);
    text_at(ui,0,1,COLS-2,C_TITLE,A_BOLD,"WRACK  /  %-10s  %s  %zu bytes  %s%s",mode_name(ui->mode),ui->doc->format,ui->doc->size,
            ui->original ? "ORIGINAL" : "PROCESSED",ui->dirty ? "  [+]" : "");
    if (!strcmp(ui->doc->format,"RAW/UNSAFE")) text_at(ui,1,1,COLS-2,C_LOCK,A_BOLD,"UNSAFE / all %zu bytes are editable, including headers",length(ui));
    else text_at(ui,1,1,COLS-2,C_LOCK,A_BOLD,"LOCKED header [0,%zu)  trailer [%zu,%zu) | editable data: %zu bytes",ui->doc->begin,ui->doc->end,ui->doc->size,length(ui));
}
static bool contains(const char *s, const char *needle) {
    if (!*needle) return true;
    for (;*s;++s) {
        size_t i=0;
        while (needle[i] && s[i] && tolower((unsigned char)s[i])==tolower((unsigned char)needle[i])) ++i;
        if (!needle[i]) return true;
    }
    return false;
}
static size_t matches(const editor *ui, size_t ids[64]) {
    size_t n=0;
    /* An exact name wins over description matches (pitch versus delay's pitch
     * control, or delay versus echo). Keep partial/description search intact. */
    for (int exact=1;exact>=0;--exact)
        for (size_t i=0;i<wr_effect_count() && n<64;++i) {
            const wr_effect_info *f=wr_effect_at(i);
            bool named=strlen(f->name)==strlen(ui->filter) && contains(f->name,ui->filter);
            if (named==(bool)exact && (contains(f->name,ui->filter) || contains(f->description,ui->filter))) ids[n++]=i;
        }
    return n;
}
static double seconds(const editor *ui, size_t bytes) { return (double)bytes/(ui->model.rate*(double)wr_codec_width(ui->model.codec)); }
static void target_line(editor *ui, int row, wb_region region) {
    char text[128]; wb_region_text(region,text,sizeof(text));
    size_t a=0,b=0; wr_error e={0};
    wr_codec codec=ui->model.codec; double rate=ui->model.rate;
    if (ui->mode==PARAMETERS && ui->editing) { codec=ui->model.actions[ui->selected].codec; rate=ui->model.actions[ui->selected].rate; }
    if (wb_resolve(region,length(ui),&a,&b,&e))
        text_at(ui,row,1,COLS-2,C_SELECT,A_BOLD,"TARGET [%s)  %zu bytes / %.3f ms  |  %s @ %.0f Hz",text,b-a,(double)(b-a)*1000/(rate*(double)wr_codec_width(codec)),wr_codec_name(codec),rate);
    else text_at(ui,row,1,COLS-2,C_ERROR,A_BOLD,"TARGET %s: %s",text,e.message);
}
static void draw_effects(editor *ui) {
    target_line(ui,3,ui->mode==PARAMETERS ? ui->target : ui->model.selection);
    const wr_effect_info *info;
    int left=COLS/3;
    if (ui->mode==EFFECTS) {
        size_t ids[64],n=matches(ui,ids);
        if (n && ui->effect_row>=n) ui->effect_row=n-1;
        text_at(ui,5,1,left-2,C_MODE,A_BOLD,"EFFECTS (%zu) / %s",n,*ui->filter ? ui->filter : "all");
        if (!n) { text_at(ui,7,1,COLS-2,C_ERROR,0,"No matches. / changes the filter; Esc returns."); return; }
        int rows=LINES-11;
        size_t first=ui->effect_row>=(size_t)rows ? ui->effect_row-(size_t)rows+1 : 0;
        for (int row=0;row<rows && first+(size_t)row<n;++row) {
            size_t idx=first+(size_t)row;
            const wr_effect_info *f=wr_effect_at(ids[idx]);
            text_at(ui,7+row,1,left-2,idx==ui->effect_row ? C_SELECT : C_WAVE,idx==ui->effect_row ? A_REVERSE|A_BOLD : 0,
                    "%c %-12s %s",idx==ui->effect_row ? '>' : ' ',f->name,f->bytewise ? "byte" : "DSP");
        }
        info=wr_effect_at(ids[ui->effect_row]);
    } else {
        info=wr_effect_at(ui->draft.effect);
        text_at(ui,5,1,left-2,C_MODE,A_BOLD,"%s %s",ui->editing ? "EDIT" : "APPLY",info->name);
        text_at(ui,7,1,left-2,C_DIM,0,"j/k or Tab: parameter");
        text_at(ui,8,1,left-2,C_DIM,0,"h/l or +/-: adjust");
        text_at(ui,9,1,left-2,C_DIM,0,"i / Space: exact value");
        text_at(ui,11,1,left-2,C_SELECT,A_BOLD,"Enter: apply to target");
        text_at(ui,12,1,left-2,C_DIM,0,"Esc: cancel");
    }
    text_at(ui,5,left+1,COLS-left-2,C_WAVE,A_BOLD,"%s / %s",info->name,info->bytewise ? "BYTE OPERATION" : "SAMPLE EFFECT");
    /* Wrap the description without writing over neighboring panels. */
    int avail=COLS-left-3; size_t desc_len=strlen(info->description);
    for (int row=0;row<2 && (size_t)row*(size_t)avail<desc_len;++row)
        text_at(ui,7+row,left+1,avail,C_DIM,0,"%s",info->description+(size_t)row*(size_t)avail);
    if (!info->parameter_count) text_at(ui,10,left+1,avail,C_SELECT,A_BOLD,"No parameters. Enter applies %s.",info->name);
    for (size_t i=0;i<info->parameter_count;++i) {
        const wr_parameter *p=info->parameters+i;
        bool active=ui->mode==PARAMETERS && ui->parameter==i;
        double v=ui->mode==PARAMETERS ? ui->draft.params[i] : p->initial;
        text_at(ui,10+(int)i,left+1,avail,active ? C_SELECT : C_WAVE,active ? A_REVERSE : 0,
                "%c %-10s %g  [%g..%g%s]",active ? '>' : ' ',p->name,v,p->minimum,p->maximum,p->integer ? " int" : "");
    }
    text_at(ui,LINES-3,1,COLS-2,C_MODE,A_BOLD,ui->mode==EFFECTS ? "j/k browse   / search   Enter configure   Esc return   : command" : "Enter apply   i exact value   h/l adjust   Tab next   Esc cancel");
}
static void draw_workbench(editor *ui) {
    int right=COLS/3; if (right>52) right=52;
    int split=COLS-right, width=split-3, top=5, bottom=LINES-12;
    int center=(top+bottom)/2, half=(bottom-top)/2;
    size_t a=0,b=0; wr_error e={0}; bool valid=wb_resolve(ui->model.selection,length(ui),&a,&b,&e);
    text_at(ui,3,1,width,C_WAVE,A_BOLD,"DATA / %s @ %.0f Hz | %.3f s",wr_codec_name(ui->model.codec),ui->model.rate,seconds(ui,length(ui)));
    const uint8_t *bytes=(ui->original ? ui->doc->bytes : ui->rendered)+ui->doc->begin;
    size_t sw=wr_codec_width(ui->model.codec);
    for (int x=0;x<width;++x) {
        size_t lo=ui->origin+(size_t)((long double)ui->span*x/width);
        size_t hi=ui->origin+(size_t)((long double)ui->span*(x+1)/width);
        if (hi==lo && hi<length(ui)) ++hi;
        bool chosen=valid && lo<b && hi>a;
        paint(ui,chosen ? C_SELECT : C_WAVE,chosen ? A_BOLD : 0);
        mvaddch(center,x+1,chosen ? '=' : '-');
        double low=1,high=-1;
        size_t stride=(hi-lo)/96; if (stride<sw) stride=sw; stride-=stride%sw;
        size_t at=lo; if (at%sw && at<hi) ++at;
        for (;at<hi && length(ui)-at>=sw;) {
            double v=wr_decode(bytes+at,ui->model.codec); low=fmin(low,v); high=fmax(high,v);
            if (hi-at<=stride) break;
            at+=stride;
        }
        if (low<=high) for (int y=center-(int)round(high*half);y<=center-(int)round(low*half);++y) mvaddch(y,x+1,chosen ? '#' : '|');
        if (ui->cursor>=lo && (ui->cursor<hi || (ui->cursor==length(ui) && x==width-1))) {
            paint(ui,C_MODE,A_BOLD); mvaddch(bottom+1,x+1,'^');
        }
        for (unsigned n=1;n<=9;++n) if (ui->model.buffers[n].set) {
            size_t ra,rb;
            if (wb_resolve(ui->model.buffers[n],length(ui),&ra,&rb,&e) && ra>=lo && ra<hi) {
                paint(ui,C_BUFFER,A_BOLD); mvaddch(top-1,x+1,(chtype)('0'+n));
            }
        }
    }
    text_at(ui,bottom+2,1,width,C_DIM,0,"%.3fs [%zu]     view to %.3fs [%zu]",seconds(ui,ui->origin),ui->origin,seconds(ui,ui->origin+ui->span),ui->origin+ui->span);
    text_at(ui,bottom+3,1,width,C_MODE,0,"cursor +%zu / file @%zu / %.3f ms",ui->cursor,ui->doc->begin+ui->cursor,seconds(ui,ui->cursor)*1000);
    if (valid) text_at(ui,bottom+4,1,width,C_SELECT,A_BOLD,"SELECT [%zu,%zu) / %zu bytes / %.3f ms",a,b,b-a,seconds(ui,b-a)*1000);
    else text_at(ui,bottom+4,1,width,C_ERROR,A_BOLD,"SELECT: %s",e.message);
    size_t at=ui->cursor<length(ui) ? ui->cursor : length(ui) ? length(ui)-1 : 0; at-=at%8;
    text_at(ui,bottom+5,1,width,C_DIM,0,"%08zx:",ui->doc->begin+at);
    for (size_t j=0;j<8 && at+j<length(ui);++j)
        text_at(ui,bottom+5,12+(int)j*3,3,C_WAVE,at+j==ui->cursor ? A_REVERSE : 0,"%02x",bytes[at+j]);
    paint(ui,C_DIM,0); mvvline(2,split,ACS_VLINE,LINES-6);
    if (ui->mode==BUFFERS) text_at(ui,3,split+2,right-3,C_MODE,A_BOLD,"REGION BUFFERS");
    else text_at(ui,3,split+2,right-3,ui->mode==CHAIN ? C_MODE : C_DIM,A_BOLD,"EFFECT CHAIN / %zu",ui->model.count);
    int overview=LINES-6-(LINES-10)/2;
    if (ui->mode==BUFFERS) {
        unsigned rows=(unsigned)(overview-5);
        unsigned first=ui->buffer_row>rows ? (unsigned)ui->buffer_row-rows+1 : 1;
        for (unsigned i=first;i<=9 && i<first+rows;++i) {
            char range[128]; wb_region_text(ui->model.buffers[i],range,sizeof(range));
            text_at(ui,5+(int)(i-first),split+2,right-3,C_BUFFER,ui->buffer_row==i ? A_REVERSE : 0,
                    "%u %s",i,ui->model.buffers[i].set ? range : "-- empty --");
        }
    } else {
        int rows=(overview-5)/2;
        size_t first=ui->selected>=(size_t)rows ? ui->selected-(size_t)rows+1 : 0;
        if (!ui->model.count) {
            text_at(ui,6,split+2,right-3,C_DIM,0,"No effects yet.");
            text_at(ui,8,split+2,right-3,C_SELECT,0,"v select a region");
            text_at(ui,9,split+2,right-3,C_SELECT,0,"e choose an effect");
        }
        for (int row=0;row<rows && first+(size_t)row<ui->model.count;++row) {
            size_t i=first+(size_t)row; const wb_action *action=ui->model.actions+i;
            bool selected=i==ui->selected && ui->mode==CHAIN;
            char range[128]; wb_region_text(action->region,range,sizeof(range));
            text_at(ui,5+row*2,split+2,right-3,action->effect.enabled ? C_WAVE : C_DIM,selected ? A_REVERSE|A_BOLD : 0,
                    "%c %zu %s",action->effect.enabled ? '+' : '-',i+1,wr_effect_at(action->effect.effect)->name);
            text_at(ui,6+row*2,split+3,right-4,C_DIM,0,"[%s) %s",range,wr_codec_name(action->codec));
        }
    }
    draw_overview(ui,overview,split+2,right-3,LINES-5-overview);
    text_at(ui,LINES-5,1,COLS-2,C_BUFFER,A_BOLD,"REGISTERS   yN store / 'N recall:");
    for (unsigned i=1;i<=9;++i) text_at(ui,LINES-5,34+(int)(i-1)*4,3,ui->model.buffers[i].set ? C_BUFFER : C_DIM,ui->model.buffers[i].set ? A_REVERSE : 0," %u ",i);
    const char *hint=ui->mode==VISUAL ? "h/l extend  H/L byte  Enter accept  e effects  r reverse  yN store  Esc cancel" :
        ui->mode==CHAIN ? "j/k select  e edit  t bypass  d delete  J/K move  Enter target  Tab buffers" :
        ui->mode==BUFFERS ? "j/k choose  Enter recall  y store selection  d clear  Tab waveform" :
        "v select  e effects  a type  r reverse  Tab chain  +/- zoom  : command  ? help";
    text_at(ui,LINES-3,1,COLS-2,C_MODE,A_BOLD,"%s",hint);
}
static void draw(editor *ui) {
    ui->image_pending=false;
    erase();
    if (LINES<24 || COLS<80) {
        prepare_image(ui);
        mvaddnstr(0,0,"wrack needs 80x24. Resize the terminal; :q! exits.",COLS-1); refresh(); return;
    }
    struct winsize ws={0}; ui->cell_ratio=2;
    if (ioctl(STDOUT_FILENO,TIOCGWINSZ,&ws)==0 && ws.ws_xpixel && ws.ws_ypixel && ws.ws_row && ws.ws_col)
        ui->cell_ratio=((double)ws.ws_ypixel/ws.ws_row)/((double)ws.ws_xpixel/ws.ws_col);
    header(ui);
    if (ui->mode==EFFECTS || ui->mode==PARAMETERS) draw_effects(ui);
    else if (ui->large_preview) {
        target_line(ui,3,ui->model.selection);
        draw_overview(ui,5,2,COLS-4,LINES-10);
        text_at(ui,LINES-4,1,COLS-2,C_DIM,0,"Overlay %s / O toggle | yellow 1, orange 2, red 3+ effects",
            ui->overlay_selection || ui->overlay_heat ? "ON" : "OFF");
        text_at(ui,LINES-3,1,COLS-2,C_MODE,A_BOLD,"p/P/Esc close   h/l move   v select   e effects   r reverse   ? help");
    } else draw_workbench(ui);
    text_at(ui,LINES-2,1,COLS-2,C_DIM,0,"u undo(%zu) ^R redo(%zu) o original O overlay p/P preview ? help",ui->undo_count,ui->redo_count);
    text_at(ui,LINES-1,0,COLS-1,ui->error && !ui->quit_hint_until ? C_ERROR : C_SELECT,0,"%s",
        ui->quit_hint_until ? "Ctrl-C cancels; use :q to quit, :x to save image+recipe and quit." : ui->message);
    prepare_image(ui);
    refresh();
    send_image(ui);
}
static void complete(char *out, size_t capacity) {
    static const char *commands[]={"apply","select","duration","goto","store","recall","buffers","effects","codec","rate","seed","write","save","read","undo","redo","repeat","render","preview","overlay","help","quit","xit"};
    if (strchr(out,' ')) return;
    if (!strcmp(out,"s")) { snprintf(out,capacity,"save"); return; }
    size_t n=strlen(out);
    for (size_t i=0;i<sizeof(commands)/sizeof(*commands);++i) if (n && !strncmp(commands[i],out,n)) { snprintf(out,capacity,"%s",commands[i]); return; }
    for (size_t i=0;i<wr_effect_count();++i) if (n && !strncmp(wr_effect_at(i)->name,out,n)) { snprintf(out,capacity,"%s",wr_effect_at(i)->name); return; }
}
static bool prompt(editor *ui, const char *label, char *out, size_t capacity, bool history) {
    mode previous=ui->mode; draw(ui); ui->mode=COMMAND; header(ui);
    size_t len=strlen(out),pos=len,hi=ui->command_count; char scratch[WR_LINE_SIZE]; snprintf(scratch,sizeof(scratch),"%s",out);
    curs_set(1); bool accepted=false;
    while (!interrupted) {
        int room=COLS-(int)strlen(label)-2; if (room<1) room=1;
        size_t first=pos>=(size_t)room ? pos-(size_t)room+1 : 0;
        move(LINES-1,0); clrtoeol(); paint(ui,C_SELECT,A_BOLD); addnstr(label,COLS-1);
        addnstr(out+first,room); move(LINES-1,(int)strlen(label)+(int)(pos-first)); refresh();
        int c=read_key(ui);
        if (c==ERR) { send_image(ui); continue; }
        ui->last_input_ms=monotonic_ms();
        if (c==KEY_RESIZE) { clear_image(ui); ui->mode=previous; draw(ui); ui->mode=COMMAND; header(ui); continue; }
        if (c==27) break;
        if (c=='\n' || c=='\r' || c==KEY_ENTER) { accepted=true; break; }
        if (c==KEY_LEFT) { if (pos) --pos; }
        else if (c==KEY_RIGHT) { if (pos<len) ++pos; }
        else if (c==KEY_HOME || c==1) pos=0;
        else if (c==KEY_END || c==5) pos=len;
        else if (c==21) { *out=0; len=pos=0; }
        else if (c==KEY_BACKSPACE || c==127 || c==8) { if (pos) { memmove(out+pos-1,out+pos,len-pos+1); --pos; --len; } }
        else if (c==KEY_DC) { if (pos<len) { memmove(out+pos,out+pos+1,len-pos); --len; } }
        else if (history && (c==KEY_UP || c==KEY_DOWN)) {
            if (c==KEY_UP && hi) --hi;
            if (c==KEY_DOWN && hi<ui->command_count) ++hi;
            snprintf(out,capacity,"%s",hi==ui->command_count ? scratch : ui->commands[hi]); len=pos=strlen(out);
        } else if (history && c=='\t') { complete(out,capacity); len=pos=strlen(out); }
        else if (c>=32 && c<=126 && len+1<capacity) { memmove(out+pos+1,out+pos,len-pos+1); out[pos++]=(char)c; ++len; }
    }
    if (accepted && history && *out) {
        if (ui->command_count==COMMAND_HISTORY) { memmove(ui->commands,ui->commands+1,(COMMAND_HISTORY-1)*sizeof(*ui->commands)); --ui->command_count; }
        snprintf(ui->commands[ui->command_count++],WR_LINE_SIZE,"%s",out);
    }
    if (!accepted) snprintf(out,capacity,"%s",scratch);
    curs_set(0); ui->mode=previous; return accepted;
}
static void processing_status(editor *ui) {
    /* Paint only the status row: leave native image placements/cache alone.
     * Disable curses' typeahead optimization for this flush so queued keys
     * cannot defer the indicator until after the expensive work completes. */
    move(LINES-1,0); clrtoeol();
    text_at(ui,LINES-1,0,COLS-1,C_BUFFER,A_BOLD,"%s",ui->message);
    typeahead(-1); refresh(); fflush(stdout); typeahead(STDIN_FILENO);
}
static void render_progress(const wr_progress *progress, void *user) {
    editor *ui=user; uint64_t now=monotonic_ms();
    if (progress->fraction>0 && progress->fraction<1 && now && now-ui->progress_painted<PROGRESS_MS) return;
    ui->progress_painted=now;
    double elapsed=now>=ui->processing_started ? (double)(now-ui->processing_started)/1000 : 0;
    say(ui,false,"%c Processing %zu/%zu %s: %3.0f%% | %.1fs; may take a while",
        "|/-\\"[ui->progress_frame++%4],progress->effect,progress->effects,progress->name,
        floor(progress->fraction*100),elapsed);
    processing_status(ui);
}
static bool render_model(editor *ui, const wb_model *model, wr_error *e) {
    if (ui->terminal_ready) {
        ui->processing_started=monotonic_ms(); ui->progress_painted=0; ui->progress_frame=0;
        say(ui,false,"Processing effect chain; this may take a while...");
        processing_status(ui);
    }
    wr_program p={0}; if (!wb_export(model,&p,e)) return false;
    uint8_t *bytes=malloc(ui->doc->size ? ui->doc->size : 1);
    if (!bytes) { wr_program_free(&p); return wr_fail(e,"cannot allocate preview"); }
    memcpy(bytes,ui->doc->bytes,ui->doc->size);
    wr_document doc=*ui->doc; doc.bytes=bytes; wr_report report;
    bool ok=wr_apply_with_progress(&doc,&p,&report,e,ui->terminal_ready ? render_progress : nullptr,ui);
    wr_program_free(&p);
    if (!ok) { free(bytes); return false; }
    free(ui->rendered); ui->rendered=bytes; ui->report=report; ui->original=false; ++ui->render_revision; return true;
}
static void clear_history(wb_model *history, size_t *count) { while (*count) wb_free(history+--*count); }
static void push_history(wb_model *history, size_t *count, wb_model *owned) {
    if (*count==HISTORY) { wb_free(history); memmove(history,history+1,(HISTORY-1)*sizeof(*history)); --*count; }
    history[(*count)++]=*owned; wb_init(owned);
}
static bool candidate(editor *ui, wb_model *m) {
    wb_init(m); wr_error e={0};
    if (!wb_clone(m,&ui->model,&e)) { say(ui,true,"%s",e.message); return false; } return true;
}
static bool commit(editor *ui, wb_model *m, bool render) {
    wr_error e={0}; wr_program check={0};
    bool ok=render ? render_model(ui,m,&e) : wb_export(m,&check,&e);
    wr_program_free(&check);
    if (!ok) { say(ui,true,"%s",e.message); wb_free(m); return false; }
    push_history(ui->undo,&ui->undo_count,&ui->model); clear_history(ui->redo,&ui->redo_count);
    ui->model=*m; wb_init(m); ui->dirty=true;
    if (ui->selected>=ui->model.count) ui->selected=ui->model.count ? ui->model.count-1 : 0;
    if (render) say(ui,false,"rendered %zu effects; %zu data bytes changed",ui->report.effects,ui->report.changed_bytes);
    return true;
}
static void undo_redo(editor *ui, bool redo) {
    wb_model *from=redo ? ui->redo : ui->undo, *to=redo ? ui->undo : ui->redo;
    size_t *nf=redo ? &ui->redo_count : &ui->undo_count, *nt=redo ? &ui->undo_count : &ui->redo_count;
    if (!*nf) { say(ui,false,"nothing to %s",redo ? "redo" : "undo"); return; }
    wr_error e={0};
    if (!render_model(ui,from+*nf-1,&e)) { say(ui,true,"%s",e.message); return; }
    push_history(to,nt,&ui->model); ui->model=from[--*nf]; wb_init(from+*nf); ui->dirty=true;
    if (ui->selected>=ui->model.count) ui->selected=ui->model.count ? ui->model.count-1 : 0;
    say(ui,false,"%s; %zu effects",redo ? "redone" : "undone",ui->model.count);
}
static void keep_visible(editor *ui) {
    size_t n=length(ui);
    if (ui->cursor>n) ui->cursor=n;
    if (ui->span>n) ui->span=n;
    if (ui->cursor<ui->origin) ui->origin=ui->cursor;
    if (ui->cursor>=ui->origin+ui->span && ui->span) ui->origin=ui->cursor-ui->span+1;
    if (ui->origin>n-ui->span) ui->origin=n-ui->span;
}
static void visual_motion(editor *ui) {
    if (ui->mode==VISUAL) ui->model.selection=wb_bytes(ui->cursor<ui->anchor ? ui->cursor : ui->anchor,ui->cursor>ui->anchor ? ui->cursor : ui->anchor);
    keep_visible(ui);
}
static bool apply_effect(editor *ui, const char *text, wb_region region) {
    size_t a,b; wr_error e={0};
    if (!wb_resolve(region,length(ui),&a,&b,&e)) { say(ui,true,"%s",e.message); return false; }
    if (a==b) { say(ui,true,"empty selection; extend it or :select all"); return false; }
    wb_model m; if (!candidate(ui,&m)) return false;
    if (!wb_add_effect(&m,text,region,&e)) { say(ui,true,"%s",e.message); wb_free(&m); return false; }
    if (!commit(ui,&m,true)) return false;
    ui->selected=ui->model.count-1; ui->mode=NORMAL; return true;
}
static void repeat_effect(editor *ui) {
    wb_model m; if (!candidate(ui,&m)) return;
    wr_error e={0};
    if (!wb_repeat_effect(&m,&e)) { say(ui,true,"%s",e.message); wb_free(&m); return; }
    if (commit(ui,&m,true)) { ui->selected=ui->model.count-1; ui->mode=NORMAL; }
}
static void buffer_store(editor *ui, unsigned n) {
    wb_model m; if (!candidate(ui,&m)) return;
    m.buffers[n]=m.selection;
    if (commit(ui,&m,false)) say(ui,false,"stored selection in buffer %u; '%u recalls, :apply @%u EFFECT targets it",n,n,n);
}
static void buffer_recall(editor *ui, unsigned n) {
    size_t a,b; wr_error e={0};
    if (!wb_resolve(ui->model.buffers[n],length(ui),&a,&b,&e)) { say(ui,true,"buffer %u: %s",n,e.message); return; }
    ui->model.selection=ui->model.buffers[n]; ui->cursor=a; ui->mode=NORMAL; keep_visible(ui);
    say(ui,false,"buffer %u selected: [%zu,%zu), %.3f ms",n,a,b,seconds(ui,b-a)*1000);
}
static void start_parameters(editor *ui, size_t effect, bool editing) {
    ui->editing=editing; ui->parameter=0;
    if (editing) { ui->draft=ui->model.actions[ui->selected].effect; ui->target=ui->model.actions[ui->selected].region; }
    else {
        ui->draft=(wr_instruction){.kind=WR_EFFECT,.effect=effect,.enabled=true};
        const wr_effect_info *info=wr_effect_at(effect);
        for (size_t i=0;i<info->parameter_count;++i) ui->draft.params[i]=info->parameters[i].initial;
        ui->target=ui->model.selection;
    }
    ui->mode=PARAMETERS; say(ui,false,"adjust parameters; Enter applies, Esc cancels");
}
static void finish_parameters(editor *ui) {
    char line[WR_LINE_SIZE]; wr_error e={0};
    if (!wb_effect_text(&ui->draft,line,sizeof(line),&e)) { say(ui,true,"%s",e.message); return; }
    if (!ui->editing) { apply_effect(ui,line,ui->target); return; }
    wr_program p={0};
    if (!wr_program_add(&p,line,&e)) { say(ui,true,"%s",e.message); return; }
    wb_model m; if (candidate(ui,&m)) {
        m.actions[ui->selected].effect=p.items[0];
        if (commit(ui,&m,true)) ui->mode=CHAIN;
    }
    wr_program_free(&p);
}
static bool write_output(editor *ui, const char *path, bool force) {
    if (!*path) path=ui->output;
    if (!strcmp(path,"-") || strlen(path)>=sizeof(ui->output)) { say(ui,true,"write needs a named path of at most 1023 bytes"); return false; }
    if (app_same_destination(path,ui->recipe)) { say(ui,true,"image and recipe need different paths; :save PATH chooses the recipe"); return false; }
    wr_error e={0};
    if (!app_write(path,ui->rendered,ui->doc->size,force || ui->force,&e)) { say(ui,true,"%s",e.message); return false; }
    char copy[1024]; snprintf(copy,sizeof(copy),"%s",path); strcpy(ui->output,copy);
    ui->output_saved=true; ui->output_revision=ui->render_revision;
    say(ui,false,"wrote %s",ui->output); return true;
}
static bool save_recipe(editor *ui, const char *path, bool force) {
    if (!*path) path=ui->recipe;
    if (!strcmp(path,"-") || strlen(path)>=sizeof(ui->recipe)) { say(ui,true,"save needs a named path of at most 1023 bytes"); return false; }
    if (app_same_destination(path,ui->output) || app_same_destination(path,ui->input)) {
        say(ui,true,"recipe must differ from the input image and output image paths"); return false;
    }
    wr_program p={0}; wr_error e={0};
    bool ok=wb_export(&ui->model,&p,&e) && app_save_recipe(path,&p,force || ui->force,&e);
    if (!ok) say(ui,true,"%s",e.message);
    else { char copy[1024]; snprintf(copy,sizeof(copy),"%s",path); strcpy(ui->recipe,copy); ui->dirty=false; ui->recipe_saved=true; say(ui,false,"saved recipe and numbered buffers: %s",ui->recipe); }
    wr_program_free(&p); return ok;
}
static void save_exit(editor *ui, const char *path, bool force) {
    if (!*path) path=ui->output;
    if (!strcmp(path,"-") || strlen(path)>=sizeof(ui->output)) { say(ui,true,"x needs a named image path of at most 1023 bytes"); return; }
    if (app_same_destination(path,ui->recipe)) { say(ui,true,"image and recipe need different paths; :save PATH chooses the recipe"); return; }
    bool write_image=!ui->output_saved || ui->output_revision!=ui->render_revision || strcmp(path,ui->output);
    if (write_image && !write_output(ui,path,force)) return;
    if ((!ui->recipe_saved || ui->dirty) && !save_recipe(ui,"",force)) {
        char failure[sizeof(ui->message)]; strcpy(failure,ui->message);
        say(ui,true,"image saved; recipe not saved: %s",failure); return;
    }
    ui->running=false;
}
/* Layout and drawing share the same wrapping pass, so every character remains
 * reachable after a resize. A null editor measures without touching curses. */
static void help_text(const editor *ui, const char *text, int col, int width,
                      int first, int height, int *line, bool command_text) {
    do {
        size_t n=strlen(text), take=n;
        if (take>(size_t)width) {
            take=(size_t)width;
            while (take && text[take]!=' ') --take;
            if (!take) take=(size_t)width;
        }
        if (ui && *line>=first && *line<first+height)
            text_at(ui,4+*line-first,col+(command_text ? 0 : 1),width,
                command_text ? C_SELECT : C_DIM,command_text ? A_BOLD : 0,"%.*s",(int)take,text);
        ++*line; text+=take;
        while (*text==' ') ++text;
    } while (*text);
}
static int help_column_text(const editor *ui, const help_column *column,
                            int col, int width, int first, int height) {
    int line=0;
    if (column->entries) {
        for (const help_entry *entry=column->entries;entry->command;++entry) {
            help_text(ui,entry->command,col,width,first,height,&line,true);
            help_text(ui,entry->description,col,width-1,first,height,&line,false);
            ++line;
        }
    } else {
        for (size_t i=0;i<wr_effect_count();++i) {
            const wr_effect_info *info=wr_effect_at(i);
            if (info->bytewise!=(column->effects==2)) continue;
            help_text(ui,info->name,col,width,first,height,&line,true);
            help_text(ui,info->description,col,width-1,first,height,&line,false);
            for (size_t p=0;p<info->parameter_count;++p) {
                const wr_parameter *param=info->parameters+p; char value[160];
                snprintf(value,sizeof(value),"%s=%.15g (%.15g .. %.15g%s)",param->name,param->initial,
                    param->minimum,param->maximum,param->integer ? "; integer" : "");
                help_text(ui,value,col,width-1,first,height,&line,false);
            }
            if (!info->parameter_count) help_text(ui,"No parameters.",col,width-1,first,height,&line,false);
            ++line;
        }
    }
    return line ? line-1 : 0;
}
static void help(editor *ui, int page) {
    ui->image_pending=false; ui->image_dirty=false; ui->image_requested=false;
    clear_image(ui);
    enum { PAGE_COUNT=sizeof(help_pages)/sizeof(*help_pages) };
    int column=0, offsets[PAGE_COUNT][3]={0}, limits[3]={0};
    bool redraw=true;
    while (!interrupted) {
        int height=LINES-7;
        if (redraw) {
            erase();
            if (COLS<80 || LINES<24) {
                text_at(ui,0,0,COLS,C_TITLE,A_BOLD,"WRACK HELP");
                text_at(ui,2,0,COLS,C_ERROR,0,"Resize to 80x24; Esc/Ctrl-C/q/? closes help.");
            } else {
                text_at(ui,0,1,12,C_TITLE,A_BOLD,"WRACK HELP");
                int tab=14;
                for (int p=0;p<PAGE_COUNT;++p) {
                    text_at(ui,0,tab,COLS-tab,p==page ? C_TITLE : C_MODE,A_BOLD,"%d %s",p+1,help_pages[p].title);
                    tab+=(int)strlen(help_pages[p].title)+5;
                }
                text_at(ui,1,1,COLS-2,C_DIM,0,"%s",help_pages[page].note);
                for (int c=0;c<3;++c) {
                    int left=1+c*(COLS-1)/3, right=(c+1)*(COLS-1)/3, width=right-left-1;
                    const help_column *section=help_pages[page].columns+c;
                    int total=help_column_text(nullptr,section,left,width,0,height);
                    limits[c]=total>height ? total-height : 0;
                    if (offsets[page][c]>limits[c]) offsets[page][c]=limits[c];
                    int first=offsets[page][c];
                    if (c<2) { paint(ui,C_DIM,A_DIM); mvvline(3,right,ACS_VLINE,LINES-5); attrset(A_NORMAL); }
                    text_at(ui,3,left,width,c==column ? C_TITLE : C_MODE,A_BOLD,"%c %s",c==column ? '>' : ' ',section->title);
                    help_column_text(ui,section,left,width,first,height);
                    text_at(ui,LINES-3,left,width,c==column ? C_SELECT : C_DIM,0,"%d-%d/%d %s",first+1,
                        first+height<total ? first+height : total,total,first<limits[c] ? "[more]" : "[end]");
                }
                text_at(ui,LINES-2,1,COLS-2,C_MODE,A_BOLD,"Tab/Shift-Tab column  j/k/Up/Down scroll  PgUp/PgDn  g/G/Home/End");
                text_at(ui,LINES-1,1,COLS-2,C_MODE,A_BOLD,"h/l/Left/Right or 1-5 section  Esc/Ctrl-C/q/? close");
            }
            refresh(); redraw=false;
        }
        int c=read_key(ui);
        if (c==27 || c=='q' || c=='?') break;
        if (c==ERR) continue;
        redraw=true;
        if (c==KEY_RESIZE || COLS<80 || LINES<24) continue;
        int *first=&offsets[page][column], limit=limits[column];
        if (c=='\t') column=(column+1)%3;
        else if (c==KEY_BTAB) column=(column+2)%3;
        else if (c=='h' || c==KEY_LEFT) page=(page+PAGE_COUNT-1)%PAGE_COUNT;
        else if (c=='l' || c==KEY_RIGHT) page=(page+1)%PAGE_COUNT;
        else if (c>='1' && c<'1'+PAGE_COUNT) page=c-'1';
        else if ((c=='j' || c==KEY_DOWN) && *first<limit) ++*first;
        else if ((c=='k' || c==KEY_UP) && *first) --*first;
        else if (c==KEY_NPAGE) *first=limit-*first<height ? limit : *first+height;
        else if (c==KEY_PPAGE) *first=*first<height ? 0 : *first-height;
        else if (c=='g' || c==KEY_HOME) *first=0;
        else if (c=='G' || c==KEY_END) *first=limit;
        else redraw=false;
    }
}
static bool slot(const char *arg, unsigned *n) {
    if (*arg<'1' || *arg>'9' || arg[1]) return false;
    *n=(unsigned)(*arg-'0'); return true;
}
static void set_overlay(editor *ui, const char *setting) {
    if (!*setting || !strcmp(setting,"toggle")) setting=ui->overlay_selection || ui->overlay_heat ? "off" : "on";
    if (strcmp(setting,"on") && strcmp(setting,"both") && strcmp(setting,"selection") && strcmp(setting,"heat") && strcmp(setting,"off")) {
        say(ui,true,"overlay: toggle, on, off, both, selection, heat"); return;
    }
    ui->overlay_selection=!strcmp(setting,"on") ? ui->saved_overlay_selection : !strcmp(setting,"both") || !strcmp(setting,"selection");
    ui->overlay_heat=!strcmp(setting,"on") ? ui->saved_overlay_heat : !strcmp(setting,"both") || !strcmp(setting,"heat");
    if (ui->overlay_selection || ui->overlay_heat) { ui->saved_overlay_selection=ui->overlay_selection; ui->saved_overlay_heat=ui->overlay_heat; }
    const char *active=ui->overlay_selection ? (ui->overlay_heat ? "both" : "selection") : ui->overlay_heat ? "heat" : "off";
    say(ui,false,"overlay %s; O or :overlay toggles clean / annotated preview",active);
}
static void command(editor *ui, char *line) {
    while (isspace((unsigned char)*line)) ++line;
    size_t len=strlen(line); while (len && isspace((unsigned char)line[len-1])) line[--len]=0;
    char *arg=line; while (*arg && !isspace((unsigned char)*arg)) ++arg;
    if (*arg) *arg++=0;
    while (isspace((unsigned char)*arg)) ++arg;
    bool bang=false; len=strlen(line); if (len && line[len-1]=='!') { line[len-1]=0; bang=true; }
    wr_error e={0}; unsigned n;
    if (!*line) return;
    if (!strcmp(line,"q") || !strcmp(line,"quit")) {
        if (ui->dirty && !bang) say(ui,true,"unsaved recipe/buffers; :save PATH or :q! to discard"); else ui->running=false;
    } else if (!strcmp(line,"x") || !strcmp(line,"xit")) {
        save_exit(ui,arg,bang);
    } else if (!strcmp(line,"effects")) {
        snprintf(ui->filter,sizeof(ui->filter),"%s",arg); ui->effect_row=0; ui->mode=EFFECTS;
    } else if (!strcmp(line,"buffers")) { ui->mode=BUFFERS; ui->buffer_row=1; }
    else if (!strcmp(line,"preview")) {
        if (!*arg) ui->large_preview=!ui->large_preview;
        else if (!strcmp(arg,"large")) ui->large_preview=true;
        else if (!strcmp(arg,"small")) ui->large_preview=false;
        else if (!strcmp(arg,"auto")) ui->backend=pv_detect();
        else if (!strcmp(arg,"text")) ui->backend=PV_TEXT;
        else if (!strcmp(arg,"kitty")) ui->backend=PV_KITTY;
        else if (!strcmp(arg,"iterm")) ui->backend=PV_ITERM;
        else if (!strcmp(arg,"off")) ui->backend=PV_OFF;
        else if (!strcmp(arg,"immediate")) ui->preview_immediate=true;
        else if (!strcmp(arg,"deferred")) ui->preview_immediate=false;
        else { say(ui,true,"preview: large, small, auto, text, kitty, iterm, off, immediate, deferred"); return; }
        if (ui->mode==EFFECTS || (ui->large_preview && ui->mode!=VISUAL)) ui->mode=NORMAL;
        say(ui,false,"preview %s / %s / %s; :overlay off shows the clean result",pv_backend_name(ui->backend),ui->large_preview ? "large" : "small",
            ui->preview_immediate ? "immediate" : "deferred (200ms idle)");
    } else if (!strcmp(line,"overlay")) {
        set_overlay(ui,arg);
    }
    else if (!strcmp(line,"help")) help(ui,0);
    else if (!strcmp(line,"undo")) undo_redo(ui,false);
    else if (!strcmp(line,"redo")) undo_redo(ui,true);
    else if (!strcmp(line,"repeat")) {
        if (*arg) say(ui,true,"usage: :repeat (no arguments)");
        else repeat_effect(ui);
    }
    else if (!strcmp(line,"render")) {
        if (!render_model(ui,&ui->model,&e)) say(ui,true,"%s",e.message);
        else say(ui,false,"rendered %zu effects; %zu bytes changed",ui->report.effects,ui->report.changed_bytes);
    } else if (!strcmp(line,"write") || !strcmp(line,"w")) write_output(ui,arg,bang);
    else if (!strcmp(line,"save") || !strcmp(line,"s")) save_recipe(ui,arg,bang);
    else if (!strcmp(line,"read")) {
        wr_program p={0}; wb_model m; wb_init(&m);
        if (!app_load_recipe(arg,&p,&e) || !wb_import(&m,&p,&e)) { say(ui,true,"%s",e.message); wb_free(&m); }
        else if (commit(ui,&m,true)) { ui->mode=NORMAL; say(ui,false,"loaded %s (u restores previous session)",arg); }
        wr_program_free(&p);
    } else if (!strcmp(line,"store") || !strcmp(line,"recall")) {
        if (!slot(arg,&n)) say(ui,true,"buffer number must be 1..9");
        else if (!strcmp(line,"store")) buffer_store(ui,n); else buffer_recall(ui,n);
    } else if (!strcmp(line,"select") || !strcmp(line,"range")) {
        if (!wb_select(&ui->model,arg,length(ui),&e)) say(ui,true,"%s",e.message);
        else { size_t a,b; wb_resolve(ui->model.selection,length(ui),&a,&b,&e); ui->cursor=a; ui->mode=NORMAL; keep_visible(ui); say(ui,false,"selected [%zu,%zu)",a,b); }
    } else if (!strcmp(line,"duration") || !strcmp(line,"goto")) {
        size_t value;
        if (!wb_location(&ui->model,arg,length(ui),&value,&e)) say(ui,true,"%s",e.message);
        else if (!strcmp(line,"goto")) { ui->cursor=value; visual_motion(ui); say(ui,false,"cursor +%zu",value); }
        else if (value>length(ui)-ui->cursor) say(ui,true,"duration extends beyond writable data");
        else { ui->model.selection=wb_bytes(ui->cursor,ui->cursor+value); ui->mode=NORMAL; say(ui,false,"selected %zu bytes / %.3f ms",value,seconds(ui,value)*1000); }
    } else if (!strcmp(line,"codec") || !strcmp(line,"rate") || !strcmp(line,"seed")) {
        char setting[WR_LINE_SIZE]; wr_program p={0};
        if (snprintf(setting,sizeof(setting),"%s %s",line,arg)>=(int)sizeof(setting) || !wr_program_add(&p,setting,&e)) say(ui,true,"%s",*e.message ? e.message : "setting too long");
        else {
            wb_model m; if (candidate(ui,&m)) {
                if (!strcmp(line,"codec")) m.codec=(wr_codec)p.items[0].params[0];
                if (!strcmp(line,"rate")) m.rate=p.items[0].params[0];
                if (!strcmp(line,"seed")) m.seed=p.items[0].seed;
                if (commit(ui,&m,false)) say(ui,false,"%s %s applies to new effects and time selections",line,arg);
            }
        }
        wr_program_free(&p);
    } else {
        wb_region target=ui->model.selection; char effect[WR_LINE_SIZE];
        if (!strcmp(line,"apply")) {
            if (*arg=='@') {
                if (arg[1]<'1' || arg[1]>'9' || !isspace((unsigned char)arg[2])) { say(ui,true,"apply @N EFFECT, where N is 1..9"); return; }
                target=ui->model.buffers[(unsigned)(arg[1]-'0')]; arg+=3; while (isspace((unsigned char)*arg)) ++arg;
            }
            snprintf(effect,sizeof(effect),"%s",arg);
        } else if (snprintf(effect,sizeof(effect),"%s%s%s",line,*arg ? " " : "",arg)>=(int)sizeof(effect)) { say(ui,true,"effect too long"); return; }
        apply_effect(ui,effect,target);
    }
}
static void parameters_key(editor *ui, int c) {
    const wr_effect_info *info=wr_effect_at(ui->draft.effect); size_t n=info->parameter_count;
    if (c==27 || c=='q') { ui->mode=ui->editing ? CHAIN : EFFECTS; return; }
    if (c=='\n' || c=='\r' || c==KEY_ENTER) { finish_parameters(ui); return; }
    if (!n) return;
    if (c=='j' || c==KEY_DOWN || c=='\t') { ui->parameter=(ui->parameter+1)%n; return; }
    if (c=='k' || c==KEY_UP || c==KEY_BTAB) { ui->parameter=(ui->parameter+n-1)%n; return; }
    const wr_parameter *p=info->parameters+ui->parameter; double v=ui->draft.params[ui->parameter];
    if (c=='i' || c==' ') {
        char value[80]; snprintf(value,sizeof(value),"%.17g",v);
        if (!prompt(ui,"value> ",value,sizeof(value),false)) return;
        errno=0; char *end; v=strtod(value,&end);
        if (errno || end==value || *end || !isfinite(v) || v<p->minimum || v>p->maximum || (p->integer && floor(v)!=v)) {
            say(ui,true,"%s needs %s in %g..%g",p->name,p->integer ? "an integer" : "a number",p->minimum,p->maximum); return;
        }
    } else if (c=='h' || c=='l' || c=='-' || c=='+' || c==KEY_LEFT || c==KEY_RIGHT) {
        double step=p->integer ? 1 : p->maximum<=2 ? 0.01 : p->initial<10 ? 0.1 : 1;
        v=wr_clamp(v+((c=='h' || c=='-' || c==KEY_LEFT) ? -step : step),p->minimum,p->maximum);
    } else return;
    ui->draft.params[ui->parameter]=v; say(ui,false,"%s = %g; Enter applies",p->name,v);
}
static void key(editor *ui, int c) {
    if (ui->mode==PARAMETERS) { parameters_key(ui,c); return; }
    if (c==27) { ui->prefix=0; ui->count=0; }
    if (ui->prefix) {
        int prefix=ui->prefix; ui->prefix=0;
        if (c>='1' && c<='9') { if (prefix=='y') buffer_store(ui,(unsigned)(c-'0')); else buffer_recall(ui,(unsigned)(c-'0')); }
        else say(ui,true,"choose buffer 1..9");
        return;
    }
    if (c==':') { char line[WR_LINE_SIZE]=""; if (prompt(ui,":",line,sizeof(line),true)) command(ui,line); return; }
    if (c=='?') { help(ui,0); return; }
    if (ui->mode==EFFECTS) {
        size_t ids[64],n=matches(ui,ids);
        if (c==27 || c=='q') ui->mode=NORMAL;
        else if (c=='/') { prompt(ui,"filter> ",ui->filter,sizeof(ui->filter),false); ui->effect_row=0; }
        else if ((c=='j' || c==KEY_DOWN) && ui->effect_row+1<n) ++ui->effect_row;
        else if ((c=='k' || c==KEY_UP) && ui->effect_row) --ui->effect_row;
        else if (c=='g' || c==KEY_HOME) ui->effect_row=0;
        else if ((c=='G' || c==KEY_END) && n) ui->effect_row=n-1;
        else if ((c=='\n' || c==KEY_ENTER) && n) start_parameters(ui,ids[ui->effect_row],false);
        return;
    }
    if (c==27) {
        if (ui->large_preview && ui->mode!=VISUAL) { ui->large_preview=false; return; }
        if (ui->mode==VISUAL) ui->model.selection=ui->before_visual;
        ui->mode=NORMAL; ui->count=0; say(ui,false,"NORMAL"); return;
    }
    if (c=='u' || c==18) { undo_redo(ui,c==18); return; }
    if (c=='p' || c=='P') { ui->large_preview=!ui->large_preview; if (ui->large_preview && ui->mode!=VISUAL) ui->mode=NORMAL; return; }
    if (c=='O') { set_overlay(ui,"toggle"); return; }
    if (c=='\t') { ui->mode=ui->mode==CHAIN ? BUFFERS : ui->mode==BUFFERS ? NORMAL : CHAIN; ui->buffer_row=1; return; }
    if (ui->mode==CHAIN) {
        if (c=='q') { ui->mode=NORMAL; return; }
        if ((c=='j' || c==KEY_DOWN) && ui->selected+1<ui->model.count) ++ui->selected;
        else if ((c=='k' || c==KEY_UP) && ui->selected) --ui->selected;
        else if (c=='e' && ui->model.count) start_parameters(ui,0,true);
        else if ((c=='\n' || c==KEY_ENTER) && ui->model.count) { ui->model.selection=ui->model.actions[ui->selected].region; ui->mode=NORMAL; say(ui,false,"selected effect target"); }
        else if (ui->model.count && (c=='d' || c=='t' || (c=='J' && ui->selected+1<ui->model.count) || (c=='K' && ui->selected))) {
            wb_model m; if (!candidate(ui,&m)) return;
            size_t next=ui->selected;
            if (c=='d') { memmove(m.actions+next,m.actions+next+1,(m.count-next-1)*sizeof(*m.actions)); --m.count; }
            else if (c=='t') m.actions[next].effect.enabled=!m.actions[next].effect.enabled;
            else { next=c=='J' ? next+1 : next-1; wb_action temp=m.actions[next]; m.actions[next]=m.actions[ui->selected]; m.actions[ui->selected]=temp; }
            if (commit(ui,&m,true) && next<ui->model.count) ui->selected=next;
        }
        return;
    }
    if (ui->mode==BUFFERS) {
        if ((c=='j' || c==KEY_DOWN) && ui->buffer_row<9) ++ui->buffer_row;
        else if ((c=='k' || c==KEY_UP) && ui->buffer_row>1) --ui->buffer_row;
        else if (c=='\n' || c==KEY_ENTER) buffer_recall(ui,(unsigned)ui->buffer_row);
        else if (c=='y') buffer_store(ui,(unsigned)ui->buffer_row);
        else if (c=='d') { wb_model m; if (candidate(ui,&m)) { m.buffers[ui->buffer_row]=(wb_region){0}; if (commit(ui,&m,false)) say(ui,false,"buffer cleared"); } }
        else if (c=='q') ui->mode=NORMAL;
        return;
    }
    if (c>='0' && c<='9' && (c!='0' || ui->count)) { if (ui->count<1000000) ui->count=ui->count*10+(unsigned)(c-'0'); say(ui,false,"count: %u",ui->count); return; }
    size_t repeat=ui->count ? ui->count : 1; ui->count=0;
    int side=COLS/3; if (side>52) side=52;
    size_t step=ui->span/(size_t)(COLS-side-3); if (!step) step=1;
    if (c=='H' || c=='L') step=1;
    step=repeat>SIZE_MAX/step ? SIZE_MAX : step*repeat;
    switch (c) {
    case 'h': case 'H': case KEY_LEFT: ui->cursor=ui->cursor<step ? 0 : ui->cursor-step; visual_motion(ui); break;
    case 'l': case 'L': case KEY_RIGHT: ui->cursor+=length(ui)-ui->cursor<step ? length(ui)-ui->cursor : step; visual_motion(ui); break;
    case '^': case 'g': case KEY_HOME: ui->cursor=0; visual_motion(ui); break;
    case '$': case 'G': case KEY_END: ui->cursor=length(ui); visual_motion(ui); break;
    case KEY_NPAGE: ui->cursor+=length(ui)-ui->cursor<ui->span ? length(ui)-ui->cursor : ui->span; visual_motion(ui); break;
    case KEY_PPAGE: ui->cursor=ui->cursor<ui->span ? 0 : ui->cursor-ui->span; visual_motion(ui); break;
    case 'v':
        if (ui->mode==VISUAL) ui->mode=NORMAL;
        else { ui->before_visual=ui->model.selection; ui->anchor=ui->cursor; ui->mode=VISUAL; visual_motion(ui); }
        say(ui,false,"VISUAL: move to extend; Enter accepts, e effects, r reverse, Esc cancels"); break;
    case '\n': case KEY_ENTER: if (ui->mode==VISUAL) { ui->mode=NORMAL; say(ui,false,"selection accepted; e chooses an effect"); } break;
    case '[': ui->anchor=ui->cursor; ui->before_visual=ui->model.selection; ui->mode=VISUAL; visual_motion(ui); break;
    case ']': if (ui->mode==VISUAL) ui->mode=NORMAL; break;
    case 'y': case '\'': ui->prefix=c; say(ui,false,c=='y' ? "store selection: choose buffer 1..9" : "recall selection: choose buffer 1..9"); break;
    case 'e': ui->mode=EFFECTS; *ui->filter=0; ui->effect_row=0; break;
    case 'a': { char line[WR_LINE_SIZE]=""; if (prompt(ui,"effect> ",line,sizeof(line),false) && *line) apply_effect(ui,line,ui->model.selection); break; }
    case 'r': apply_effect(ui,"reverse",ui->model.selection); break;
    case 'D': { char value[80]="250ms"; if (prompt(ui,"duration> ",value,sizeof(value),false)) { char line[100]; snprintf(line,sizeof(line),"duration %s",value); command(ui,line); } break; }
    case '+': case '=': if (ui->span>8) ui->span/=2; ui->origin=ui->cursor>ui->span/2 ? ui->cursor-ui->span/2 : 0; keep_visible(ui); break;
    case '-': ui->span=ui->span>length(ui)/2 ? length(ui) : ui->span*2; keep_visible(ui); break;
    case 'Z': ui->origin=0; ui->span=length(ui); break;
    case 'z': { size_t a,b; wr_error e={0}; if (wb_resolve(ui->model.selection,length(ui),&a,&b,&e) && a<b) { ui->origin=a; ui->span=b-a; ui->cursor=a; } break; }
    case 'o': ui->original=!ui->original; break;
    default: break;
    }
}
typedef struct { SCREEN *screen; struct sigaction old_int,old_term,old_hup; } terminal;
static bool terminal_open(editor *ui, terminal *term) {
    /* Keep numeric syntax independent of the user's decimal separator. */
    setlocale(LC_CTYPE,""); term->screen=newterm(nullptr,stdout,stdin);
    if (!term->screen) { fputs("wrack: cannot initialize terminal\n",stderr); return false; }
    cbreak(); noecho(); noqiflush(); keypad(stdscr,true); curs_set(0); timeout(100); set_escdelay(25);
    /* Receive Ctrl-C as an ordered key, without disabling other terminal
     * controls such as suspend. Curses restores the original tty on exit. */
    struct termios input_mode;
    if (tcgetattr(STDIN_FILENO,&input_mode)==0) {
        input_mode.c_cc[VINTR]=(cc_t)_POSIX_VDISABLE;
        if (tcsetattr(STDIN_FILENO,TCSANOW,&input_mode)==0) def_prog_mode();
    }
    if (has_colors()) {
        start_color(); int background=use_default_colors()==OK ? -1 : COLOR_BLACK;
        init_pair(C_WAVE,COLOR_GREEN,(short)background); init_pair(C_SELECT,COLOR_CYAN,(short)background);
        init_pair(C_LOCK,COLOR_RED,(short)background); init_pair(C_MODE,COLOR_MAGENTA,(short)background);
        init_pair(C_BUFFER,COLOR_YELLOW,(short)background); init_pair(C_DIM,COLOR_WHITE,(short)background);
        init_pair(C_ERROR,COLOR_RED,(short)background); init_pair(C_TITLE,COLOR_BLACK,COLOR_CYAN); ui->colors=true;
        init_pair(C_WARM,(short)(COLORS>=256 ? 208 : COLOR_YELLOW),(short)background);
        init_pair(C_HOT,COLOR_RED,(short)background);
    }
    struct sigaction action={.sa_handler=stop_tui};
    sigemptyset(&action.sa_mask); interrupted=0; cancel_requested=0;
    sigaction(SIGINT,&action,&term->old_int); sigaction(SIGTERM,&action,&term->old_term); sigaction(SIGHUP,&action,&term->old_hup);
    ui->terminal_ready=true; return true;
}
static void terminal_close(editor *ui, terminal *term) {
    clear_image(ui); endwin(); delscreen(term->screen);
    sigaction(SIGINT,&term->old_int,nullptr); sigaction(SIGTERM,&term->old_term,nullptr); sigaction(SIGHUP,&term->old_hup,nullptr);
}
int app_help(void) {
    editor ui={.backend=PV_OFF}; terminal term={0};
    if (!terminal_open(&ui,&term)) return 1;
    help(&ui,4); terminal_close(&ui,&term);
    return interrupted ? 130 : 0;
}
int app_tui(wr_document *doc, wr_program *program, const char *input, const char *output, const char *recipe, bool force) {
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) { fputs("wrack: tui needs a terminal on stdin and stdout\n",stderr); return 2; }
    editor ui={.doc=doc,.input=input,.force=force,.running=true,.span=doc->end-doc->begin,.buffer_row=1,
        .backend=pv_detect(),.overlay_selection=true,.overlay_heat=true,.saved_overlay_selection=true,.saved_overlay_heat=true,
        .image_id=UINT32_C(0x57524143)}; wb_init(&ui.model);
    const char *refresh_mode=getenv("WRACK_PREVIEW_REFRESH");
    ui.preview_immediate=refresh_mode && !strcmp(refresh_mode,"immediate");
    wr_error e={0};
    if (!wb_import(&ui.model,program,&e) || !render_model(&ui,&ui.model,&e)) { fprintf(stderr,"wrack: %s\n",e.message); wb_free(&ui.model); return 1; }
    if ((output && strlen(output)>=sizeof(ui.output)) || (recipe && strlen(recipe)>=sizeof(ui.recipe))) {
        free(ui.rendered); wb_free(&ui.model); fputs("wrack: tui output/recipe path too long\n",stderr); return 2;
    }
    if (output) snprintf(ui.output,sizeof(ui.output),"%s",output);
    else {
        const char *base=strrchr(input,'/'); base=base ? base+1 : input;
        const char *ext=strrchr(base,'.'); if (ext==base) ext=nullptr;
        size_t stem=ext ? (size_t)(ext-base) : strlen(base);
        int n=snprintf(ui.output,sizeof(ui.output),"%.*s.wracked%s",(int)stem,base,ext ? ext : "");
        if (n<0 || (size_t)n>=sizeof(ui.output)) {
            free(ui.rendered); wb_free(&ui.model); fputs("wrack: default output path too long; use -o PATH\n",stderr); return 2;
        }
    }
    snprintf(ui.recipe,sizeof(ui.recipe),"%s",recipe ? recipe : "session.wrack");
    terminal term={0};
    if (!terminal_open(&ui,&term)) { free(ui.rendered); wb_free(&ui.model); return 1; }
    say(&ui,false,"rendered %zu effects | v select, e effects, y1 save a region, : commands, ? help",ui.report.effects);
    bool redraw=true;
    while (ui.running && !interrupted) {
        if (redraw) draw(&ui);
        int c=read_key(&ui); redraw=c!=ERR;
        if (c==ERR) {
            if (ui.quit_hint_until && monotonic_ms()>=ui.quit_hint_until) { ui.quit_hint_until=0; redraw=true; }
            send_image(&ui); continue;
        }
        ui.last_input_ms=monotonic_ms();
        if (c==KEY_RESIZE) { clear_image(&ui); continue; }
        if ((LINES<24 || COLS<80) && c!=':') continue;
        key(&ui,c);
    }
    terminal_close(&ui,&term);
    clear_history(ui.undo,&ui.undo_count); clear_history(ui.redo,&ui.redo_count); wb_free(&ui.model); free(ui.rendered);
    return interrupted ? 130 : 0;
}
#else
int app_help(void) { return 2; }
int app_tui(wr_document *d, wr_program *p, const char *in, const char *out, const char *recipe, bool force) {
    (void)d; (void)p; (void)in; (void)out; (void)recipe; (void)force;
    fputs("wrack: built without TUI support; rebuild with TUI=1 and ncursesw\n",stderr); return 2;
}
#endif
