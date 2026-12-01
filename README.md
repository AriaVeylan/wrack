# wrack

Edit .bmp images as audio to make glitch art! Works best with image supporting terminals like `kitty`.

Quick way to start with the Vim-like TUI: `./wrack tui image.bmp`

`wrack` is a C23 databending workbench: a Unix command-line tool, an ncurses
editor, and a reusable `libwrack`. Treat bitmap bytes as raw µ-law, A-law, or
PCM samples, run effects over them, and put the resulting bytes back in the
same file structure. Or skip the sample interpretation and bend the bits,
blocks, and byte order directly.

MIT licensed.

**Public testing: 0.1.0-rc.1.** This release candidate is for trying the CLI,
recipes, and terminal editor ahead of the stable 0.1.0 source release. Please
report reproducible problems through the repository's Issues tab; include
`wrack --version`, your OS/compiler and terminal, and the command, recipe, or
key sequence. See [the changelog](CHANGELOG.md) for scope and current limits.
Distribution packages are planned after the stable source release.

## Download and build

Download and extract a source release, or clone the repository and enter its
directory. Linux is the tested platform. You need a C23 compiler with
`<stdbit.h>` and `<stdckdint.h>`, POSIX libc, GNU make, and ncursesw development
files. `pkg-config` locates ncursesw. Perl 5.36+ runs the tests and helper tools;
these use `Compress::Zlib`, `Archive::Tar`, and `IO::Compress::Gzip`.
The terminal tests use util-linux `script` and skip when it is unavailable.

For example, on Ubuntu 24.04:

```sh
sudo apt-get install gcc-14 make pkg-config libncurses-dev perl libio-compress-perl
make CC=gcc-14 -j
```

With a suitable default compiler:

```sh
make -j
make test
make demo
build/wrack tui build/demo.bmp
```

GCC 16 and Clang 23 are tested locally; CI is configured for GCC 14 and Clang 18.
The build selects `-std=c23`, or its earlier spelling `-std=c2x`.
C23 checked arithmetic protects file offsets and sizes; bit-width operations
are used in the G.711 companders. The library itself has no curses dependency.

```sh
make BUILD=build/cli TUI=0       # CLI and library, without ncurses
make sanitize                  # Clang AddressSanitizer + UndefinedBehaviorSanitizer
```

User-supplied `CPPFLAGS`, `CFLAGS`, `LDFLAGS`, and `LDLIBS` are supported; required
project include paths and libraries are retained. Changes to compiler, flags,
and TUI configuration trigger a rebuild. Use separate
`BUILD` directories for simultaneous configurations. Build products are
`build/wrack`, `build/libwrack.a`, and `build/libwrack.so`. Installation is optional;
all examples work in place.

## Install and get help

```sh
make PREFIX="$HOME/.local" install
export PATH="$HOME/.local/bin:$PATH"
wrack --help                       # interactive reference in a terminal
wrack --help-text                  # plain text, also safe in pipes
man -M "$HOME/.local/share/man" wrack
```

`wrack help` and `wrack -h` also open the interactive reference, without needing
an input image. When redirected or built with `TUI=0`, they print text instead.
Inside the editor, `?` opens the same reference. `man -l docs/wrack.1` reads the
manual before installation.

For a system installation, build first and then run `sudo make install` (default
prefix `/usr/local`). The install includes the executable, libraries, header,
recipes, documentation, and `man` page. `PREFIX`, `MANDIR`, and `DOCDIR` are
overridable; `DESTDIR` supports package staging. Run `make uninstall` with the
same path settings to remove installed files. For a user installation:

```sh
make PREFIX="$HOME/.local" uninstall
```

## Bend something

```sh
# Quick starting presets: echo, acid, ghost, crunch, shred, bitrot.
build/wrack --preset ghost original.bmp -o ghost.bmp

# Audacity-style raw interpretation: codec, sample rate, effects, bytes back out.
build/wrack --codec ulaw --rate 44100 \
  -e 'echo delay=12 feedback=0.55 mix=0.65' \
  -e 'chebyshev order=7 mix=0.45' original.bmp -o bent.bmp

# A different law changes the mapping from byte patterns to amplitude.
build/wrack --codec alaw -e 'wah rate=3 low=120 high=6000 q=3' \
  original.bmp -o wah.bmp

# Clean binary pipes; diagnostics go to stderr.
cat original.bmp | build/wrack -q -r recipes/ghost.wrack - > bent.bmp

# Consistent recipes over a shell-expanded batch.
build/wrack -r recipes/scanlines.wrack --out-dir output images/*.bmp

# Inspect the exact writable interval before experimenting.
build/wrack inspect original.bmp
build/wrack --dry-run --preset acid original.bmp

# Save a timed region, process it, and repeat with the same captured settings.
build/wrack --buffer '1 10ms:100ms' --use 1 -e phaser --repeat 3 \
  --progress original.bmp -o repeated.bmp
```

