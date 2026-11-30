# Architecture

`include/wrack.h` is the frontend-neutral public API. It uses C23 types and
expects a C23 consumer. `src/format.c`, `codec.c`, `effects.c`, `dsp.c`, `position.c`, and `recipe.c`
build into both static and shared `libwrack` libraries. Link with `-lm`.
`src/io.c`, `main.c`, `workbench.c`, `preview.c`, `terminal_image.c`, and `tui.c` form the application. Only
`tui.c` uses curses; `workbench.c` is a separately tested editor model.

The library accepts caller-owned byte buffers. `wr_document_init` establishes
one writable half-open interval and identifies the format. It does not decode,
rescale, or reinterpret image geometry. Safety mode belongs to the caller and
is never stored in recipes. Format sizes use checked integer arithmetic before
offset calculations. Unsupported structures fail closed in automatic mode.

`wr_program_add` parses one statement; `wr_program_read` appends a stream
transactionally. A failed parse leaves the existing program intact. The
instruction array holds parsed parameters, source text for editing/export, and
an enabled flag. Frontends may reorder, remove, or toggle instructions. To
change parameters, replace an instruction by parsing new source text so its
serialized form stays consistent. Initialize programs to zero before use or
call `wr_program_init`; release them with `wr_program_free`.

`position.c` parses the shared byte, percentage, sample, and time syntax.
`wr_position.unit` distinguishes these units. Range and buffer declarations
capture time/sample values into bytes using the current codec/rate; percentages
remain relative until resolution against an input. `WR_REPEAT` retains the last
enabled effect's resolved region and effective seed independently of subsequent
state directives. Instructions and expanded effect applications each have a
4096-entry limit.

`wr_apply` copies only the writable interval, resolves state and ranges, and
executes effects in order. An error discards the copy. Success commits the
copy and reports how many bytes changed. The caller's header and trailer are
never included in the work buffer. No effect resizes it. Most DSP runs sample by
sample with bounded delay/filter state. Pitch uses a streaming phase vocoder
with bounded FFT and overlap-add windows; it retains original input overlap
before encoding output in place. Finite delay keeps one extra byte copy of its
selected region so pitch-shifted taps can read the original samples. It does
not allocate a floating-point array proportional to the image. Byte block effects run
in place. Random state is local SplitMix64, not global `rand()`.

`effects.c` owns the registry shared by recipe validation, CLI discovery, TUI
forms, completion, and help. New processors live in `dsp.c`; they require only
libm and do not load third-party plugins. `WR_MAX_PARAMS` is 10, accommodating
the nine reverb controls. Consumers must rebuild when public structures change.

Independent documents/programs can be processed concurrently by a host; there
is no global mutable engine state. The host must not mutate a shared program
or buffer during an apply call. No shell commands run.

`wr_apply_with_progress` adds an optional synchronous observer; `wr_apply`
retains its existing signature and behavior. Notifications contain the current
enabled effect's name, one-based position, total enabled effects, and a fraction
from zero to one for that effect. Repeated applications count separately;
bypassed effects are excluded. Processing
loops report in bounded chunks, including the pitch FFT loop. Observers must
not modify the document or program; the caller's bytes remain unchanged during
all notifications until the complete recipe commits. Effect completion does
not guarantee that a later effect will succeed. Notifications are not time
estimates and don't change codec, seed, selection, or transaction semantics.

The TUI imports recipe state into scoped actions: every effect captures a range,
codec, rate, and effective random seed. Reordering an action moves that entire
scope. Export writes ordinary library instructions with explicit ranges and
seeds, plus numbered buffer declarations and the final editing context. This
preserves the imported program's output, including seeded effects, while keeping
each action independently editable. Disabled effects remain editable; disabled
state directives are ignored during import. Comments and directive ordering are
not preserved. The normal recipe instruction limit still applies to export.
Repeat instructions expand to individual actions during import.

The TUI keeps an immutable original and a rendered buffer. Effects automatically
render the whole program from the original. A prospective model is exported and
rendered before it becomes the active state, so failed edits leave the previous
preview intact. Region buffers save bounds, not detached sample data. Redefining
a buffer does not change any existing action. Undo/redo snapshots the editor
model, including its buffers and processing context, up to 24 states each.
`:repeat` copies the last enabled action to the end of the chain, preserving its
parameters, region, codec, rate, and seed without changing the next-edit context.
It follows the same render-and-commit path as a new effect, so each repeat has
its own undo step, clears redo, and survives recipe export/replay. `:render`
only refreshes the current model. Both `p` and `P` toggle preview size.

