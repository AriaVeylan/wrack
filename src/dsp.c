#include "internal.h"

/* Original implementations; algorithm/control references are in docs/effects.md.
 * Every processor is mono, starts with empty state and retains the byte count. */
static void store_sample(uint8_t *b, wr_codec codec, double original, double value) {
    if (value != original) wr_encode(b,codec,value);
}
typedef struct { double *data; size_t size, at; double low; } ring;
static bool ring_init(ring *r, size_t n) {
    r->size=n ? n : 1; r->data=calloc(r->size,sizeof(*r->data));
    return r->data!=nullptr;
}
static double exchange(ring *r, double x) {
    double y=r->data[r->at]; r->data[r->at]=x;
    if (++r->at==r->size) r->at=0;
    return y;
}
bool wr_reverb(uint8_t *b, size_t n, wr_codec codec, double rate, const double *p, wr_error *e, wr_progress_state *progress) {
    /* Parallel damped feedback combs followed by serial all-pass diffusers.
     * Unequal delays avoid a single dominant resonance. Scale the room in time. */
    static const double comb_ms[]={25.31,26.94,28.96,30.75,32.24,33.81,35.31,36.67};
    static const double diffuse_ms[]={12.61,10.00,7.73,5.10};
    ring comb[8]={{0}}, diffuse[4]={{0}}, pre={0}; bool ok=false;
    double room=0.25+0.75*p[0]/100, feedback=0.28+0.7*p[1]/100;
    double damping=pow(p[2]*0.009,44100/rate);
    size_t predelay=(size_t)round(p[3]*rate/1000), width=wr_codec_width(codec);
    double wet=pow(10,p[6]/20), dry=p[8]!=0 ? 0 : pow(10,p[7]/20);
    double bass=0, treble=0;
    double hp=exp(-2*WR_PI*fmin(1000*pow(1-p[4]/100,2),rate*0.45)/rate);
    double lp=exp(-2*WR_PI*fmin(400*pow(50,p[5]/100),rate*0.45)/rate);
    if (predelay && !ring_init(&pre,predelay)) goto done;
    for (size_t j=0;j<8;++j)
        if (!ring_init(comb+j,(size_t)fmax(1,round(comb_ms[j]*room*rate/1000)))) goto done;
    for (size_t j=0;j<4;++j)
        if (!ring_init(diffuse+j,(size_t)fmax(1,round(diffuse_ms[j]*room*rate/1000)))) goto done;
    for (size_t i=0;i<n;++i) {
        wr_progress_tick(progress,i,n);
        uint8_t *at=b+i*width;
        double x=wr_decode(at,codec), input=predelay ? exchange(&pre,x) : x, sum=0;
        for (size_t j=0;j<8;++j) {
            ring *r=comb+j; double old=r->data[r->at];
            r->low=(1-damping)*old+damping*r->low;
            exchange(r,input+feedback*r->low); sum+=old/8;
        }
        for (size_t j=0;j<4;++j) {
            ring *r=diffuse+j;
            double y=r->data[r->at]-0.5*sum;
            exchange(r,sum+0.5*y); sum=y;
        }
        if (p[4]<100) { bass=(1-hp)*sum+hp*bass; sum-=bass; }
        if (p[5]<100) { treble=(1-lp)*sum+lp*treble; sum=treble; }
        store_sample(at,codec,x,dry*x+wet*sum);
    }
    ok=true;
done:
    free(pre.data);
    for (size_t j=0;j<8;++j) free(comb[j].data);
    for (size_t j=0;j<4;++j) free(diffuse[j].data);
    return ok || wr_fail(e,"cannot allocate reverb delay lines");
}

