# Effects: audio tools for raw bytes

`wrack effects` lists all 39 effects. `wrack effects reverb` or
`wrack --effect-help reverb` shows one effect's defaults and bounds. In the
TUI, `e` opens the searchable menu and `?` → Effects shows the same registry.
Type `:reverb room=90` to apply an effect directly to the current selection.

All sample effects decode the selected bytes using the current codec, process
one mono stream at the interpretation rate, then encode them again. Use `ulaw`
or `alaw` for the Audacity raw-import workflow. The rate does not come from the
image: `rate 44100` is the default, and it determines how many bytes a delay
or frequency pattern spans. At 44100 Hz, 10 ms is 441 samples: 441 bytes with
µ-law, 882 with `s16le`. Headers, trailers, and unselected bytes stay protected.

These are original MIT-licensed C implementations based on documented effect
behavior and standard DSP. They do not embed Audacity code or plugins. The
complex processors have their own tuning and will not produce byte-identical
Audacity output. Files never grow: delay/reverb tails end at the selection
boundary, pitch keeps the duration, and state starts afresh for each effect.
Output is clipped to the codec range after each effect, so chain order matters.

## Reverb

`reverb room=75 reverberance=50 damping=50 predelay=10 tone_low=100 tone_high=100 wet=-1 dry=-1 wetonly=0`

Creates a dense reflection tail using eight damped feedback comb filters and
four all-pass diffusers, the same family of algorithm as Audacity's Freeverb
reverb. `room`, `reverberance`, and `damping` range from 0 to 100 percent:
room scales the reflection spacing, reverberance controls decay, and damping
absorbs high frequencies in the feedback. `predelay` is 0–200 ms before
reflections begin. `tone_low`/`tone_high` are percentages; lowering either
removes more bass/treble from the wet signal. At 100 the tone filters are bypassed.

