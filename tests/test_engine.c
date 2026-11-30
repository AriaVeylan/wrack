#include "wrack.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"%s:%d: failed: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
static void put16(uint8_t *b, unsigned v) { b[0]=(uint8_t)v; b[1]=(uint8_t)(v>>8); }
static void put32(uint8_t *b, uint32_t v) { for (unsigned i=0;i<4;++i) b[i]=(uint8_t)(v>>(i*8)); }
static void bmp(uint8_t *b, size_t size) {
    memset(b,0,size); memcpy(b,"BM",2); put32(b+2,(uint32_t)size); put32(b+10,54); put32(b+14,40);
    put32(b+18,16); put32(b+22,16); put16(b+26,1); put16(b+28,24); put32(b+34,768);
    for (size_t i=54;i<size;++i) b[i]=(uint8_t)(i*17+i/7);
}
static void add(wr_program *p, const char *line) {
    wr_error e={0}; if (!wr_program_add(p,line,&e)) { fprintf(stderr,"%s: %s\n",line,e.message); exit(1); }
}
static void apply(uint8_t *bytes, size_t size, const char *recipe) {
    wr_document d; wr_error e={0}; wr_program p={0};
    CHECK(wr_document_init(&d,bytes,size,(wr_guard){WR_UNSAFE,0},&e));
    FILE *f=tmpfile(); CHECK(f); fputs(recipe,f); rewind(f); CHECK(wr_program_read(&p,f,&e)); fclose(f);
    if (!wr_apply(&d,&p,nullptr,&e)) { fprintf(stderr,"apply: %s\n",e.message); exit(1); }
    wr_program_free(&p);
}
static void codecs(void) {
    uint8_t b[2], out[2];
    for (int c=WR_ULAW;c<=WR_S16BE;++c) {
        wr_codec parsed; CHECK(wr_codec_parse(wr_codec_name((wr_codec)c),&parsed)); CHECK(parsed==(wr_codec)c);
        unsigned count = c>=WR_S16LE ? 65536 : 256;
        for (unsigned v=0;v<count;++v) {
            b[0]=(uint8_t)v; b[1]=(uint8_t)(v>>8);
            double x=wr_decode(b,(wr_codec)c); CHECK(isfinite(x) && x>=-1 && x<=1);
            wr_encode(out,(wr_codec)c,x);
            if (c==WR_ULAW && v==0x7f) CHECK(out[0]==0xff);
            else CHECK(!memcmp(b,out,wr_codec_width((wr_codec)c)));
        }
    }
    b[0]=0x00; CHECK(wr_decode(b,WR_ULAW)==-32124.0/32768);
    b[0]=0x80; CHECK(wr_decode(b,WR_ULAW)==32124.0/32768);
    b[0]=0xd5; CHECK(wr_decode(b,WR_ALAW)==8.0/32768);
    b[0]=0x55; CHECK(wr_decode(b,WR_ALAW)==-8.0/32768);
    wr_encode(b,WR_ULAW,0); CHECK(b[0]==0xff);
    wr_encode(b,WR_ALAW,0); CHECK(b[0]==0xd5);
}
static void formats(void) {
    uint8_t b[854]; wr_document d; wr_error e={0};
    bmp(b,sizeof(b)); CHECK(wr_document_init(&d,b,sizeof(b),(wr_guard){0},&e)); CHECK(d.begin==54 && d.end==822);
    put32(b+22,UINT32_C(0xfffffff0)); CHECK(wr_document_init(&d,b,sizeof(b),(wr_guard){0},&e)); CHECK(d.end==822);
    put32(b+10,14); CHECK(!wr_document_init(&d,b,sizeof(b),(wr_guard){0},&e));
    bmp(b,sizeof(b)); put32(b+30,1); CHECK(!wr_document_init(&d,b,sizeof(b),(wr_guard){0},&e));
    bmp(b,sizeof(b)); CHECK(!wr_document_init(&d,b,821,(wr_guard){0},&e));
    bmp(b,sizeof(b)); put32(b+18,UINT32_MAX); CHECK(!wr_document_init(&d,b,sizeof(b),(wr_guard){0},&e));
    bmp(b,sizeof(b)); put16(b+28,8); put32(b+46,256); CHECK(!wr_document_init(&d,b,sizeof(b),(wr_guard){0},&e));
    CHECK(wr_document_init(&d,b,sizeof(b),(wr_guard){WR_OFFSET,12},&e)); CHECK(d.begin==12 && d.end==sizeof(b));
    CHECK(!wr_document_init(&d,b,sizeof(b),(wr_guard){WR_OFFSET,1000},&e));
    uint8_t wave[78]={0}; memcpy(wave,"RIFF",4); put32(wave+4,70); memcpy(wave+8,"WAVEfmt ",8);
    put32(wave+16,16); put16(wave+20,1); memcpy(wave+36,"JUNK",4); put32(wave+40,1); wave[44]=99;
    memcpy(wave+46,"data",4); put32(wave+50,8); memcpy(wave+62,"LIST",4); put32(wave+66,8);
    CHECK(wr_document_init(&d,wave,sizeof(wave),(wr_guard){0},&e)); CHECK(d.begin==54 && d.end==62);
    put32(wave+50,100); CHECK(!wr_document_init(&d,wave,sizeof(wave),(wr_guard){0},&e));
    uint8_t pgm[]="P5\n# comment\n3 1\n255\n\x20\x23\x0aTAIL";
    CHECK(wr_document_init(&d,pgm,sizeof(pgm)-1,(wr_guard){0},&e)); CHECK(d.end-d.begin==3 && pgm[d.begin]==32);
    uint8_t ppm[]="P6\n1 1\n65535\nabcdef";
    CHECK(wr_document_init(&d,ppm,sizeof(ppm)-1,(wr_guard){0},&e)); CHECK(d.end-d.begin==6);
    CHECK(!wr_document_init(&d,(uint8_t *)"\x89PNG",4,(wr_guard){0},&e));
    CHECK(wr_document_init(&d,nullptr,0,(wr_guard){WR_UNSAFE,0},&e));
}
static void recipes(void) {
    wr_program p={0}, q={0}; wr_error e={0};
    const char *invalid[]={"bogus", "echo nope=1", "echo mix=nan", "echo mix=inf", "echo mix=2", "echo mix=0.5 mix=0.2", "codec nope", "rate 0", "rate 44100 extra", "seed -1", "seed 18446744073709551616", "range 90%:10%", "range 0:101%", "range 1.1:5", "range all extra", "bitcrush bits=2.5", "wah low=6000 high=100", "off"};
    for (size_t i=0;i<sizeof(invalid)/sizeof(*invalid);++i) { CHECK(!wr_program_add(&p,invalid[i],&e)); CHECK(!p.count); }
    add(&p," # comment"); CHECK(!p.count);
    add(&p,"codec alaw"); add(&p,"range 10%:80% # central region"); add(&p,"off echo delay=1");
    add(&p,"seed 0xffffffffffffffff"); CHECK(p.items[3].seed==UINT64_MAX);
    FILE *f=tmpfile(); CHECK(f); CHECK(wr_program_write(&p,f,&e)); rewind(f); CHECK(wr_program_read(&q,f,&e)); fclose(f);
    CHECK(q.count==p.count && !q.items[2].enabled);
    f=tmpfile(); CHECK(f); fputs("xor mask=0xff\nbogus\n",f); rewind(f); CHECK(!wr_program_read(&q,f,&e)); CHECK(q.count==p.count); fclose(f);
    f=tmpfile(); CHECK(f); fwrite("invert\0hidden\n",1,14,f); rewind(f); CHECK(!wr_program_read(&q,f,&e)); fclose(f);
    f=tmpfile(); CHECK(f); fputs("echo",f); rewind(f); CHECK(wr_program_read(&q,f,&e)); fclose(f);
    uint8_t b[16], original[16]; memset(b,0x5a,sizeof(b)); memcpy(original,b,sizeof(b)); wr_document d;
    CHECK(wr_document_init(&d,b,sizeof(b),(wr_guard){WR_UNSAFE,0},&e));
    wr_program_free(&p); add(&p,"xor mask=255"); add(&p,"range 100:200"); add(&p,"invert");
    CHECK(!wr_apply(&d,&p,nullptr,&e)); CHECK(!memcmp(b,original,sizeof(b)));
    wr_program_free(&p); add(&p,"range 1:8"); add(&p,"codec s16le"); add(&p,"xor mask=255");
    CHECK(wr_apply(&d,&p,nullptr,&e)); CHECK(b[0]==original[0] && b[1]!=(uint8_t)original[1] && b[8]==original[8]);
    wr_program_free(&p); memcpy(b,original,sizeof(b)); add(&p,"range 1:7"); add(&p,"codec s16le"); add(&p,"invert");
    CHECK(wr_apply(&d,&p,nullptr,&e)); CHECK(!memcmp(b,original,2) && !memcmp(b+6,original+6,10));
    wr_program_free(&p); wr_program_free(&q);
}
static void effect_properties(void) {
    uint8_t b[854], original[854]; bmp(original,sizeof(original));
    for (size_t i=0;i<wr_effect_count();++i) for (int c=0;c<6;++c) {
        memcpy(b,original,sizeof(b)); wr_document d; wr_error e={0}; wr_program p={0}; char line[80];
        CHECK(wr_document_init(&d,b,sizeof(b),(wr_guard){0},&e));
        snprintf(line,sizeof(line),"codec %s",wr_codec_name((wr_codec)c)); add(&p,line);
        add(&p,"range 10%:90%"); add(&p,wr_effect_at(i)->name); wr_report report;
        CHECK(wr_apply(&d,&p,&report,&e)); CHECK(report.effects==1);
        CHECK(!memcmp(b,original,54+76)); CHECK(!memcmp(b+54+691,original+54+691,sizeof(b)-54-691));
        wr_program_free(&p);
    }
    uint8_t identity[256]; for (unsigned i=0;i<256;++i) identity[i]=(uint8_t)i;
    apply(identity,256,"gain amount=1\necho mix=0\ndistort mix=0\nphaser mix=0\nbitrot probability=0\nshift amount=0\n");
    for (unsigned i=0;i<256;++i) CHECK(identity[i]==i);
    uint8_t impulse[16]={0}; wr_encode(impulse,WR_S16LE,0.5);
    apply(impulse,sizeof(impulse),"codec s16le\nrate 1000\necho delay=1 feedback=0.5 mix=1\n");
    CHECK(wr_decode(impulse,WR_S16LE)==0.5); CHECK(wr_decode(impulse+2,WR_S16LE)==0.5);
    CHECK(wr_decode(impulse+4,WR_S16LE)==0.25); CHECK(wr_decode(impulse+6,WR_S16LE)==0.125);
    uint8_t seq[]={0,1,2,3,4,5,6,7,8,9};
    apply(seq,10,"shift amount=3\n"); CHECK(!memcmp(seq,(uint8_t[]){7,8,9,0,1,2,3,4,5,6},10));
    apply(seq,10,"shift amount=-3\nstutter block=2 repeats=3\n"); CHECK(!memcmp(seq,(uint8_t[]){0,1,0,1,0,1,6,7,6,7},10));
    uint8_t a[1024], z[1024]; memset(a,0,1024); memset(z,0,1024);
    apply(a,1024,"seed 42\nbitrot probability=0.1\n"); apply(z,1024,"seed 42\nbitrot probability=0.1\n"); CHECK(!memcmp(a,z,1024));
    memset(z,0,1024); apply(z,1024,"seed 43\nbitrot probability=0.1\n"); CHECK(memcmp(a,z,1024));
    memset(a,0x55,1024); apply(a,1024,"bitrot probability=1\n"); for (size_t i=0;i<1024;++i) CHECK(a[i]==0xaa);
    for (size_t i=0;i<1024;++i) a[i]=(uint8_t)i;
    apply(a,1024,"shuffle block=1\n"); unsigned histogram[256]={0}; for (size_t i=0;i<1024;++i) ++histogram[a[i]];
    for (size_t i=0;i<256;++i) CHECK(histogram[i]==4);
}
typedef struct {
    const uint8_t *bytes, *original;
    size_t size, effect, effects, starts, ends, middle;
    double fraction;
} progress_check;
static void observe_progress(const wr_progress *p, void *user) {
    progress_check *check=user;
    CHECK(p->name && *p->name); CHECK(p->effects==check->effects);
    CHECK(isfinite(p->fraction) && p->fraction>=0 && p->fraction<=1);
    /* Even 100% denotes an effect finishing in the transactional work buffer. */
    CHECK(!memcmp(check->bytes,check->original,check->size));
    if (p->effect!=check->effect) {
        CHECK(p->effect==check->effect+1); CHECK(p->fraction==0);
        if (check->effect) CHECK(check->fraction==1);
        check->effect=p->effect; check->fraction=0;
    }
    CHECK(p->fraction>=check->fraction); check->fraction=p->fraction;
    if (p->fraction==0) ++check->starts;
    else if (p->fraction==1) ++check->ends;
    else ++check->middle;
}
static void progress(void) {
    enum { N=32769 }; uint8_t bytes[N], expected[N], original[N];
    for (size_t i=0;i<N;++i) original[i]=(uint8_t)(i*17+i/7);
    for (size_t i=0;i<wr_effect_count();++i) {
        wr_program p={0}; wr_document d; wr_error e={0}; wr_report observed, plain;
        add(&p,"codec s16le"); add(&p,"off invert"); add(&p,wr_effect_at(i)->name);
        memcpy(bytes,original,N); memcpy(expected,original,N);
        CHECK(wr_document_init(&d,expected,N,(wr_guard){WR_UNSAFE,0},&e));
        CHECK(wr_apply(&d,&p,&plain,&e));
        d.bytes=bytes;
        progress_check check={.bytes=bytes,.original=original,.size=N,.effects=1};
        CHECK(wr_apply_with_progress(&d,&p,&observed,&e,observe_progress,&check));
        CHECK(check.starts==1 && check.ends==1 && check.middle>0);
        CHECK(!memcmp(bytes,expected,N)); CHECK(observed.changed_bytes==plain.changed_bytes);
        wr_program_free(&p);
    }
    wr_program p={0}; wr_document d; wr_error e={0};
    add(&p,"xor"); add(&p,"seed 42"); add(&p,"off invert"); add(&p,"reverse");
    memcpy(bytes,original,N); CHECK(wr_document_init(&d,bytes,N,(wr_guard){WR_UNSAFE,0},&e));
    progress_check check={.bytes=bytes,.original=original,.size=N,.effects=2};
    CHECK(wr_apply_with_progress(&d,&p,nullptr,&e,observe_progress,&check));
    CHECK(check.starts==2 && check.ends==2 && check.effect==2);
    /* A runtime error after completed effects still rolls the recipe back. */
    add(&p,"range 999999:1000000"); add(&p,"echo");
    memcpy(bytes,original,N); check=(progress_check){.bytes=bytes,.original=original,.size=N,.effects=3};
    CHECK(!wr_apply_with_progress(&d,&p,nullptr,&e,observe_progress,&check));
    CHECK(check.starts==2 && check.ends==2); CHECK(!memcmp(bytes,original,N));
    wr_program_free(&p);
    add(&p,"range 1:1"); add(&p,"pitch");
    check=(progress_check){.bytes=bytes,.original=original,.size=N,.effects=1};
    CHECK(wr_apply_with_progress(&d,&p,nullptr,&e,observe_progress,&check));
    CHECK(check.starts==1 && check.ends==1 && !check.middle);
    CHECK(!memcmp(bytes,original,N)); wr_program_free(&p);
    check=(progress_check){.bytes=bytes,.original=original,.size=N};
    CHECK(wr_apply_with_progress(&d,&p,nullptr,&e,observe_progress,&check));
    CHECK(!check.starts && !check.ends);
}
static uint32_t rng=17;
static uint32_t random32(void) { rng=rng*1664525u+1013904223u; return rng; }
static void malformed_inputs(void) {
    uint8_t bytes[854], backup[854]; wr_document d; wr_error e={0};
    for (unsigned trial=0;trial<20000;++trial) {
        bmp(bytes,sizeof(bytes));
        for (unsigned j=0;j<8;++j) bytes[random32()%sizeof(bytes)]=(uint8_t)random32();
        size_t n=random32()%(sizeof(bytes)+1); memcpy(backup,bytes,sizeof(bytes));
        bool ok=wr_document_init(&d,bytes,n,(wr_guard){0},&e);
        CHECK(!memcmp(bytes,backup,sizeof(bytes)));
        if (ok) CHECK(d.begin<=d.end && d.end<=n);
    }
    for (size_t n=0;n<140;++n) {
        memset(bytes,0,sizeof(bytes)); memcpy(bytes,"BM",2); put32(bytes+14,124);
        CHECK(!wr_document_init(&d,bytes,n,(wr_guard){0},&e));
    }
}
static void range_units_and_repeats(void) {
    uint8_t x[1024],y[1024],original[1024];
    for (size_t i=0;i<sizeof(x);++i) original[i]=(uint8_t)i;
    memcpy(x,original,sizeof(x)); memcpy(y,original,sizeof(y));
    apply(x,sizeof(x),"codec s16le\nrate 1000\nbuffer 1 10ms:20smpl\ncodec u8\nrate 4000\nuse 1\nxor mask=1\nrange 0.1s:110ms\nbias amount=0.125\nrange 600:700\ncodec alaw\nrepeat 3\n");
    apply(y,sizeof(y),"range 20:40\nxor mask=1\ncodec u8\nrange 400:440\nbias amount=0.125\nbias amount=0.125\nbias amount=0.125\nbias amount=0.125\n");
    CHECK(!memcmp(x,y,sizeof(x)));
    memcpy(x,original,sizeof(x)); memcpy(y,original,sizeof(y));
    apply(x,sizeof(x),"seed 42\nrange 10%:50%\nnoise amount=0.1\noff reverse\nrange all\nseed 777\nrepeat 2\nnoise amount=0.2\n");
    apply(y,sizeof(y),"seed 42\nrange 10%:50%\nnoise amount=0.1\nseed 42\nnoise amount=0.1\nseed 42\nnoise amount=0.1\nseed 777\nrange all\nnoise amount=0.2\n");
    CHECK(!memcmp(x,y,sizeof(x)));
    wr_program p={0}; wr_error e={0}; wr_document d;
    const char *bad[]={"range 1.5smpl:4smpl","range 1hz:4hz","range 0:101%","repeat 0","repeat 4097","repeat 1.5","repeat nan","repeat 1 extra"};
    for (size_t i=0;i<sizeof(bad)/sizeof(*bad);++i) CHECK(!wr_program_add(&p,bad[i],&e) && p.count==0);
    CHECK(wr_document_init(&d,x,sizeof(x),(wr_guard){WR_UNSAFE,0},&e));
    add(&p,"repeat"); memcpy(x,original,sizeof(x));
    CHECK(!wr_apply(&d,&p,nullptr,&e)); CHECK(!memcmp(x,original,sizeof(x))); wr_program_free(&p);
    add(&p,"reverse"); add(&p,"repeat 4096");
    CHECK(!wr_apply(&d,&p,nullptr,&e)); CHECK(!memcmp(x,original,sizeof(x))); wr_program_free(&p);
    add(&p,"reverse"); add(&p,"range 0:1e300s"); add(&p,"reverse");
    CHECK(!wr_apply(&d,&p,nullptr,&e)); CHECK(!memcmp(x,original,sizeof(x))); wr_program_free(&p);
    add(&p,"xor"); add(&p,"off repeat 3"); add(&p,"repeat 2");
    progress_check check={.bytes=x,.original=original,.size=sizeof(x),.effects=3};
    CHECK(wr_apply_with_progress(&d,&p,nullptr,&e,observe_progress,&check));
    CHECK(check.starts==3 && check.ends==3); wr_program_free(&p);
}
int main(void) {
    codecs(); formats(); recipes(); effect_properties(); progress(); malformed_inputs(); range_units_and_repeats();
    printf("libwrack: %u checks passed\n",checks); return 0;
}
