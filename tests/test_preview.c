#include "preview.h"
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
static void put32(uint8_t *p, uint32_t v) { for (unsigned i=0;i<4;++i) p[i]=(uint8_t)(v>>(i*8)); }
static void put16(uint8_t *p, unsigned v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static size_t bmp(uint8_t *b, unsigned w, int h, unsigned bits, bool fields) {
    memset(b,0,2048); memcpy(b,"BM",2); put32(b+14,40); put32(b+18,w); put32(b+22,(uint32_t)h);
    put16(b+26,1); put16(b+28,bits); put32(b+30,fields ? 3 : 0);
    size_t offset=54+(bits<=8 ? ((size_t)1<<bits)*4 : fields ? 12 : 0);
    size_t size=offset+((w*bits+31)/32)*4*(unsigned)(h<0 ? -h : h);
    put32(b+10,(uint32_t)offset); put32(b+2,(uint32_t)size); return size;
}
static wr_document identify(pv_layout *l, uint8_t *b, size_t n) {
    wr_document d; wr_error e={0}; CHECK(wr_document_init(&d,b,n,(wr_guard){WR_AUTO,0},&e));
    pv_identify(l,&d,b); CHECK(l->image); return d;
}
static pv_cell sample(const pv_layout *l, const uint8_t *b, size_t n, const pv_marks *m, size_t x, size_t y) {
    return pv_sample(l,b,n,m,x,y,l->width,l->height);
}
int main(void) {
    uint8_t b[2048]; pv_layout l; pv_marks marks; wb_model m; wb_init(&m); wr_error e={0};
    size_t n=bmp(b,3,2,24,false); size_t offset=54;
    /* Bottom stored row is red; top stored row is blue, each with 3 pad bytes. */
    for (size_t x=0;x<3;++x) { b[offset+x*3+2]=255; b[offset+12+x*3]=255; }
    wr_document d=identify(&l,b,n); CHECK(l.bottom_up && l.stride==12);
    pv_cell c=sample(&l,b,n,nullptr,0,0); CHECK(c.rgb[2]==255 && c.rgb[0]==0);
    c=sample(&l,b,n,nullptr,0,1); CHECK(c.rgb[0]==255 && c.rgb[2]==0);
    m.selection=wb_bytes(0,1); pv_mark(&marks,&d,&m,0);
    c=sample(&l,b,n,&marks,0,1); CHECK(c.selected && c.cursor);
    CHECK(!sample(&l,b,n,&marks,0,0).selected); CHECK(!sample(&l,b,n,&marks,1,1).selected);
    m.selection=wb_bytes(9,12); pv_mark(&marks,&d,&m,10);
    for (size_t y=0;y<2;++y) for (size_t x=0;x<3;++x) { c=sample(&l,b,n,&marks,x,y); CHECK(!c.selected && !c.cursor); }
    /* Downsampling must retain a single-byte selection, excluding row padding. */
    CHECK(!pv_sample(&l,b,n,&marks,0,0,1,1).selected);
    m.selection=wb_bytes(15,16); pv_mark(&marks,&d,&m,24);
    CHECK(pv_sample(&l,b,n,&marks,0,0,1,1).selected);
    CHECK(!pv_sample(&l,b,n,&marks,0,0,1,1).cursor);
    CHECK(wb_add_effect(&m,"reverse",wb_bytes(0,9),&e));
    CHECK(wb_add_effect(&m,"xor mask=1",wb_bytes(3,12),&e));
    CHECK(wb_add_effect(&m,"off reverse",wb_bytes(0,24),&e));
    pv_mark(&marks,&d,&m,24);
    CHECK(sample(&l,b,n,&marks,0,1).heat==1); CHECK(sample(&l,b,n,&marks,1,1).heat==2);
    CHECK(sample(&l,b,n,&marks,0,0).heat==0);
    m.codec=WR_S16LE; CHECK(wb_add_effect(&m,"invert",wb_bytes(12,15),&e));
    pv_mark(&marks,&d,&m,24); CHECK(marks.effects[2].end==offset+14); /* trailing partial sample untouched */
    CHECK(wb_add_effect(&m,"invert",wb_bytes(1,5),&e));
    pv_mark(&marks,&d,&m,24); CHECK(marks.effects[3].begin==offset+2 && marks.effects[3].end==offset+4);
    wb_free(&m);
    /* Exhaustive single-byte mapping, including padding and a scaled grid. */
    for (size_t a=0;a<24;++a) for (size_t z=a;z<=24;++z) {
        m.selection=wb_bytes(a,z); pv_mark(&marks,&d,&m,24);
        for (size_t y=0;y<2;++y) for (size_t x=0;x<3;++x) {
            size_t start=(1-y)*12+x*3;
            CHECK(sample(&l,b,n,&marks,x,y).selected==(a<z && a<start+3 && z>start));
        }
    }
    put32(b+22,(uint32_t)-2); d=identify(&l,b,n); CHECK(!l.bottom_up);
    CHECK(sample(&l,b,n,nullptr,0,0).rgb[0]==255);
    /* Explicit offsets/unsafe still map absolute image pixel locations. */
    d.begin=0; m.selection=wb_bytes(offset,offset+1); pv_mark(&marks,&d,&m,offset);
    CHECK(sample(&l,b,n,&marks,0,0).selected);
    m.selection=wb_bytes(0,14); pv_mark(&marks,&d,&m,0); CHECK(!pv_sample(&l,b,n,&marks,0,0,1,1).selected);
    b[0]=0; pv_identify(&l,&d,b); CHECK(!l.image);
    b[0]='B'; put32(b+18,0x7fffffff); pv_identify(&l,&d,b); CHECK(!l.image);

    for (unsigned bits=1;bits<=8;bits*=2) {
        if (bits==2) continue;
        n=bmp(b,3,1,bits,false); offset=54+((size_t)1<<bits)*4;
        b[54+4+2]=255; b[offset]=(uint8_t)(1u<<(8-bits));
        d=identify(&l,b,n); CHECK(sample(&l,b,n,nullptr,0,0).rgb[0]==255);
        m.selection=wb_bytes(0,1); pv_mark(&marks,&d,&m,0);
        CHECK(sample(&l,b,n,&marks,0,0).selected);
        CHECK(sample(&l,b,n,&marks,1,0).selected==(bits<8));
    }
    n=bmp(b,1,1,16,true); put32(b+54,0xf800); put32(b+58,0x7e0); put32(b+62,0x1f); put16(b+66,0x7e0);
    d=identify(&l,b,n); c=sample(&l,b,n,nullptr,0,0); CHECK(c.rgb[0]==0 && c.rgb[1]==255 && c.rgb[2]==0);
    n=bmp(b,1,1,32,false); b[54]=123; b[55]=45; b[56]=67; b[57]=0;
    d=identify(&l,b,n); c=sample(&l,b,n,nullptr,0,0); CHECK(c.rgb[0]==67 && c.rgb[1]==45 && c.rgb[2]==123);
    const char *header="P6\n# comment\n2 1\n65535\n"; offset=strlen(header); memcpy(b,header,offset);
    memcpy(b+offset,(uint8_t[]){255,255,0,0,0,0,0,0,255,255,0,0},12); n=offset+12;
    d=identify(&l,b,n); c=sample(&l,b,n,nullptr,1,0); CHECK(c.rgb[1]==255 && c.rgb[0]==0);
    m.selection=wb_bytes(5,7); pv_mark(&marks,&d,&m,12);
    CHECK(sample(&l,b,n,&marks,0,0).selected && sample(&l,b,n,&marks,1,0).selected);
    int w,h; pv_fit(&l,20,10,2,&w,&h); CHECK(w==20 && h==5);
    pv_fit(&l,0,0,2,&w,&h); CHECK(w==0 && h==0);
    uint8_t rgb[3]; c=(pv_cell){.rgb={80,120,160},.heat=3,.selected=true};
    pv_tint(c,false,false,rgb); CHECK(!memcmp(rgb,c.rgb,3)); pv_tint(c,false,true,rgb); CHECK(rgb[0]>80 && rgb[1]<120);
    pv_tint(c,true,false,rgb); CHECK(rgb[0]<80 && rgb[1]>120);
    /* Terminal sends are entirely in-band and never read input or create files. */
    char *output=nullptr; size_t size=0; FILE *out=open_memstream(&output,&size); CHECK(out);
    CHECK(pv_send(out,PV_KITTY,42,(uint8_t[]){255,0,0},1,1,2,3,1,1));
    pv_remove(out,PV_KITTY,42,2,3,1,1); fclose(out);
    CHECK(strstr(output,"s=1,v=1,c=1,r=1,C=1,q=2,m=0;/wAA\033\\")); CHECK(strstr(output,"a=d,d=I,i=42,q=2")); free(output);
    output=nullptr; out=open_memstream(&output,&size); CHECK(out);
    CHECK(pv_send(out,PV_ITERM,42,(uint8_t[]){255,0,0},1,1,2,3,1,1)); fclose(out);
    CHECK(strstr(output,"1337;File=inline=1;")); CHECK(strstr(output,":iVBORw0KGgo")); free(output);
    setenv("WRACK_PREVIEW","text",1); CHECK(pv_detect()==PV_TEXT);
    setenv("WRACK_PREVIEW","kitty",1); CHECK(pv_detect()==PV_KITTY);
    setenv("WRACK_PREVIEW","auto",1); setenv("TMUX","test",1); CHECK(pv_detect()==PV_TEXT);
    wb_free(&m); printf("preview: %u checks passed\n",checks); return 0;
}
