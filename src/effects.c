#include "internal.h"

#define P(n,d,l,h,i) {n,d,l,h,i}
static const wr_effect_info effects[] = {
    {"gain", "Multiply sample amplitude", false, 1, {P("amount",1.5,-100,100,false)}},
    {"bias", "Add a DC offset", false, 1, {P("amount",0.1,-2,2,false)}},
    {"invert", "Invert sample polarity", false, 0, {{0}}},
    {"echo", "Feedback delay; delay is milliseconds", false, 3,
        {P("delay",20,0.01,10000,false), P("feedback",0.45,-0.99,0.99,false), P("mix",0.6,0,1,false)}},
    {"distort", "Normalized tanh soft saturation", false, 2, {P("drive",8,0.01,100,false), P("mix",1,0,1,false)}},
    {"clip", "Hard clipping with optional wet/dry mix", false, 2, {P("threshold",0.25,0.0001,1,false), P("mix",1,0,1,false)}},
    {"fold", "Triangle wave folding", false, 2, {P("drive",4,1,100,false), P("mix",1,0,1,false)}},
    {"chebyshev", "Chebyshev polynomial harmonic distortion", false, 2, {P("order",5,1,32,true), P("mix",0.8,0,1,false)}},
    {"phaser", "Swept cascade of all-pass filters", false, 5,
        {P("rate",0.7,0,100,false), P("depth",0.8,0,1,false), P("feedback",0.4,-0.95,0.95,false),
         P("stages",6,1,12,true), P("mix",0.7,0,1,false)}},
    {"wah", "Swept resonant band-pass filter", false, 5,
        {P("rate",1.5,0,100,false), P("low",200,1,20000,false), P("high",4000,1,20000,false),
         P("q",2,0.1,20,false), P("mix",0.8,0,1,false)}},
    {"lowpass", "One-pole low-pass filter", false, 2, {P("cutoff",1000,1,20000,false), P("mix",1,0,1,false)}},
    {"highpass", "One-pole high-pass filter", false, 2, {P("cutoff",1000,1,20000,false), P("mix",1,0,1,false)}},
    {"tremolo", "Amplitude modulation", false, 2, {P("rate",8,0,20000,false), P("depth",0.9,0,1,false)}},
    {"ringmod", "Bipolar sine modulation", false, 2, {P("frequency",440,0,20000,false), P("mix",1,0,1,false)}},
    {"bitcrush", "Quantize amplitude and hold samples", false, 3,
        {P("bits",4,1,16,true), P("hold",1,1,65536,true), P("mix",1,0,1,false)}},
    {"gate", "Silence samples below threshold", false, 1, {P("threshold",0.1,0,1,false)}},
    {"normalize", "Scale the selection to a target peak", false, 1, {P("peak",0.95,0,1,false)}},
    {"noise", "Add repeatable uniform noise", false, 1, {P("amount",0.2,0,2,false)}},
    {"reverse", "Reverse bytes in the selected range", true, 0, {{0}}},
    {"xor", "XOR each byte with a mask", true, 1, {P("mask",85,0,255,true)}},
    {"and", "AND each byte with a mask", true, 1, {P("mask",240,0,255,true)}},
    {"or", "OR each byte with a mask", true, 1, {P("mask",15,0,255,true)}},
    {"rotate", "Rotate bits left within every byte", true, 1, {P("bits",1,0,7,true)}},
    {"bitswap", "Exchange two bit positions in each byte", true, 2, {P("a",0,0,7,true), P("b",7,0,7,true)}},
    {"bitrot", "Independently flip bits with a probability", true, 1, {P("probability",0.01,0,1,false)}},
    {"shuffle", "Fisher-Yates shuffle of whole blocks; retain tail", true, 1, {P("block",64,1,16777216,true)}},
    {"stutter", "Repeat the first block of each block group", true, 2,
        {P("block",128,1,16777216,true), P("repeats",4,1,65536,true)}},
    {"dropout", "Replace random blocks with a byte value", true, 3,
        {P("probability",0.2,0,1,false), P("block",64,1,16777216,true), P("value",0,0,255,true)}},
    {"sort", "Sort bytes ascending inside each block", true, 1, {P("block",256,1,16777216,true)}},
    {"shift", "Circular byte displacement, positive moves right", true, 1, {P("amount",128,-2147483647,2147483647,true)}},
    {"reverb", "Room reflections; % controls, predelay ms, wet/dry dB; wetonly=1 removes dry", false, 9,
        {P("room",75,0,100,false), P("reverberance",50,0,100,false), P("damping",50,0,100,false),
         P("predelay",10,0,200,false), P("tone_low",100,0,100,false), P("tone_high",100,0,100,false),
         P("wet",-1,-60,12,false), P("dry",-1,-60,12,false), P("wetonly",0,0,1,true)}},
    {"delay", "Finite echoes; time ms, level dB, pitch semitones; type 0 regular/1 bounce/2 reverse bounce", false, 6,
        {P("time",300,0,5000,false), P("level",-6,-30,1,false), P("echoes",5,1,30,true),
         P("type",0,0,2,true), P("pitch",0,-2,2,false), P("mix",0.5,0,1,false)}},
    {"amplify", "Amplify by dB; clipping=0 rejects overload, clipping=1 permits it", false, 2,
        {P("db",6,-60,60,false), P("clipping",1,0,1,true)}},
    {"compressor", "Dynamic compression; threshold/knee/makeup dB, attack/release/lookahead ms, ratio N:1", false, 8,
        {P("threshold",-18,-60,0,false), P("ratio",4,1,100,false), P("knee",6,0,40,false),
         P("attack",10,0,1000,false), P("release",100,0,5000,false), P("makeup",0,-24,60,false),
         P("lookahead",0,0,100,false), P("mix",1,0,1,false)}},
    {"pitch", "Change Pitch without changing duration; semitones, window ms; spectral overlap-add", false, 3,
        {P("semitones",7,-24,24,false), P("window",50,5,200,false), P("mix",1,0,1,false)}},
    {"notch", "Notch Filter; frequency Hz, higher Q narrows the rejected band", false, 3,
        {P("frequency",60,0.01,384000,false), P("q",1,0.1,1000,false), P("mix",1,0,1,false)}},
    {"shelf", "Shelf Filter; type 0 low/1 high, frequency Hz, gain dB; 6 dB/octave", false, 4,
        {P("type",0,0,1,true), P("frequency",1000,0.01,384000,false), P("gain",-6,-72,72,false), P("mix",1,0,1,false)}},
    {"chorus", "Layer modulated delay voices; delay/depth ms, rate Hz, voices 1..8", false, 6,
        {P("delay",25,0,100,false), P("depth",5,0,50,false), P("rate",0.8,0,20,false),
         P("feedback",0,-0.95,0.95,false), P("mix",0.5,0,1,false), P("voices",3,1,8,true)}},
    {"flanger", "Swept comb interference; delay/depth ms, rate Hz; negative feedback hollows the pattern", false, 5,
        {P("delay",2,0,100,false), P("depth",2,0,50,false), P("rate",0.3,0,20,false),
         P("feedback",0.6,-0.95,0.95,false), P("mix",0.5,0,1,false)}}
};
#undef P
enum { GAIN, BIAS, INVERT, ECHO, DISTORT, CLIP, FOLD, CHEBYSHEV, PHASER, WAH,
       LOWPASS, HIGHPASS, TREMOLO, RINGMOD, BITCRUSH, GATE, NORMALIZE, NOISE,
       REVERSE, XOR, AND, OR, ROTATE, BITSWAP, BITROT, SHUFFLE, STUTTER, DROPOUT, SORT, SHIFT,
       REVERB, DELAY, AMPLIFY, COMPRESSOR, PITCH, NOTCH, SHELF, CHORUS, FLANGER };