Recipe-building options execute in command-line order. For example, a `--codec`
after an `-e` changes subsequent effects. A preset appends its own instructions;
sample presets explicitly set their codec. `--seed` defaults to `1`. Outputs
are deterministic for the same input, recipe, build, and platform; floating-point
DSP can differ slightly across architectures or math libraries.

Named output files are published atomically and never replaced unless you use
`--force`. The input is not modified unless you explicitly choose it as the
output and allow replacement. Shell redirection is controlled by your shell:
**never redirect stdout into the input file**. New named files have private
`0600` permissions. A batch uses `name.wracked.ext`, continues after individual
input failures, and returns nonzero if any file fails. Each file is atomic;
the whole batch is not a transaction.

`--progress` reports per-effect progress on stderr. It works with pipes and with
`--quiet`, which suppresses only the final processing summary. Recipe destinations
must differ from every input and image output, including with `--force`.

## Keep the structure; bend the contents

Automatic detection is based on the bytes, not filename extensions:

- **BMP:** uncompressed RGB and bitfields, 1/4/8/16/24/32-bit depths, bottom-up
  and top-down images. The file header, DIB header, palette, masks, and trailing
  metadata stay untouched. Row padding is part of the writable pixel region.
- **WAV:** RIFF/WAVE with one `data` chunk. `fmt`, other chunks, and the data
  chunk's pad byte stay untouched. The recipe's codec is an intentional raw
  interpretation; it is not inferred from WAV metadata.
- **PGM/PPM:** binary P5/P6, including 16-bit samples. Only the first image's
  raster is writable. Choose `s16be` explicitly to interpret two-byte samples.

Unknown, compressed, ambiguous, and malformed formats are refused in automatic
mode. Preserving a header alone cannot make arbitrary corruption of compressed
PNG/JPEG data valid. These remain available as deliberate raw experiments:

```sh
build/wrack --offset 128 -e 'xor mask=0x55' mystery.bin -o changed.bin
build/wrack --unsafe --seed 71 -e 'bitrot probability=0.002' file.bin -o chaos.bin
```

`--offset N` protects exactly the first N bytes and exposes everything after
them. `--unsafe` exposes the entire file. A recipe cannot change either guard.
Every effect preserves file length. Header protection preserves structure bytes,
not semantic validity of arbitrary formats, palette indices, or sample values.

## Recipes

A `.wrack` file is plain text, one instruction per line, with `#` comments.
It is a bounded processing language, with no shell execution, includes, or
filesystem operations. Read [the recipe reference](docs/recipes.md) for details.

```text
# Interference in the middle; torn blocks near the bottom.
seed 42
codec ulaw
rate 44100
range 10%:75%
echo delay=8 feedback=0.6 mix=0.7
phaser rate=2 depth=0.9 stages=6 feedback=0.5 mix=0.6
range 75%:100%
shuffle block=192
stutter block=48 repeats=3
range all
off bitrot probability=0.01
```

Ranges accept bytes, percentages, samples (`smpl`), milliseconds (`ms`), and
seconds (`s`), relative to the writable data region. Their end is exclusive.
Time and sample units use the codec and rate in effect at the range declaration.
Percentages adapt to different file sizes; out-of-bounds byte ranges fail.
They describe serialized file data, not image-space
rectangles. BMP rows commonly run bottom to top. The TUI shows both data-relative
and absolute file offsets, and binds each applied effect to its selected region.

Save a command-line session as a reusable recipe:

```sh
build/wrack --preset acid --range 25%:65% -e 'rotate bits=2' \
  --save-recipe my-style.wrack original.bmp -o acid.bmp
```

## Effects

`build/wrack effects` lists every parameter, default, and accepted range.

```sh
build/wrack --list-effects
build/wrack --effect-help echo   # also: build/wrack effects echo
build/wrack --list-codecs
build/wrack --list-presets
```

- Sample processing: gain, bias, invert, echo, distort, clip, fold, Chebyshev,
  phaser, wah, lowpass, highpass, tremolo, ringmod, bitcrush, gate, normalize,
  noise, reverb, delay, amplify, compressor, pitch, notch, shelf, chorus,
  and flanger.