Once curses is active, every render paints a processing notice before export,
allocation, or DSP. Its progress observer refreshes only the status row at
most every 100 ms, with immediate updates at effect boundaries. A forced flush
disables curses' typeahead optimization for that update so queued keystrokes
cannot suppress the notice. Native image placements are left untouched until
the next complete result. `O` in Normal, Visual, Chain, and Buffers shares the
`:overlay` handler and restores the last enabled annotation style without
changing the current mode, selection, undo history, or saved recipe.

Standalone interactive help and the workbench share terminal initialization
and signal restoration. The TUI sets only `LC_CTYPE` for terminal text; numeric
parsing and serialization retain the C decimal syntax so recipes remain portable
under locales that use decimal commas.

The waveform samples roughly 96 positions per terminal column. It is an overview,
not an exact oscilloscope or image thumbnail. Visual selection is half-open;
time units convert to sample boundaries using the current interpretation settings.
All cursor and selection bounds are relative to the protected data interval.
Protected header/trailer offsets remain visible above the waveform.

`preview.c` decodes bounded thumbnails and maps absolute file ranges to pixels
after revalidating the displayed buffer through the engine's format parser.
It supports the same uncompressed BMP and binary PNM layouts; unsupported or
damaged images fall back to a labeled byte map. Selections account for row order,
padding, packed pixels, and the engine's DSP sample alignment. Coverage counts
enabled target ranges, not byte differences. Decoding and coverage tests do not
depend on curses. Native image pixels are capped at 640 by 480; coverage is
aggregated at terminal-cell resolution. Native frames are coalesced until 200 ms
of keyboard inactivity using a monotonic clock; the previous placement remains
visible meanwhile. Poll timeouts flush the latest pending state, including while
the command prompt is open. Immediate refresh is a display preference. Content
and placement tracking avoids uploads for unrelated text redraws. Initial display
and layout changes bypass the delay; hidden previews cancel pending updates.

`terminal_image.c` writes chunked RGB via the
[Kitty graphics protocol](https://sw.kovidgoyal.net/kitty/graphics-protocol/) or
small, uncompressed PNGs via the
[iTerm2 inline image protocol](https://iterm2.com/documentation-images.html).
No external conversion process or temporary file is involved. Curses remains
responsible for text; native images are emitted after refresh with cursor state
preserved, and removed when replacing a frame, changing screens, resizing, or exiting. Kitty
deletes only the application's image ID. Inline PNG footprints are erased and
curses is explicitly invalidated. Unknown terminals and multiplexers use text.

The CLI buffers stdin so detection, rollback, and random-access effects have
the same semantics as named inputs. Input reads stop at an explicit byte cap.
Named outputs use a temporary file in the destination directory, flush and
sync it, then publish with `link` (no replacement) or `rename` (`--force`). This
prevents partially processed images from replacing existing files. A directory
fsync is not performed, so rename durability across sudden power loss is not
guaranteed. Stdout cannot be rolled back after an I/O error. Neither can shell
redirection protect a source the shell has already truncated.

Recipe destinations are checked against inputs and image outputs before any
write, using path, inode, and parent-directory identity. Force replacement does
not bypass this separation. Batch paths are checked again after creating their
output directory. Read loops check stream errors and EOF before continuing.

The project targets POSIX systems and currently tests on Linux. The CLI and
TUI use POSIX streams, signals, and atomic file operations. A Windows frontend
would need different I/O/terminal glue. The library ABI is provisional; do not
assume binary compatibility across 0.x releases.

The Makefile records the active compiler and flags in each build directory so
configuration changes invalidate stale objects. Source releases use an explicit
`MANIFEST`; private artwork and generated files are never globbed into archives.
`make distcheck` builds and tests an extracted archive, installs under a staged
prefix with spaces, links an example against both libraries, and checks uninstall.

## Source references

- [ITU-T G.711](https://www.itu.int/rec/T-REC-G.711/) defines the µ-law and A-law
  codeword mappings used by the companders. Exhaustive codeword round-trip and
  known-value tests are in `tests/test_engine.c`.
- [GCC C standard support](https://gcc.gnu.org/projects/c-status.html) tracks
  the C23 language and library features used here.

The DSP implementations are original code. This project does not include or
link Audacity code, plugins, or GPL dependencies. ncurses uses its own permissive
license; the system C and math libraries retain their respective licenses.
