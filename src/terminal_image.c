#include "preview.h"
#include "internal.h"

pv_backend pv_detect(void) {
    const char *override=getenv("WRACK_PREVIEW"), *term=getenv("TERM"), *program=getenv("TERM_PROGRAM");
    if (override && strcmp(override,"auto")) {
        if (!strcmp(override,"kitty")) return PV_KITTY;
        if (!strcmp(override,"iterm")) return PV_ITERM;
        if (!strcmp(override,"off")) return PV_OFF;
        return PV_TEXT;
    }
    /* Multiplexers need their own graphics forwarding setup. Never infer it. */
    if (getenv("TMUX") || getenv("STY") || (term && (!strncmp(term,"screen",6) || !strncmp(term,"tmux",4)))) return PV_TEXT;
    if ((term && (strstr(term,"kitty") || strstr(term,"ghostty"))) ||
        (program && (!strcmp(program,"ghostty") || !strcmp(program,"WezTerm"))) || getenv("KITTY_WINDOW_ID")) return PV_KITTY;
    if (program && !strcmp(program,"iTerm.app")) return PV_ITERM;
    return PV_TEXT;
}
const char *pv_backend_name(pv_backend b) {
    switch (b) { case PV_KITTY: return "kitty"; case PV_ITERM: return "iterm"; case PV_OFF: return "off"; default: return "text"; }
}
static void base64(FILE *out, const uint8_t *data, size_t n) {
    static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i=0;i<n;i+=3) {
        uint32_t v=(uint32_t)data[i]<<16;
        if (n-i>1) v|=(uint32_t)data[i+1]<<8;
        if (n-i>2) v|=data[i+2];
        char encoded[]={alphabet[v>>18],alphabet[(v>>12)&63],n-i>1 ? alphabet[(v>>6)&63] : '=',n-i>2 ? alphabet[v&63] : '='};
        fwrite(encoded,1,4,out);
    }
}
static void be32(uint8_t *p, uint32_t n) { for (unsigned i=0;i<4;++i) p[i]=(uint8_t)(n>>(24-i*8)); }
static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t crc=UINT32_MAX;
    for (size_t i=0;i<n;++i) {
        crc^=p[i];
        for (unsigned bit=0;bit<8;++bit) crc=(crc>>1)^((crc&1) ? UINT32_C(0xedb88320) : 0);
    }
    return ~crc;
}
static size_t chunk(uint8_t *dst, const char type[4], const uint8_t *data, size_t n) {
    be32(dst,(uint32_t)n); memcpy(dst+4,type,4); if (n) memcpy(dst+8,data,n);
    be32(dst+8+n,crc32(dst+4,n+4)); return n+12;
}
/* Tiny PNG writer: RGB, filter 0, zlib stored blocks. No external converter,
 * temporary files, compression dependency, or untrusted terminal payload. */
static uint8_t *png(const uint8_t *rgb, unsigned w, unsigned h, size_t *length) {
    size_t stride=(size_t)w*3+1, n=stride*h, blocks=n/65535+(n%65535!=0), zn=n+blocks*5+6;
    uint8_t *raw=malloc(n), *z=malloc(zn), *out=malloc(zn+57);
    if (!raw || !z || !out) { free(raw); free(z); free(out); return nullptr; }
    for (size_t y=0;y<h;++y) { raw[y*stride]=0; memcpy(raw+y*stride+1,rgb+y*(stride-1),stride-1); }
    uint32_t a=1,b=0; for (size_t i=0;i<n;++i) { a=(a+raw[i])%65521; b=(b+a)%65521; }
    z[0]=0x78; z[1]=0x01; size_t used=2;
    for (size_t at=0;at<n;) {
        size_t count=n-at; if (count>65535) count=65535;
        z[used++]=(uint8_t)(at+count==n); z[used++]=(uint8_t)count; z[used++]=(uint8_t)(count>>8);
        uint16_t inverse=(uint16_t)~count; z[used++]=(uint8_t)inverse; z[used++]=(uint8_t)(inverse>>8);
        memcpy(z+used,raw+at,count); used+=count; at+=count;
    }
    be32(z+used,(b<<16)|a); used+=4;
    memcpy(out,"\x89PNG\r\n\x1a\n",8); uint8_t ihdr[13]={0}; be32(ihdr,w); be32(ihdr+4,h); ihdr[8]=8; ihdr[9]=2;
    size_t pos=8; pos+=chunk(out+pos,"IHDR",ihdr,13); pos+=chunk(out+pos,"IDAT",z,used); pos+=chunk(out+pos,"IEND",nullptr,0);
    free(raw); free(z); *length=pos; return out;
}
bool pv_send(FILE *out, pv_backend backend, uint32_t id, const uint8_t *rgb, unsigned w, unsigned h,
             int row, int col, int columns, int rows) {
    if (!w || !h || w>2048 || h>2048 || row<0 || col<0 || columns<1 || rows<1 || !rgb) return false;
    size_t n=(size_t)w*h*3;
    if (backend==PV_KITTY) {
        fprintf(out,"\0337\033[%d;%dH",row+1,col+1);
        for (size_t at=0;at<n;) {
            size_t count=n-at; if (count>3072) count=3072;
            if (!at) fprintf(out,"\033_Ga=T,f=24,t=d,i=%u,s=%u,v=%u,c=%d,r=%d,C=1,q=2,m=%d;",id,w,h,columns,rows,at+count<n);
            else fprintf(out,"\033_Gm=%d;",at+count<n);
            base64(out,rgb+at,count); fputs("\033\\",out); at+=count;
        }
        fputs("\0338",out);
    } else if (backend==PV_ITERM) {
        size_t size=0; uint8_t *data=png(rgb,w,h,&size); if (!data) return false;
        fprintf(out,"\0337\033[%d;%dH\033]1337;File=inline=1;size=%zu;width=%d;height=%d;preserveAspectRatio=1:",row+1,col+1,size,columns,rows);
        base64(out,data,size); fputs("\a\0338",out); free(data);
    } else return false;
    return fflush(out)==0 && !ferror(out);
}
void pv_remove(FILE *out, pv_backend backend, uint32_t id, int row, int col, int columns, int rows) {
    if (backend==PV_KITTY) fprintf(out,"\033_Ga=d,d=I,i=%u,q=2\033\\",id);
    else if (backend==PV_ITERM && columns>0 && rows>0) {
        fputs("\0337",out);
        for (int y=0;y<rows;++y) { fprintf(out,"\033[%d;%dH",row+y+1,col+1); for (int x=0;x<columns;++x) fputc(' ',out); }
        fputs("\0338",out);
    }
    fflush(out);
}
