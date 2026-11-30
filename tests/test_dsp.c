#include "wrack.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"%s:%d: failed: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
static const double pi=3.14159265358979323846;
static bool run(uint8_t *bytes, size_t size, const char *recipe, wr_error *error) {
    wr_program p={0}; wr_document d;
    FILE *f=tmpfile(); CHECK(f); fputs(recipe,f); rewind(f);
    CHECK(wr_program_read(&p,f,error)); fclose(f);
    CHECK(wr_document_init(&d,bytes,size,(wr_guard){WR_UNSAFE,0},error));
    bool ok=wr_apply(&d,&p,nullptr,error); wr_program_free(&p); return ok;
}
static void apply(uint8_t *b, size_t size, const char *recipe) {
    wr_error e={0}; bool ok=run(b,size,recipe,&e);
    if (!ok) fprintf(stderr,"%s: %s\n",recipe,e.message);
    CHECK(ok);
}
static void tone(uint8_t *b, size_t n, double frequency, double rate, double amplitude) {
    for (size_t i=0;i<n;++i) wr_encode(b+2*i,WR_S16LE,amplitude*cos(2*pi*frequency*(double)i/rate));
}
static double energy(const uint8_t *b, size_t begin, size_t end) {
    double total=0;
    for (size_t i=begin;i<end;++i) { double x=wr_decode(b+2*i,WR_S16LE); total+=x*x; }
    return total/(double)(end-begin);
}
static double amplitude(const uint8_t *b, size_t begin, size_t end, double frequency, double rate) {
    double re=0, im=0;
    for (size_t i=begin;i<end;++i) {
        double x=wr_decode(b+2*i,WR_S16LE), angle=2*pi*frequency*(double)i/rate;
        re+=x*cos(angle); im+=x*sin(angle);
    }
    return 2*hypot(re,im)/(double)(end-begin);
}
static void levels(void) {
    uint8_t b[4096], original[4096]; wr_error e={0};
    tone(b,2048,0,8000,0.25);
    apply(b,sizeof(b),"codec s16le\namplify db=6.020599913279624\n");
    CHECK(fabs(wr_decode(b,WR_S16LE)-0.5)<1.0/32768);
    memcpy(original,b,sizeof(b));
    CHECK(!run(b,sizeof(b),"codec s16le\ninvert\namplify db=12 clipping=0\n",&e));
    CHECK(strstr(e.message,"clip")); CHECK(!memcmp(b,original,sizeof(b)));
    apply(b,sizeof(b),"codec s16le\namplify db=12 clipping=1\n"); CHECK(wr_decode(b,WR_S16LE)>0.999);
    tone(b,2048,0,8000,0.5);
    apply(b,sizeof(b),"codec s16le\ncompressor threshold=-18 ratio=4 knee=0 attack=0 release=0\n");
    double expected=pow(10,(-18+(20*log10(0.5)+18)/4)/20);
    CHECK(fabs(wr_decode(b,WR_S16LE)-expected)<1.0/32768);
    tone(b,2048,0,8000,0.01);
    apply(b,sizeof(b),"codec s16le\ncompressor threshold=-18 ratio=4 knee=0 attack=0 release=0\n");
    CHECK(fabs(wr_decode(b,WR_S16LE)-0.01)<1.0/32768);
    tone(b,2048,0,8000,0.125);
    apply(b,sizeof(b),"codec s16le\ncompressor threshold=-18.06179973983887 ratio=4 knee=12 attack=0 release=0\n");
    CHECK(fabs(wr_decode(b,WR_S16LE)-0.125*pow(10,-1.125/20))<1.0/32768);
    tone(b,2048,0,8000,0.5);
    apply(b,sizeof(b),"codec s16le\nrate 1000\ncompressor threshold=-18 ratio=4 knee=0 attack=10 release=10\n");
    CHECK(wr_decode(b,WR_S16LE)>wr_decode(b+200,WR_S16LE));
    CHECK(fabs(wr_decode(b+400,WR_S16LE)-expected)<1.0/32768);
    /* Lookahead must anticipate AND catch a peak, without moving any samples. */
    tone(b,2048,0,1000,0.01); wr_encode(b+20,WR_S16LE,0.5);
    apply(b,sizeof(b),"codec s16le\nrate 1000\ncompressor threshold=-18 ratio=4 knee=0 attack=0 release=0 lookahead=2\n");
    CHECK(fabs(wr_decode(b+20,WR_S16LE)-expected)<1.0/32768);
    CHECK(wr_decode(b+16,WR_S16LE)<wr_decode(b+14,WR_S16LE));
    CHECK(wr_decode(b+22,WR_S16LE)>wr_decode(b+18,WR_S16LE));
}
static void delays(void) {
    uint8_t b[256]={0}; wr_encode(b,WR_S16LE,0.5);
    apply(b,sizeof(b),"codec s16le\nrate 1000\ndelay time=8 level=-6.020599913279624 echoes=3 mix=1\n");
    for (size_t i=0;i<128;++i) {
        double expected=i==0 ? 0.5 : i==8 ? 0.25 : i==16 ? 0.125 : i==24 ? 0.0625 : 0;
        CHECK(fabs(wr_decode(b+2*i,WR_S16LE)-expected)<1.0/32768);
    }
    for (int type=1;type<=2;++type) {
        memset(b,0,sizeof(b)); wr_encode(b,WR_S16LE,0.125); char recipe[160];
        snprintf(recipe,sizeof(recipe),"codec s16le\nrate 1000\ndelay time=16 level=0 echoes=3 mix=1 type=%d",type);
        apply(b,sizeof(b),recipe);
        for (size_t i=0;i<128;++i) {
            bool present=i==0 || i==37 || (type==1 ? i==16 || i==28 : i==9 || i==21);
            CHECK(wr_decode(b+2*i,WR_S16LE)==(present ? 0.125 : 0));
        }
    }
    /* Fractional delays interpolate rather than snapping to an integer. */
    memset(b,0,sizeof(b)); wr_encode(b,WR_S16LE,0.5);
    apply(b,sizeof(b),"codec s16le\nrate 1000\ndelay time=1.5 level=0 echoes=1 mix=1\n");
    CHECK(wr_decode(b+2,WR_S16LE)==0.25);
    CHECK(wr_decode(b+4,WR_S16LE)==0.25);
    /* Modulation with zero depth is a known dry/wet delayed copy. */
    const char *names[]={"chorus","flanger"};
    for (size_t j=0;j<2;++j) {
        memset(b,0,sizeof(b)); wr_encode(b,WR_S16LE,0.5); char recipe[160];
        snprintf(recipe,sizeof(recipe),"codec s16le\nrate 1000\n%s delay=4 depth=0 feedback=0 mix=0.5",names[j]);
        apply(b,sizeof(b),recipe);
        for (size_t i=0;i<128;++i) CHECK(wr_decode(b+2*i,WR_S16LE)==(i==0 || i==4 ? 0.25 : 0));
    }
}
static void filters(void) {
    enum { N=16000 }; uint8_t b[2*N]; wr_error e={0};
    tone(b,N,1000,8000,0.1);
    apply(b,sizeof(b),"codec s16le\nrate 8000\nnotch frequency=1000 q=10\n");
    CHECK(amplitude(b,8000,N,1000,8000)<0.0001);
    tone(b,N,2000,8000,0.1);
    apply(b,sizeof(b),"codec s16le\nrate 8000\nnotch frequency=1000 q=10\n");
    CHECK(amplitude(b,8000,N,2000,8000)>0.099);
    double wide, narrow;
    tone(b,N,1100,8000,0.1); apply(b,sizeof(b),"codec s16le\nrate 8000\nnotch frequency=1000 q=1");
    wide=amplitude(b,8000,N,1100,8000);
    tone(b,N,1100,8000,0.1); apply(b,sizeof(b),"codec s16le\nrate 8000\nnotch frequency=1000 q=10");
    narrow=amplitude(b,8000,N,1100,8000); CHECK(narrow>wide*3);
    for (int type=0;type<2;++type) for (int high=0;high<2;++high) {
        tone(b,N,high ? 4000 : 0,8000,0.125); char recipe[160];
        snprintf(recipe,sizeof(recipe),"codec s16le\nrate 8000\nshelf type=%d frequency=1000 gain=6.020599913279624",type);
        apply(b,sizeof(b),recipe);
        double expected=type==high ? 0.25 : 0.125;
        CHECK(fabs(sqrt(energy(b,8000,N))-expected)<0.0001);
    }
    tone(b,N,1000,8000,0.1);
    apply(b,sizeof(b),"codec s16le\nrate 8000\nshelf frequency=1000 gain=6.020599913279624");
    CHECK(fabs(amplitude(b,8000,N,1000,8000)-0.1*sqrt(2))<0.0001);
    uint8_t before[sizeof(b)]; memcpy(before,b,sizeof(b));
    CHECK(!run(b,sizeof(b),"codec s16le\nrate 1000\ninvert\nnotch frequency=500",&e));
    CHECK(strstr(e.message,"Nyquist")); CHECK(!memcmp(before,b,sizeof(b)));
    CHECK(!run(b,sizeof(b),"codec s16le\nrate 1000\nshelf frequency=501",&e));
    CHECK(!memcmp(before,b,sizeof(b)));
}
static void reverberation(void) {
    enum { N=16000 }; uint8_t a[N*2]={0}, b[N*2]={0};
    wr_encode(a,WR_S16LE,0.5); wr_encode(b,WR_S16LE,0.5);
    apply(a,sizeof(a),"codec s16le\nrate 8000\nreverb predelay=0 wet=0 wetonly=1\n");
    apply(b,sizeof(b),"codec s16le\nrate 8000\nreverb predelay=10 wet=0 wetonly=1\n");
    CHECK(!memcmp(b,(uint8_t[160]){0},160)); CHECK(!memcmp(a,b+160,sizeof(a)-160));
    CHECK(energy(a,100,8000)>1e-7); CHECK(wr_decode(a,WR_S16LE)==0);
    memset(a,0,sizeof(a)); memset(b,0,sizeof(b)); wr_encode(a,WR_S16LE,0.5); wr_encode(b,WR_S16LE,0.5);
    apply(a,sizeof(a),"codec s16le\nrate 8000\nreverb predelay=0 wetonly=1 reverberance=10\n");
    apply(b,sizeof(b),"codec s16le\nrate 8000\nreverb predelay=0 wetonly=1 reverberance=90\n");
    CHECK(energy(b,4000,8000)>energy(a,4000,8000)*10);
    CHECK(energy(b,12000,N)<energy(b,4000,8000));
}
static void pitching(void) {
    enum { N=16384 }; uint8_t b[N*2];
    for (int semitones=-12;semitones<=12;semitones+=24) {
        tone(b,N,440,8192,0.2); char recipe[160];
        snprintf(recipe,sizeof(recipe),"codec s16le\nrate 8192\npitch semitones=%d window=62.5",semitones);
        apply(b,sizeof(b),recipe);
        double target=semitones<0 ? 220 : 880;
        double peak=amplitude(b,4096,12288,target,8192);
        CHECK(peak>0.05);
        CHECK(peak>10*amplitude(b,4096,12288,440,8192));
        CHECK(peak>10*amplitude(b,4096,12288,target+20,8192));
        CHECK(energy(b,4096,12288)>0.001);
    }
    /* Delay's pitch knob changes each echo's playback rate, like Pitch/Tempo. */
    tone(b,N,440,8192,0.2);
    apply(b,sizeof(b),"codec s16le\nrate 8192\ndelay time=0 echoes=1 level=0 pitch=2 mix=1\n");
    CHECK(amplitude(b,4096,12288,440*exp2(2.0/12),8192)>0.1);
}
static void invariants(void) {
    uint8_t b[513], original[513]; for (size_t i=0;i<sizeof(b);++i) original[i]=(uint8_t)i;
    const char *neutral="amplify db=0\ncompressor ratio=1 makeup=0\npitch semitones=0\npitch mix=0\n"
                        "delay mix=0\nnotch mix=0\nshelf gain=0\nchorus mix=0\nflanger mix=0\n";
    for (int c=WR_ULAW;c<=WR_S16BE;++c) {
        char recipe[512]; snprintf(recipe,sizeof(recipe),"codec %s\n%s",wr_codec_name((wr_codec)c),neutral);
        memcpy(b,original,sizeof(b)); apply(b,sizeof(b),recipe); CHECK(!memcmp(b,original,sizeof(b)));
    }
    const char *names[]={"reverb","delay","amplify","compressor","pitch","notch","shelf","chorus","flanger"};
    for (size_t j=0;j<sizeof(names)/sizeof(*names);++j) {
        char recipe[200]; snprintf(recipe,sizeof(recipe),"codec s16le\nrange 3:507\n%s",names[j]);
        memcpy(b,original,sizeof(b)); apply(b,sizeof(b),recipe);
        CHECK(!memcmp(b,original,4)); CHECK(!memcmp(b+506,original+506,7));
        uint8_t repeat[513]; memcpy(repeat,original,sizeof(repeat)); apply(repeat,sizeof(repeat),recipe);
        CHECK(!memcmp(b,repeat,sizeof(b)));
        for (size_t n=0;n<=3;++n) {
            snprintf(recipe,sizeof(recipe),"codec s16le\n%s",names[j]);
            memcpy(b,original,sizeof(b)); apply(b,n,recipe); CHECK(!memcmp(b+n,original+n,sizeof(b)-n));
        }
    }
    /* All legal parameter extremes, including minimal/maximal interpretation
     * rates, run on odd-sized buffers under ASan/UBSan. Frequency checks use
     * valid, rate-relative values. */
    for (size_t j=0;j<wr_effect_count();++j) {
        const wr_effect_info *f=wr_effect_at(j); bool added=false;
        for (size_t k=0;k<sizeof(names)/sizeof(*names);++k) if (!strcmp(f->name,names[k])) added=true;
        if (!added) continue;
        for (int high=0;high<2;++high) for (int rate=1;rate<=768000;rate*=768000) {
            char recipe[512]; int used=snprintf(recipe,sizeof(recipe),"codec s16le\nrate %d\n%s",rate,f->name);
            for (size_t k=0;k<f->parameter_count;++k) {
                double value=high ? f->parameters[k].maximum : f->parameters[k].minimum;
                if (!strcmp(f->parameters[k].name,"frequency")) value=(double)rate*0.49;
                used+=snprintf(recipe+(size_t)used,sizeof(recipe)-(size_t)used," %s=%.15g",f->parameters[k].name,value);
            }
            memcpy(b,original,sizeof(b)); apply(b,sizeof(b),recipe); CHECK(b[512]==original[512]);
            if (rate==768000) break;
        }
    }
}
int main(void) {
    levels(); delays(); filters(); reverberation(); pitching(); invariants();
    printf("DSP: %u checks passed\n",checks); return 0;
}