size_t wr_effect_count(void) { return sizeof(effects) / sizeof(*effects); }
const wr_effect_info *wr_effect_at(size_t i) { return i < wr_effect_count() ? effects + i : nullptr; }
static double blend(double a, double b, double mix) { return a + (b - a) * mix; }
static void reverse_bytes(uint8_t *b, size_t n, wr_progress_state *progress, size_t offset, size_t total) {
    for (size_t i = 0; i < n / 2; ++i) {
        wr_progress_tick(progress,offset+i,total);
        uint8_t t = b[i]; b[i] = b[n-1-i]; b[n-1-i] = t;
    }
}
/* Rejection sampling avoids modulo bias in block permutations. */
static uint64_t random_below(uint64_t *seed, uint64_t bound) {
    uint64_t threshold = (uint64_t)(-bound) % bound, x;
    do { x = wr_random(seed); } while (x < threshold);
    return x % bound;
}
static bool bytes_effect(uint8_t *b, size_t n, const wr_instruction *s, uint64_t seed, wr_error *e, wr_progress_state *progress) {
    const double *p = s->params;
    if (!n) return true;
    if (s->effect == REVERSE) { reverse_bytes(b,n,progress,0,n/2); return true; }
    if (s->effect == SHIFT) {
        int64_t amount = (int64_t)p[0];
        size_t k = (size_t)(amount < 0 ? -amount : amount) % n;
        if (amount < 0 && k) k = n - k;
        size_t total=n/2+k/2+(n-k)/2;
        reverse_bytes(b,n,progress,0,total); reverse_bytes(b,k,progress,n/2,total);
        reverse_bytes(b+k,n-k,progress,n/2+k/2,total);
        return true;
    }
    if (s->effect == SHUFFLE) {
        size_t block = (size_t)p[0], count = n / block;
        for (size_t i = count; i > 1; --i) {
            size_t j = (size_t)random_below(&seed, i);
            for (size_t k = 0; k < block; ++k) {
                wr_progress_tick(progress,(count-i)*block+k,(count-1)*block);
                uint8_t t = b[(i - 1)*block+k]; b[(i - 1)*block+k] = b[j*block+k]; b[j*block+k] = t;
            }
        }
        return true;
    }
    if (s->effect == STUTTER) {
        size_t block = (size_t)p[0], group;
        if (ckd_mul(&group, block, (size_t)p[1])) return wr_fail(e, "stutter group overflow");
        for (size_t i = 0; i < n; ++i) {
            wr_progress_tick(progress,i,n); b[i] = b[(i / group)*group + i % block];
        }
        return true;
    }
    if (s->effect == DROPOUT || s->effect == SORT) {
        size_t block = (size_t)p[s->effect == SORT ? 0 : 1];
        for (size_t i = 0; i < n;) {
            wr_progress_tick(progress,i,n);
            size_t len = n - i < block ? n - i : block;
            if (s->effect == DROPOUT) {
                if (wr_random_unit(&seed) < p[0]) memset(b + i, (int)p[2], len);
            } else {
                size_t histogram[256] = {0}, at = i;
                for (size_t k = 0; k < len; ++k) { wr_progress_tick(progress,i+k,n); ++histogram[b[i+k]]; }
                for (unsigned k = 0; k < 256; ++k) { memset(b + at, (int)k, histogram[k]); at += histogram[k]; }
            }
            i += len;
        }
        return true;
    }
    for (size_t i = 0; i < n; ++i) {
        wr_progress_tick(progress,i,n);
        unsigned v = b[i], a = (unsigned)p[0];
        switch (s->effect) {
        case XOR: v ^= a; break;
        case AND: v &= a; break;
        case OR: v |= a; break;
        case ROTATE: v = (v << a) | (v >> ((8 - a) & 7)); break;
        case BITSWAP: {
            unsigned c = (unsigned)p[1], diff = ((v >> a) ^ (v >> c)) & 1;
            v ^= (diff << a) | (diff << c); break;
        }
        case BITROT:
            for (unsigned bit = 0; bit < 8; ++bit) if (wr_random_unit(&seed) < p[0]) v ^= 1u << bit;
            break;
        default: return wr_fail(e, "unknown byte effect");
        }
        b[i] = (uint8_t)v;
    }
    return true;
}
bool wr_run_effect(uint8_t *b, size_t length, const wr_instruction *s,
                   wr_codec codec, double rate, uint64_t seed, wr_error *e, wr_progress_state *progress) {
    const wr_effect_info *info = wr_effect_at(s->effect);
    if (!info) return wr_fail(e, "invalid effect index");
    if (info->bytewise) return bytes_effect(b, length, s, seed, e, progress);
    size_t width = wr_codec_width(codec), n = length / width;
    const double *p = s->params;
    if (!n) return true;
    if ((s->effect == NOTCH && p[0] >= rate/2) || (s->effect == SHELF && p[1] >= rate/2))
        return wr_fail(e, "%s: frequency must be below Nyquist (%g Hz at rate %g)", info->name, rate/2, rate);
    switch (s->effect) {
    case REVERB: return wr_reverb(b,n,codec,rate,p,e,progress);
    case DELAY: return wr_delay(b,n,codec,rate,p,e,progress);
    case PITCH: return wr_pitch(b,n,codec,rate,p,e,progress);
    case CHORUS: case FLANGER: return wr_moddelay(b,n,codec,rate,p,s->effect==CHORUS,e,progress);
    default: break;
    }
    double *delay = nullptr, peak = 0, z[12] = {0}, feedback = 0;
    double prev = 0, low = 0, held = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double b0=1, b1=0, b2=0, a1=0, a2=0, gain=1, attack=0, release=0, reduction=0;
    size_t lookahead=0, *peaks=nullptr, peak_capacity=0, peak_head=0, peak_count=0, scanned=0;
    if (s->effect == AMPLIFY) {
        gain=pow(10,p[0]/20);
        if (p[1]==0) for (size_t i=0;i<n;++i)
            if (fabs(wr_decode(b+i*width,codec)*gain)>1)
                return wr_fail(e,"amplify: gain would clip; reduce db or set clipping=1");
    }
    if (s->effect == COMPRESSOR) {
        attack=p[3]!=0 ? exp(-1000/(rate*p[3])) : 0;
        release=p[4]!=0 ? exp(-1000/(rate*p[4])) : 0;
        gain=pow(10,p[5]/20);
        lookahead=(size_t)round(p[6]*rate/1000);
        if (lookahead) {
            peak_capacity=lookahead<n ? lookahead+1 : n;
            peaks=calloc(peak_capacity,sizeof(*peaks));
            if (!peaks) return wr_fail(e,"cannot allocate compressor lookahead");
        }
    }
    if (s->effect == NOTCH) {
        double omega=2*WR_PI*p[0]/rate, alpha=sin(omega)/(2*p[1]), a0=1+alpha;
        b0=b2=1/a0; b1=a1=-2*cos(omega)/a0; a2=(1-alpha)/a0;
    }
    if (s->effect == SHELF) {
        /* First-order analog shelves, bilinear transformed at the half-gain frequency. */
        double a=pow(10,p[2]/40), t=tan(WR_PI*p[1]/rate);
        double den=p[0]!=0 ? 1/a+t : 1+t/a;
        b0=(p[0]!=0 ? a+t : 1+t*a)/den;
        b1=(p[0]!=0 ? t-a : t*a-1)/den;
        a1=(p[0]!=0 ? t-1/a : t/a-1)/den;
    }
    size_t delay_n = 0;
    if (s->effect == ECHO) {
        delay_n = (size_t)fmax(1, round(p[0] * rate / 1000));
        if (delay_n < n) {
            delay = calloc(delay_n, sizeof(*delay));
            if (!delay) return wr_fail(e, "cannot allocate echo delay");
        }
    }
    if (s->effect == NORMALIZE) {
        for (size_t i = 0; i < n; ++i) peak = fmax(peak, fabs(wr_decode(b + i * width, codec)));
    }
    for (size_t i = 0; i < n; ++i) {
        wr_progress_tick(progress,i,n);
        uint8_t *at = b + i * width;
        double x = wr_decode(at, codec), y = x, phase = (double)i / rate;
        switch (s->effect) {
        case GAIN: y = x * p[0]; break;
        case AMPLIFY: y=x*gain; break;
        case COMPRESSOR: {
            /* Rolling maximum through the lookahead window: anticipate peaks and
             * retain them until their own sample, without shifting the output. */
            double detector=fabs(x);
            if (peaks) {
                while (peak_count && peaks[peak_head]<i) { peak_head=(peak_head+1)%peak_capacity; --peak_count; }
                while (scanned<n && scanned-i<=lookahead) {
                    double value=fabs(wr_decode(b+scanned*width,codec));
                    while (peak_count && fabs(wr_decode(b+peaks[(peak_head+peak_count-1)%peak_capacity]*width,codec))<=value) --peak_count;
                    peaks[(peak_head+peak_count)%peak_capacity]=scanned++; ++peak_count;
                }
                detector=fabs(wr_decode(b+peaks[peak_head]*width,codec));
            }
            double over=20*log10(fmax(detector,1e-15))-p[0], target=0;
            if (p[2]!=0 && fabs(over)<p[2]/2) target=(1-1/p[1])*pow(over+p[2]/2,2)/(2*p[2]);
            else if (over>0) target=(1-1/p[1])*over;
            double smoothing=target>reduction ? attack : release;
            reduction=smoothing*reduction+(1-smoothing)*target;
            y=blend(x,x*gain*pow(10,-reduction/20),p[7]); break;
        }
        case NOTCH: case SHELF: {
            if ((s->effect==SHELF && p[2]==0) || p[s->effect==NOTCH ? 2 : 3]==0) break;
            double wet=b0*x+b1*x1+b2*x2-a1*y1-a2*y2;
            x2=x1; x1=x; y2=y1; y1=wet;
            y=blend(x,wet,p[s->effect==NOTCH ? 2 : 3]); break;
        }
        case BIAS: y = x + p[0]; break;
        case INVERT: y = -x; break;
        case ECHO: {
            double old = delay ? delay[i % delay_n] : 0;
            if (delay) delay[i % delay_n] = wr_clamp(x + old * p[1], -16, 16);
            y = x + old * p[2]; break;
        }
        case DISTORT: y = blend(x, tanh(x * p[0]) / tanh(p[0]), p[1]); break;
        case CLIP: y = blend(x, wr_clamp(x, -p[0], p[0]), p[1]); break;
        case FOLD: {
            double q = fmod(x * p[0] + 1, 4); if (q < 0) q += 4;
            y = blend(x, 1 - fabs(q - 2), p[1]); break;
        }
        case CHEBYSHEV: {
            double a = 1, c = x;
            for (int k = 2; k <= (int)p[0]; ++k) { double t = 2*x*c - a; a = c; c = t; }
            y = blend(x, c, p[1]); break;
        }
        case PHASER: {
            double sweep = (sin(2*WR_PI*p[0]*phase) + 1) * 0.5;
            double frequency = fmin(rate * 0.45, 100 + 5000*p[1]*sweep);
            double t = tan(WR_PI*frequency/rate), a = (t - 1)/(t + 1);
            double wet = x + feedback*p[2];
            for (int k = 0; k < (int)p[3]; ++k) {
                double out = a*wet + z[k]; z[k] = wet - a*out; wet = out;
            }
            feedback = wr_clamp(wet, -16, 16); y = blend(x, wet, p[4]); break;
        }
        case WAH: {
            double lfo = (sin(2*WR_PI*p[0]*phase) + 1)*0.5;
            double f = fmin(rate*0.45, p[1]*pow(p[2]/p[1], lfo));
            double omega = 2*WR_PI*f/rate, alpha = sin(omega)/(2*p[3]), a0 = 1 + alpha;
            double wet = (alpha*x - alpha*x2 + 2*cos(omega)*y1 - (1-alpha)*y2)/a0;
            x2 = x1; x1 = x; y2 = y1; y1 = wr_clamp(wet, -16, 16);
            y = blend(x, wet, p[4]); break;
        }
        case LOWPASS: case HIGHPASS: {
            double a = exp(-2*WR_PI*fmin(p[0], rate*0.45)/rate);
            if (s->effect == LOWPASS) low = (1-a)*x + a*low;
            else { low = a*(low + x - prev); prev = x; }
            y = blend(x, low, p[1]); break;
        }
        case TREMOLO: y = x*(1-p[1] + p[1]*(sin(2*WR_PI*p[0]*phase)+1)*0.5); break;
        case RINGMOD: y = blend(x, x*sin(2*WR_PI*p[0]*phase), p[1]); break;
        case BITCRUSH:
            if (i % (size_t)p[1] == 0) { double levels = pow(2, p[0]-1); held = round(x*levels)/levels; }
            y = blend(x, held, p[2]); break;
        case GATE: if (fabs(x) < p[0]) y = 0; break;
        case NORMALIZE: if (peak!=0) y = x*p[0]/peak; break;
        case NOISE: y = x + (wr_random_unit(&seed)*2 - 1)*p[0]; break;
        default: free(peaks); free(delay); return wr_fail(e, "unknown sample effect");
        }
        /* Preserve exact bytes for identity operations, including the two mu-law zeros. */
        if (y != x) wr_encode(at, codec, y);
    }
    free(delay);
    free(peaks);
    return true;
}