- Byte processing: reverse, XOR, AND, OR, bit rotation, bit swapping, bitrot,
  block shuffle, stutter, dropout, block sort, and circular displacement.

These are original DSP implementations inspired by the raw-import workflow.
They do not load Audacity plugins or promise the same numerical output as a
particular Audacity effect. µ-law and A-law use G.711 codewords, rather than
approximate logarithmic curves. `ulaw` is the default. PCM alternatives are
`u8`, `s8`, `s16le`, and `s16be`.

The added effects follow Audacity-style controls: decibel amplification and
compression, room reverb, finite pitch-shifted echoes, duration-preserving
Change Pitch (`pitch`), and notch/shelf filtering. Chorus and flanger add moving
delay textures. The [effect guide](docs/effects.md) explains units, algorithms,
Audacity differences, and recipes. All 39 effects are available in the TUI
browser, CLI, recipes, and the `?` Effects section, with their parameters and
bounds. The same engine processes all three interfaces. Selection buffers,
per-effect settings, bypass, seeds, and repeated processing survive recipe replay;
view settings and undo history belong to the editor.

```sh
build/wrack --codec ulaw -e 'reverb room=85 wet=-3 dry=-6' in.bmp -o hall.bmp
build/wrack -e 'delay time=16 echoes=8 level=-4 type=1 pitch=0.3' in.bmp -o bounce.bmp
build/wrack -e 'pitch semitones=-7 window=40' in.bmp -o down.bmp
build/wrack -e 'shelf type=1 frequency=2000 gain=9' in.bmp -o shelf.bmp
```

The sample rate determines delay and modulation scale, even for an image.
For a 512-pixel-wide, 24-bit BMP, one row is 1536 bytes: in an 8-bit codec at
44100 Hz, a 34.83 ms echo is approximately a one-row displacement. Shorter
delays make fine interference; longer ones drag distant regions together.

Effects act on one serialized stream. They do not separate RGB components,
image rows, or audio channels. State resets at each effect's selected range.
You can apply multiple ranges by appending new `range` directives and effects.

## Terminal workbench

```sh
build/wrack tui original.bmp -r recipes/ghost.wrack -o session.bmp
```

Use a terminal at least 80 columns by 24 rows. The modal workbench shows a data
waveform, byte/time ruler, hex excerpt, effect chain, and numbered region buffers.
Green is data, cyan is selection, yellow marks buffers, magenta marks navigation,
and red identifies protected bytes or errors. The current mode is always visible.

Start in **Normal** mode: move with `h/l`, press `v` for **Visual** selection,
then move to extend the region. Enter accepts it; Esc cancels. `e` opens the
effect browser: `/` filters, `j/k` browses, and Enter opens a parameter form.
Adjust with `h/l`, enter exact values with `i`, then Enter applies to the selected
region. Effects render automatically. `r` immediately reverses the selection;
`a` accepts a typed effect such as `echo delay=12 mix=0.6`.

`:repeat` appends another application of the last enabled effect in the chain,
keeping its parameters, region, codec, rate, and seed. Each repeat is saved in
the recipe and has its own undo step: applying an effect and repeating it three
times takes four undos to remove. `:render` refreshes the existing chain without
adding an edit.

Before rendering, the status line shows a processing notice. While the chain
runs it shows the current effect, its position in the chain, a per-effect
percentage, elapsed time, and an activity spinner. The preview stays in place
until the result is ready.

`y1` saves the selected range to buffer 1; `'1` recalls it. Slots 1–9 are available
and persist in saved recipes. Buffers hold regions, not detached copies of bytes.
Target one directly with `:apply @1 reverse`. Existing effects keep their own
captured ranges when a buffer is redefined.

Press `:` for commands, with history, completion, and cursor editing:

```text
:select 10%:40%
:select 250ms:1s
:goto 100ms
:duration 250ms
:store 2
:apply @2 chebyshev order=7 mix=0.5
:repeat
:codec alaw
:rate 44100
:effects
:write result.bmp
:save style.wrack
:read style.wrack
```

Durations use the current codec width and sample rate. Time selections convert
to complete samples; percentage selections remain portable percentages in the
recipe. `D` prompts for a duration from the cursor.

Tab focuses the **Chain**, then **Buffers**, then the waveform. In Chain mode,
`j/k` selects an effect, `e` edits its parameters, `t` bypasses, `d` deletes,
and `J/K` changes its order. Its region, codec, rate, and seed move with it.
`u` / Ctrl-R undo / redo up to 24 edits, including changes to buffers.

