#include "preview.h"
#include "internal.h"
#include <ctype.h>
#include <limits.h>

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static unsigned le16(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
static size_t number(const uint8_t *b, size_t *p) {
    /* Only called after the engine has validated the entire PNM header. */
    for (;;) {
        if (isspace(b[*p])) { ++*p; continue; }
        if (b[*p]=='#') { while (b[*p]!='\n') ++*p; continue; }
        break;
    }
    size_t n=0; while (isdigit(b[*p])) n=n*10+(size_t)(b[(*p)++]-'0'); return n;
}
void pv_identify(pv_layout *l, const wr_document *doc, const uint8_t *bytes) {
    /* Revalidate processed headers too: unsafe bends can destroy image geometry. */
    *l=(pv_layout){.width=64,.offset=doc->begin,.end=doc->end,.stride=64,.bits=8,.maximum=255,.channels=1};
    size_t n=doc->end-doc->begin; l->height=n/64+(n%64!=0); if (!l->height) l->height=1;
    wr_document checked; wr_error e={0};
    if (!wr_document_init(&checked,(uint8_t *)bytes,doc->size,(wr_guard){WR_AUTO,0},&e)) return;
    if (!strncmp(checked.format,"BMP/",4)) {
        size_t dib=le32(bytes+14);
        l->bmp=true; l->image=true; l->offset=checked.begin;
        l->width=dib==12 ? le16(bytes+18) : le32(bytes+18);
        uint32_t h=dib==12 ? le16(bytes+20) : le32(bytes+22);
        l->bottom_up=h<=INT32_MAX; l->height=l->bottom_up ? h : (size_t)(UINT32_MAX-h)+1;
        l->bits=dib==12 ? le16(bytes+24) : le16(bytes+28);
        l->stride=((l->width*l->bits+31)/32)*4;
        l->palette=14+dib; l->entry=dib==12 ? 3 : 4;
        if (l->bits<=8) { l->colors=dib==12 ? 0 : le32(bytes+46); if (!l->colors) l->colors=(size_t)1<<l->bits; }
        if (l->bits==16 || l->bits==32) {
            uint32_t compression=dib==12 ? 0 : le32(bytes+30);
            if (compression) for (size_t i=0;i<3;++i) l->masks[i]=le32(bytes+54+i*4);
            else if (l->bits==16) { l->masks[0]=0x7c00; l->masks[1]=0x3e0; l->masks[2]=0x1f; }
            else { l->masks[0]=0xff0000; l->masks[1]=0xff00; l->masks[2]=0xff; }
        }
    } else if (!strcmp(checked.format,"PGM") || !strcmp(checked.format,"PPM")) {
        size_t p=2; l->width=number(bytes,&p); l->height=number(bytes,&p); l->maximum=(unsigned)number(bytes,&p);
        l->channels=bytes[1]=='6' ? 3 : 1; l->bits=l->channels*(l->maximum>255 ? 16u : 8u);
        l->stride=l->width*l->bits/8; l->offset=checked.begin; l->image=true;
    }
}
void pv_mark(pv_marks *m, const wr_document *doc, const wb_model *model, size_t cursor) {
    *m=(pv_marks){0}; size_t n=doc->end-doc->begin,a,b; wr_error e={0};
    if (wb_resolve(model->selection,n,&a,&b,&e)) m->selection=(pv_range){doc->begin+a,doc->begin+b};
    if (cursor<n) m->cursor=(pv_range){doc->begin+cursor,doc->begin+cursor+1};
    for (size_t i=0;i<model->count && m->count<WR_MAX_STEPS;++i) {
        const wb_action *action=model->actions+i;
        if (!action->effect.enabled || !wb_resolve(action->region,n,&a,&b,&e)) continue;
        const wr_effect_info *info=wr_effect_at(action->effect.effect);
        if (!info) continue;
        if (!info->bytewise) {
            size_t sw=wr_codec_width(action->codec);
            if (a%sw && a<b) ++a;
            b-=b%sw;
        }
        if (a<b) m->effects[m->count++]=(pv_range){doc->begin+a,doc->begin+b};
    }
}
/* Does a serialized byte range touch any pixel in this source rectangle?
 * Checking the first candidate row avoids scanning huge images on every key. */
static bool touches(const pv_layout *l, pv_range r, size_t x0, size_t y0, size_t x1, size_t y1) {
    if (r.begin>=r.end) return false;
    if (l->bottom_up) { size_t tmp=y0; y0=l->height-y1; y1=l->height-tmp; }
    size_t left=x0*l->bits/8, right=(x1*l->bits+7)/8;
    size_t start=l->offset+y0*l->stride+left;
    size_t end=l->offset+(y1-1)*l->stride+right;
    if (r.begin>=end || r.end<=start) return false;
    size_t row=y0;
    if (r.begin>=l->offset && (r.begin-l->offset)/l->stride>row) row=(r.begin-l->offset)/l->stride;
    if (r.begin>=l->offset+row*l->stride+right) ++row;
    return row<y1 && r.end>l->offset+row*l->stride+left;
}
static uint8_t channel(uint32_t v, uint32_t mask) {
    if (!mask) return 0;
    /* Also handles sparse masks without undefined shifts on damaged bitfields. */
    uint64_t value=0,maximum=0,bit=1;
    for (unsigned i=0;i<32;++i) if (mask&(UINT32_C(1)<<i)) {
        if (v&(UINT32_C(1)<<i)) value|=bit;
        maximum|=bit; bit<<=1;
    }
    return (uint8_t)(value*255/maximum);
}
static void pixel(const pv_layout *l, const uint8_t *b, size_t size, size_t x, size_t y, uint8_t rgb[3]) {
    size_t row=l->bottom_up ? l->height-y-1 : y;
    size_t at=l->offset+row*l->stride+x*l->bits/8;
    if (at>=size) { memset(rgb,0,3); return; }
    if (!l->image) { rgb[0]=rgb[1]=rgb[2]=at<l->end ? b[at] : 0; return; }
    if (l->bmp) {
        if (l->bits<=8) {
            unsigned shift=(unsigned)(8-l->bits-(x*l->bits)%8);
            size_t index=(b[at]>>shift)&(((size_t)1<<l->bits)-1);
            if (index>=l->colors) { rgb[0]=255; rgb[1]=0; rgb[2]=255; return; }
            at=l->palette+index*l->entry;
            for (size_t i=0;i<3;++i) rgb[i]=b[at+2-i];
        } else if (l->bits==24) { for (size_t i=0;i<3;++i) rgb[i]=b[at+2-i]; }
        else {
            uint32_t v=l->bits==16 ? le16(b+at) : le32(b+at);
            for (size_t i=0;i<3;++i) rgb[i]=channel(v,l->masks[i]);
        }
    } else {
        size_t sw=l->maximum>255 ? 2 : 1;
        for (size_t i=0;i<3;++i) {
            size_t p=at+(l->channels==1 ? 0 : i*sw);
            unsigned v=sw==2 ? (unsigned)b[p]*256+b[p+1] : b[p];
            if (v>l->maximum) v=l->maximum;
            rgb[i]=(uint8_t)(v*255/l->maximum);
        }
    }
}
pv_cell pv_sample(const pv_layout *l, const uint8_t *b, size_t size, const pv_marks *m,
                  size_t x, size_t y, size_t width, size_t height) {
    pv_cell cell={0};
    if (!width || !height || x>=width || y>=height) return cell;
    size_t x0=(size_t)((long double)x*l->width/width), x1=(size_t)((long double)(x+1)*l->width/width);
    size_t y0=(size_t)((long double)y*l->height/height), y1=(size_t)((long double)(y+1)*l->height/height);
    if (x1<=x0) x1=x0+1;
    if (y1<=y0) y1=y0+1;
    /* Four samples soften a thumbnail without work proportional to source size. */
    unsigned sums[3]={0};
    for (size_t j=0;j<2;++j) for (size_t i=0;i<2;++i) {
        uint8_t rgb[3]; pixel(l,b,size,x0+(x1-x0-1)*(1+2*i)/4,y0+(y1-y0-1)*(1+2*j)/4,rgb);
        for (size_t k=0;k<3;++k) sums[k]+=rgb[k];
    }
    for (size_t k=0;k<3;++k) cell.rgb[k]=(uint8_t)(sums[k]/4);
    if (m) {
        cell.selected=touches(l,m->selection,x0,y0,x1,y1); cell.cursor=touches(l,m->cursor,x0,y0,x1,y1);
        for (size_t i=0;i<m->count;++i) if (touches(l,m->effects[i],x0,y0,x1,y1)) ++cell.heat;
    }
    return cell;
}
void pv_tint(pv_cell c, bool selection, bool heat, uint8_t rgb[3]) {
    for (size_t k=0;k<3;++k) rgb[k]=c.rgb[k];
    if (heat && c.heat) {
        const uint8_t tint[]={255,c.heat==1 ? 220 : c.heat==2 ? 120 : 40,20};
        for (size_t k=0;k<3;++k) rgb[k]=(uint8_t)(((unsigned)rgb[k]*3+tint[k])/4);
    }
    if (selection && c.selected) {
        const uint8_t tint[]={0,240,255};
        for (size_t k=0;k<3;++k) rgb[k]=(uint8_t)(((unsigned)rgb[k]*3+tint[k])/4);
    }
    if (selection && c.cursor) { rgb[0]=255; rgb[1]=80; rgb[2]=255; }
}
void pv_fit(const pv_layout *l, int columns, int rows, double ratio, int *width, int *height) {
    if (columns<1 || rows<1) { *width=*height=0; return; }
    if (!isfinite(ratio) || ratio<=0) ratio=2;
    double aspect=(double)l->width/(double)l->height*ratio;
    /* Byte maps are a schematic grid, not an asserted image aspect ratio. */
    if (!l->image) aspect=(double)columns/rows;
    *width=columns; *height=(int)fmax(1,fmin(rows,round(columns/aspect)));
    if (columns/aspect>rows) *width=(int)fmax(1,fmin(columns,round(rows*aspect)));
}
