# Recipe reference

Version 1 recipes are UTF-8-compatible ASCII instructions, evaluated top to
bottom. Names are case-sensitive. Blank lines and `#` comments are ignored.
Each line may contain at most 511 bytes; a recipe may contain at most 4096
instructions and at most 4096 enabled effect applications after expanding
repeats. Unix and CRLF line endings are accepted. NUL bytes are rejected.

## State

The initial state is `codec ulaw`, `rate 44100`, `seed 1`, `range all`.
Directives change the state for subsequent effects:

```text
codec ulaw
rate 44100
seed 42
range 0:4096
range 20%:80%
range all
```

Codecs: `ulaw`, `alaw`, `u8`, `s8`, `s16le`, `s16be`.
Rate: a finite number from 1 to 768000 samples per second.
Seed: an unsigned 64-bit integer, decimal or C-style `0x` hex / `0` octal.
Effect numeric parameters accept decimal numbers and hex literals such as
`mask=0xff`. Booleans, strings, NaN, and infinity are not parameter values.

Range endpoints accept nonnegative integer bytes (bare or `b`), percentages
from 0 through 100, integer samples (`smpl`), milliseconds (`ms`), or seconds
(`s`). You may mix units, but the resolved start must not exceed the end.
Byte offsets are relative to the document's protected data start, and the end
is exclusive. Percentage endpoints round down to byte boundaries. Zero-width
selections do nothing. Out-of-bounds byte ranges fail instead of being clipped.

Time and sample endpoints use the codec width and sample rate at the `range`
or `buffer` declaration. Times round down to whole samples. Those positions are
captured as bytes; changing codec or rate later does not move the region.
For example, `codec s16le`, `rate 1000`, then `range 10ms:20ms` selects bytes
20 through 39. Percentages remain relative to each input's data size.

Two-byte sample effects align inward to complete samples relative to the data
region. They leave partial samples unchanged. Byte effects use the exact range.
The final incomplete sample of a file is never encoded by a sample effect.

An enabled effect gets a deterministic random stream from the current seed
and the number of preceding enabled effects since that seed directive. Inserting
or reordering effects can therefore change later random patterns. Repeating a
`seed` directive resets that counter. Disabled effects do not advance it.

## Effects and bypass

```text
echo delay=12 feedback=0.55 mix=0.65
chebyshev order=7 mix=0.5
xor mask=0x55
off shuffle block=192
```

All effect arguments are named `key=value`. Omitted arguments use the defaults
shown by `wrack effects`. Unknown names, duplicate arguments, nonfinite values,
and values outside the declared range are errors. Prefix any instruction with
`off` to bypass it, including a state directive. The TUI preserves bypassed
effects. It imports the effective state of directives and exports explicit
per-effect contexts, so bypassed state directives, comments, and original
whitespace are not retained by TUI export.

Sample output is clipped to [-1, 1] and quantized into the chosen codec. Internal
filter and delay states are independent of previously encoded output. An effect
whose output sample equals its input preserves the original bytes, including
the two µ-law zero codewords.

`echo` uses a delay rounded to the nearest sample, minimum one sample. The
output is dry input plus `mix` times the delayed signal; the delay feeds itself
with `feedback`. It can clip. The file is never extended to contain an echo
tail. `delay` similarly adds `mix` times its finite echoes to the original;
`level` sets the per-repeat gain in dB. `mix=0` is an identity operation.
Other effects with a `mix` argument use a linear dry/wet blend. `reverb` instead
has independent `wet` and `dry` dB gains and a `wetonly=1` switch.

See the [effect guide](effects.md) for reverb, delay, amplify, compressor,
pitch, notch, shelf, chorus, and flanger. Times are milliseconds unless stated
otherwise, and frequencies are Hz at the current interpretation rate. Notch
and shelf frequencies must be strictly below half that rate. An invalid filter
frequency or a rejected `amplify clipping=0` operation rolls back the whole
recipe, including preceding effects. Every tail stays inside its selected region.

`reverse` reverses bytes, even in a two-byte codec. `shift` rotates bytes with
positive values moving right. `shuffle` permutes complete blocks and retains
any incomplete tail. `stutter` divides the range into groups of `block*repeats`
bytes and copies each group's first block into its later blocks. `dropout` makes
one random decision per block, including a final partial block. `sort` sorts
each complete or partial block ascending. `bitrot` makes one independent random
decision per bit.

## Composition

Numbered region buffers are available to both the CLI and the TUI:

```text
buffer 1 10%:40%
buffer 2 4096:8192
use 1
reverse
use 2
echo delay=12 mix=0.6
```

Slots are 1–9. `buffer N START:END` stores a region without changing the current
range. `use N` selects that region for subsequent effects. Referring to an empty
buffer is an error. Definitions can be replaced later in the recipe; already
processed effects remain unchanged. Buffers cannot include protected bytes.
They save positions, not copied data. Percentage buffers adapt to each input.

The CLI accepts `--buffer 'N START:END'` and `--use N` in command-line order.
TUI `:select` and `:duration` use the same position units. TUI exports contain explicit
per-effect seeds and ranges, so reordered effects retain their target and random
pattern. Saved buffer declarations restore the numbered slots when reopened.

Use multiple recipe files or effect options to compose a chain:

```sh
build/wrack -r base.wrack -e 'range 50%:100%' -r finish.wrack in.bmp -o out.bmp
```

State crosses recipe-file boundaries. Each new input file starts from the same
initial state, then runs the entire combined program. Recipes cannot name input
or output paths, change header protection, resize files, or invoke external code.

`repeat [N]` applies the last enabled effect again, once by default or N times
(1–4096). It keeps that effect's parameters, resolved range, codec, rate, and
effective random seed, even if settings have changed since. It does not change
the current selection/settings or advance the seed counter for later effects.
Repeats before any enabled effect are errors; bypassed instructions are skipped.

```text
codec ulaw
range 10ms:100ms
phaser rate=2 depth=0.8
repeat 3
```

The CLI equivalent is `--repeat 3`. The TUI imports each repetition as an
independently editable action and exports explicit contexts, so changing one
action never silently changes another. Exporting a very long compact recipe
can exceed the instruction limit; such an edit is refused without losing the
previous state. Empty recipes and recipes containing only bypassed effects
are valid identity operations.

For parameter sweeps or procedural recipe generation, use Perl and invoke
`wrack` with an argument list. Keep outputs distinct and seeds explicit.