`^` jumps to the data start; `$` jumps to its end. `+` or `=` zooms into a smaller
byte span so each waveform column covers fewer bytes, allowing finer selections
with `h/l` or arrows. `-` zooms out for an overview. `H/L` always moves one byte;
`z` fits the selection and `Z` fits all data. `o` compares the original and result.
`:write!` and `:save!` explicitly replace files; `:q!` discards unsaved
recipe edits. `?` opens a complete, three-column command reference: `1`–`5`
chooses Keys, Modes, Commands, Effects, or Shell; Tab focuses a column and `j/k`
scrolls it. See [the TUI guide](docs/tui.md) for all bindings and commands.

Write images with `:w`/`:write`, save recipes with `:s`/`:save`, and quit with
`:q` from the command prompt. In help and other panels, `q` closes the screen
or returns to the previous mode.

`:x` **writes the processed image and saves the recipe, then quits**. `:write`
writes only the image; `:save` saves only the recipe; both leave the editor open.
`:x` uses the current output and recipe paths (default recipe: `session.wrack`,
or the path supplied with `--save-recipe` at startup)
and stays open if either save
fails. `:x!` permits replacing existing files; unchanged files already saved in
the current session are skipped.

Ctrl-C acts like Esc throughout the TUI, cancelling the current action without
exiting or losing your work. A brief hint points to `:q` to quit or `:x` to save
both outputs and quit.

The lower right panel shows an image overview with cyan selection and yellow
through red heat for overlapping enabled effect targets. BMP and binary PGM/PPM
use their actual pixel layout; other files show a labeled byte map. Kitty-compatible
terminals and iTerm2 display the processed image directly, with a shaded text
fallback elsewhere. `p` / `P` / `:preview` expands it. `O` or `:overlay` toggles
annotations. `O` works in Normal, Visual, Chain, and Buffers, preserving the
current selection and mode.
`:overlay off` shows a clean image and `:overlay on` restores the previous overlay
settings. Effects, bypass, undo, and redo update the preview automatically.
Native images stay visible during movement and refresh after 200 ms of idle time.
`:preview immediate` enables updates on every change; `:preview deferred` restores
the default delay. `WRACK_PREVIEW_REFRESH` sets the startup preference.
Use `:preview text|kitty|iterm|auto|off` or `WRACK_PREVIEW` to choose the backend.
Multiplexers default to text. See [preview details](docs/tui.md#image-overview-and-live-preview).

Header protection remains a startup option: use `--unsafe` or `--offset` when
you intentionally want to change it.

## Library and limits

See [include/wrack.h](include/wrack.h), [the embedding example](examples/embed.c),
and [the architecture notes](docs/architecture.md). Only the library handles
format bounds, recipes, codecs, and effects. The frontends handle file paths,
terminal state, output naming, and atomic publication.

Processing is buffered, including pipes, because effects need random access.
The default input cap is 512 MiB; override with `--max-bytes 1G`. The CLI needs
roughly an input buffer plus a writable-region copy, plus an echo ring buffer.
The TUI also holds a full rendered copy. There is no chunked streaming, external
plugin ABI, multithreading, undo of saved files, GUI, or compressed-image repair.
The public library ABI is provisional at version 0.1.

Tests cover companding codewords, all PCM values, effect boundaries, seeded
randomness, reference byte/echo results, recipe round-trips and failure atomicity,
malformed headers, pipes, batches, output protection, and limits. A pseudo-terminal
test edits a recipe in the TUI and verifies that CLI replay produces the exact
same output. All non-C helper code is Perl.

## Contributing and releases

Read [CONTRIBUTING.md](CONTRIBUTING.md) for development and testing,
[SECURITY.md](SECURITY.md) for reporting vulnerabilities, and
[CHANGELOG.md](CHANGELOG.md) for release notes. Bugs should include the version,
terminal, exact command or recipe, and a small synthetic reproducer when possible.

```sh
make dist          # dist/wrack-VERSION.tar.gz and SHA-256 checksum
make distcheck     # extract, build, test, install, embed, and uninstall
```

The source archive includes only files listed in `MANIFEST`. `personal/` is an
ignored workspace for private source images, variants, and sessions; `build/`
and `dist/` hold ignored generated output. Never force-add private working files.
See [the release checklist](docs/releasing.md) before publishing a version.