static double sample_at(const uint8_t *b, size_t n, size_t width, wr_codec codec, double at) {
    if (at<=-1 || at>=(double)n) return 0;
    if (at<0) return (at+1)*wr_decode(b,codec);
    size_t i=(size_t)at; double fraction=at-(double)i;
    double a=wr_decode(b+i*width,codec), next=i+1<n ? wr_decode(b+(i+1)*width,codec) : 0;
    return a+(next-a)*fraction;
}
bool wr_delay(uint8_t *b, size_t n, wr_codec codec, double rate, const double *p, wr_error *e, wr_progress_state *progress) {
    if (p[5]==0) return true;
    size_t width=wr_codec_width(codec), size;
    if (ckd_mul(&size,n,width)) return wr_fail(e,"delay source size overflow");
    uint8_t *source=malloc(size);
    if (!source) return wr_fail(e,"cannot allocate delay source");
    memcpy(source,b,size);
    double offsets[30], gains[30], ratios[30], offset=0;
    int echoes=(int)p[2];
    for (int j=0;j<echoes;++j) {
        double spacing=p[0]*rate/1000;
        if (p[3]==1) spacing*=pow(0.75,j);
        if (p[3]==2) spacing*=pow(0.75,echoes-1-j);
        offsets[j]=offset+=spacing;
        gains[j]=pow(10,p[1]*(j+1)/20);
        ratios[j]=exp2(p[4]*(j+1)/12);
    }
    for (size_t i=0;i<n;++i) {
        wr_progress_tick(progress,i,n);
        double x=wr_decode(source+i*width,codec), sum=0;
        for (int j=0;j<echoes;++j) {
            sum+=gains[j]*sample_at(source,n,width,codec,((double)i-offsets[j])*ratios[j]);
        }
        store_sample(b+i*width,codec,x,x+p[5]*sum);
    }
    free(source); return true;
}

/* A fractional tap before the current write position. Delay is at least one
 * sample; this also makes zero-ms settings well-defined at very low rates. */
static double tap(const ring *r, double delay) {
    delay=fmax(1,delay);
    size_t whole=(size_t)floor(delay); double fraction=delay-(double)whole;
    size_t a=(r->at+r->size-whole)%r->size, next=(a+r->size-1)%r->size;
    return r->data[a]+fraction*(r->data[next]-r->data[a]);
}
bool wr_moddelay(uint8_t *b, size_t n, wr_codec codec, double rate, const double *p, bool chorus, wr_error *e, wr_progress_state *progress) {
    if (p[4]==0) return true;
    ring r={0}; size_t width=wr_codec_width(codec);
    size_t capacity=(size_t)ceil((p[0]+p[1])*rate/1000)+3;
    if (!ring_init(&r,capacity)) return wr_fail(e,"cannot allocate modulation delay");
    unsigned voices=chorus ? (unsigned)p[5] : 1;
    double phase=0, step=2*WR_PI*p[2]/rate;
    for (size_t i=0;i<n;++i) {
        wr_progress_tick(progress,i,n);
        double x=wr_decode(b+i*width,codec), wet=0;
        for (unsigned j=0;j<voices;++j) {
            double wave=sin(phase+2*WR_PI*j/voices);
            double ms=p[0]+p[1]*wave;
            wet+=tap(&r,ms*rate/1000)/(double)voices;
        }
        exchange(&r,wr_clamp(x+p[3]*wet,-16,16));
        store_sample(b+i*width,codec,x,x+(wet-x)*p[4]);
        phase=fmod(phase+step,2*WR_PI);
    }
    free(r.data); return true;
}