`wet` and `dry` are independent gains in dB, from -60 to +12. Set `wetonly=1`
to remove the original and keep just the reflections. Larger rooms smear data
across greater distances; smaller rooms make tighter repeated textures. There
is no stereo-width control because wrack processes a single serialized stream.
Reference: [Audacity Reverb](https://manual.audacityteam.org/man/reverb.html).

## Delay

`delay time=300 level=-6 echoes=5 type=0 pitch=0 mix=0.5`

Adds a finite number of copies of the original selection, unlike `echo`'s
feedback loop. `time` is 0–5000 **milliseconds** (Audacity's Delay dialog uses
seconds). `level` is the gain change per repeat in dB; `echoes` is 1–30.
The first repeat has `level` gain, the second twice that many dB, and so on.
`mix` scales the summed echoes before adding them to the unchanged dry signal;
0 bypasses and 1 gives the full echo levels.

`type=0` spaces repeats evenly. `type=1` bounces: each gap is 75% of the preceding
gap, starting at `time`. `type=2` reverses those gaps so repeats spread apart and
the final gap is `time`. These spacing curves are wrack's own tuning.
Fractional sample offsets use linear interpolation and zero padding at the edges.

`pitch` shifts each successive echo by -2 to +2 semitones, cumulatively. It uses
resampling, corresponding to Audacity Delay's **Pitch/Tempo** mode: raised
echoes play faster and lowered echoes slower. For a duration-preserving shift
of the whole selection, use `pitch` instead. Tails are always trimmed, like
Audacity's “Allow duration to change” set to No.
Reference: [Audacity Delay](https://manual.audacityteam.org/man/delay.html).

## Amplify

`amplify db=6 clipping=1`

Multiplies samples by `10^(db/20)`. Positive dB boosts, negative dB attenuates;
the range is -60 to +60. This complements `gain amount=...`, which takes a
linear multiplier. `clipping=1` permits saturation during encoding.
`clipping=0` rejects the operation if any amplified sample would exceed full
scale; the entire recipe is rolled back. It does not silently lower the gain.
The default boost is fixed, rather than calculated from the selection's peak;
use `normalize` when you want peak-based scaling.
Reference: [Audacity Amplify](https://manual.audacityteam.org/man/amplify.html).

## Compressor

`compressor threshold=-18 ratio=4 knee=6 attack=10 release=100 makeup=0 lookahead=0 mix=1`

Reduces levels above `threshold` dB using `ratio` (4 means 4:1).
`knee` is a transition width in dB; 0 gives a hard threshold. `attack` and
`release` are smoothing times in ms: short attack catches peaks quickly,
longer release carries the reduction into following data. `makeup` adds a
fixed dB gain after compression. `mix` blends the compressed and dry signal.

`lookahead` is 0–100 ms. A rolling peak detector examines the current sample
through that future interval, so compression can begin before a peak without
moving the data. Without lookahead, detection uses the current sample's peak.
This is a peak-based, soft-knee compressor with exponential gain smoothing,
not the legacy Audacity RMS/noise-floor compressor. It follows the newer
threshold/ratio/knee/makeup/attack/release control model; its envelope will
differ from Audacity's implementation.
Reference: [Audacity Compressor](https://manual.audacityteam.org/man/compressor.html).

## Change Pitch

`pitch semitones=7 window=50 mix=1`

Shifts pitch from -24 to +24 semitones without changing the selection duration:
+12 doubles frequency, -12 halves it. `window` requests an analysis span in
ms. The processor rounds up to a power-of-two FFT size, bounded to 256–8192
samples, and uses eightfold overlapping Hann windows. Larger windows improve
frequency resolution and smear short features; smaller windows produce more
grain. `mix` blends with the original; zero semitones preserves bytes exactly.

This is a streaming phase vocoder, not Audacity's SoundTouch/SBSMS processors.
It remaps spectral magnitudes and phase progression, discards bins shifted
outside the supported frequency band, and zero-pads selection boundaries.
Extreme shifts and short regions can sound or look rough; that is often useful
for bending. Frequencies shifted above Nyquist cannot be retained.
Reference: [Audacity Change Pitch](https://manual.audacityteam.org/man/change_pitch.html).

## Notch Filter

`notch frequency=60 q=1 mix=1`

Removes a band centered on `frequency` Hz. Higher `q` makes it narrower; lower
`q` broadens it. A second-order notch follows the standard bilinear-transform
biquad equations. `mix` allows partial removal. The frequency must be strictly
below half the interpretation rate, otherwise processing fails transactionally.
Try frequencies related to the row width to disturb recurring image patterns.
References: [Audacity Notch Filter](https://manual.audacityteam.org/man/notch_filter.html),
[W3C Audio EQ Cookbook](https://www.w3.org/TR/audio-eq-cookbook/).

## Shelf Filter

`shelf type=0 frequency=1000 gain=-6 mix=1`

`type=0` boosts or cuts the low-frequency end; `type=1` acts on the high end.
`gain` is -72 to +72 dB, and `frequency` Hz is the half-gain midpoint, below
half the interpretation rate. A first-order shelf gives the 6 dB/octave slope
described by Audacity. Its response levels off at both ends. Zero gain preserves
bytes exactly. Boost low frequencies to emphasize broad structures, or high
frequencies for edges and fine grain. `mix` blends with the original.
Reference: [Audacity Shelf Filter](https://manual.audacityteam.org/man/shelf_filter.html).

## Chorus and flanger

`chorus delay=25 depth=5 rate=0.8 feedback=0 mix=0.5 voices=3`

`flanger delay=2 depth=2 rate=0.3 feedback=0.6 mix=0.5`

Both sweep fractional delay taps with a sine wave. `delay` is the base delay in
ms, `depth` its excursion in ms, and `rate` the sweep frequency in Hz. Taps are
at least one sample behind the current input. `feedback` recirculates the wet
signal, including negative values; feedback storage is limited to ±16 before
encoding to keep runaway patterns bounded. `mix` is a linear dry/wet blend.

Chorus averages 1–8 voices with evenly spaced modulation phases, making layered
offset copies. Flanger uses one short tap and stronger feedback to create swept
comb interference. Try very slow rates for broad bands, or faster rates for
oscillating ripples. These are additional modulation tools, with wrack-specific
controls rather than a claim of compatibility with a particular plugin.

## Try it

```text
# Diffuse echoes with a rising pitch on each bounce.
codec ulaw
rate 44100
range 10%:90%
amplify db=-6
delay time=24 echoes=7 level=-4 type=1 pitch=0.5 mix=0.7
reverb room=85 reverberance=70 damping=35 wet=-4 dry=0
```

```text
# Narrow interference and a dense, shifted texture.
codec alaw
range 20%:80%
notch frequency=1200 q=8
shelf type=1 frequency=3000 gain=6 mix=0.7
pitch semitones=-5 window=30 mix=0.65
compressor threshold=-24 ratio=6 attack=2 release=60 makeup=6
flanger delay=1 depth=0.8 rate=1.2 feedback=-0.5 mix=0.6
```

Ready-to-run variants are in `recipes/room.wrack` and `recipes/spiral.wrack`.