typedef struct { double re, im; } spectrum;
/* Iterative radix-two FFT, with the inverse scaled by 1/N. */
static void fft(spectrum *x, size_t n, bool inverse) {
    for (size_t i=1,j=0;i<n;++i) {
        size_t bit=n/2;
        for (;j&bit;bit>>=1) j^=bit;
        j^=bit;
        if (i<j) { spectrum tmp=x[i]; x[i]=x[j]; x[j]=tmp; }
    }
    for (size_t span=2;span<=n;span*=2) {
        double angle=(inverse ? 2 : -2)*WR_PI/(double)span;
        spectrum step={cos(angle),sin(angle)};
        for (size_t start=0;start<n;start+=span) {
            spectrum rotation={1,0};
            for (size_t j=0;j<span/2;++j) {
                spectrum a=x[start+j], b=x[start+j+span/2];
                spectrum t={b.re*rotation.re-b.im*rotation.im,b.re*rotation.im+b.im*rotation.re};
                x[start+j]=(spectrum){a.re+t.re,a.im+t.im};
                x[start+j+span/2]=(spectrum){a.re-t.re,a.im-t.im};
                rotation=(spectrum){rotation.re*step.re-rotation.im*step.im,
                                    rotation.re*step.im+rotation.im*step.re};
            }
        }
    }
    if (inverse) for (size_t i=0;i<n;++i) { x[i].re/=(double)n; x[i].im/=(double)n; }
}
bool wr_pitch(uint8_t *b, size_t n, wr_codec codec, double rate, const double *p, wr_error *e, wr_progress_state *progress) {
    if (p[0]==0 || p[2]==0) return true;
    size_t size=256, width=wr_codec_width(codec);
    while (size<8192 && (double)size<p[1]*rate/1000) size*=2;
    size_t hop=size/8, bins=size/2+1;
    /* Fixed-size state: input/OLA windows, phases and remapped bin magnitudes.
     * Read-ahead plus retained input overlap permits in-place output safely. */
    double *memory=calloc(size*9,sizeof(*memory));
    spectrum *data=calloc(size,sizeof(*data));
    if (!memory || !data) { free(memory); free(data); return wr_fail(e,"cannot allocate pitch windows"); }
    double *input=memory, *output=input+size, *weight=output+size, *window=weight+size;
    double *previous=window+size, *phase=previous+size, *magnitude=phase+size;
    double *frequency=magnitude+size, *dry=frequency+size;
    for (size_t j=0;j<size;++j) window[j]=0.5-0.5*cos(2*WR_PI*(double)j/(double)size);
    double ratio=exp2(p[0]/12), step=2*WR_PI*(double)hop/(double)size;
    size_t read=0, written=0, warmup=size/hop-1;
    while (written<n) {
        wr_progress_tick(progress,written,n);
        memmove(input,input+hop,(size-hop)*sizeof(*input));
        for (size_t j=size-hop;j<size;++j) input[j]=read<n ? wr_decode(b+(read++)*width,codec) : 0;
        for (size_t j=0;j<size;++j) data[j]=(spectrum){input[j]*window[j],0};
        fft(data,size,false);
        memset(magnitude,0,size*sizeof(*magnitude)); memset(frequency,0,size*sizeof(*frequency));
        double dc=data[0].re;
        for (size_t j=1;j<bins-1;++j) {
            double angle=atan2(data[j].im,data[j].re), amplitude=hypot(data[j].re,data[j].im);
            double delta=remainder(angle-previous[j]-(double)j*step,2*WR_PI);
            previous[j]=angle;
            double omega=((double)j*step+delta)/(double)hop*ratio;
            double dest=(double)j*ratio; size_t k=(size_t)floor(dest);
            double fraction=dest-(double)k;
            for (size_t side=0;side<2;++side) if (k+side>0 && k+side<bins-1) {
                double amount=amplitude*(side ? fraction : 1-fraction);
                magnitude[k+side]+=amount; frequency[k+side]+=amount*omega;
            }
        }
        memset(data,0,size*sizeof(*data)); data[0].re=dc;
        for (size_t j=1;j<bins-1;++j) {
            if (magnitude[j]!=0) phase[j]=remainder(phase[j]+frequency[j]/magnitude[j]*(double)hop,2*WR_PI);
            data[j]=(spectrum){magnitude[j]*cos(phase[j]),magnitude[j]*sin(phase[j])};
            data[size-j]=(spectrum){data[j].re,-data[j].im};
        }
        fft(data,size,true);
        for (size_t j=0;j<size;++j) {
            output[j]+=data[j].re*window[j]; weight[j]+=window[j]*window[j];
            dry[j]=input[j];
        }
        if (warmup) --warmup;
        else for (size_t j=0;j<hop && written<n;++j,++written) {
            double wet=weight[j]>1e-12 ? output[j]/weight[j] : 0;
            store_sample(b+written*width,codec,dry[j],dry[j]+(wet-dry[j])*p[2]);
        }
        memmove(output,output+hop,(size-hop)*sizeof(*output));
        memmove(weight,weight+hop,(size-hop)*sizeof(*weight));
        memset(output+size-hop,0,hop*sizeof(*output)); memset(weight+size-hop,0,hop*sizeof(*weight));
    }
    free(data); free(memory); return true;
}
