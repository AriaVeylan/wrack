# The modal workbench

Run `build/wrack tui picture.bmp`. Use `-r style.wrack` to open an existing
recipe, and `-o output.bmp` to set the initial output path. `?` or `:help` opens
the command reference. A terminal of 80×24 or larger is required.

`build/wrack --help`, `-h`, or `help` opens the same reference without loading
an input, starting at the Shell section. Redirected help and builds without
curses print command-line usage instead; `--help-text` always prints text.

## Help reference

Help separates command types into three columns, with five sections: **Keys**,
**Modes**, **Commands**, **Effects**, and **Shell**. It includes all key bindings
and aliases, prompt editing, `:` commands, preview settings, recipe directives,
and CLI options. The effect lists come from the engine's registry, including
every parameter's default and allowed bounds.

The sample-effect column includes reverb, delay, amplify, compressor, Change
Pitch (`pitch`), notch, shelf, chorus, and flanger. Their controls are also in
the effect browser (`e` or `:effects`). Search `/pitch` for Change Pitch, or
`/shelf` for Shelf Filter. `?` → Effects lists units and numeric type meanings
alongside the defaults; the [effect guide](effects.md) has worked recipes.

- `1`–`5` jumps to a section; `h/l` or Left/Right cycles sections.
- Tab / Shift-Tab focuses the next / previous column, marked with `>`.
- `j/k` or Down/Up scrolls that column; Page Down/Up moves a screen at a time.
- `g/G` or Home/End jumps to that column's start / end.
- Esc, Ctrl-C, `q`, or `?` closes help and returns to the current workbench mode.

Each column shows its visible line range and whether more text follows.
Descriptions wrap at the current terminal width, and each section retains its
column scroll positions while help is open. Help navigation does not edit the
session or add undo steps.

## Select, then bend

1. Move the cursor with `h/l` or arrow keys. These move one displayed column.
   `H/L` moves one byte. Prefix motions with a count, such as `12L`.
2. Press `v` to enter **Visual** mode. Motion now extends a selection from
   the anchor. Enter accepts it; Esc restores the previous selection.
3. Press `e` to browse effects. `j/k` or arrows moves through the list, `/`
   filters names/descriptions, and Enter opens the selected effect's parameters.
4. In **Parameters**, use `j/k` or Tab to choose a value, `h/l` or `-/+` to
   adjust it, or `i`/Space to enter an exact value. Enter applies the effect.

Applying an effect first paints **Processing effect chain; this may take a
while...** before beginning the render. The status line then names the current
effect and its position in the chain, with a percentage, elapsed seconds, and
an activity spinner. The percentage measures progress through that effect,
not remaining time: effects have different costs. It resets for each effect.
Undo, redo, recipe loading, and manual rendering use the same indicator. Updates
are limited to roughly ten per second plus effect boundaries, and touch only
the status line so native previews remain in place. Completion or an error
replaces the indicator. Failed renders leave the previous image and undo history
intact.
   Esc cancels. Reverse has no parameters; Enter applies it immediately from
   the parameter screen.

The result renders automatically from the original plus the whole effect chain.
Only the current selection is added as the new effect's target. `r` is a direct
shortcut for byte reversal. `a` opens a text prompt for one effect, for example
`echo delay=12 feedback=0.5 mix=0.6`. `:apply` does the same from the command line.

Selections are half-open: `[start,end)`. Starting Visual mode with `v` creates
an empty selection at the cursor; move before applying an effect. `[` also
starts a selection and `]` accepts it. The initial selection covers all writable
data. Headers/trailers remain outside all selectable regions unless startup
options explicitly exposed them.

The waveform's horizontal scale is the serialized byte stream. It is not an
image-space rectangle selector, and a BMP often stores its rows bottom to top.
Time is an interpretation of that byte stream, not an actual media duration.

## Image overview and live preview

The lower right panel maps the selection onto the image. BMP previews understand
bottom-up/top-down rows, padding, palettes, and 1/4/8/16/24/32-bit pixels, including
RGB bitfields. Binary PGM/PPM previews support 8- and 16-bit samples. Other files,
and images whose headers were damaged with `--unsafe`, show a **BYTE MAP** of
the editable stream instead. This grid does not claim to be an image decoder.

Cyan marks the current selection; magenta marks the cursor. Yellow means one
enabled effect targets that area, orange means two, and red means three or more.
Heat represents effect coverage, not the number of changed bytes or the strength
of an effect. Bypassed effects contribute no heat. Both views update after an
effect, parameter change, bypass, deletion, undo, or redo. `o` compares the
original image with the processed one while retaining the current annotations.

Selection and heat aggregate at terminal-cell resolution, so tiny ranges remain
visible in a reduced thumbnail. Selecting a single channel marks its pixel;
packed palette pixels share bytes. Header, palette, mask, and row-padding bytes
have no direct pixel position and are not highlighted. Such edits may still
change the decoded image. Large reductions sample the image rather than average
every source pixel. Previews ignore BMP alpha and embedded colour profiles;
out-of-palette indices show magenta, and out-of-range PNM samples are clamped.

On recognised Kitty-compatible terminals the panel displays the actual processed
image using the Kitty graphics protocol. iTerm2 uses inline PNG images. Ordinary
terminals get a shaded text thumbnail with selection and heat colours; without
colour, selection uses reverse video and heat uses `1`, `2`, or `3`. No external
image utility or new dependency is needed.

`p`, `P`, or `:preview` toggles a larger preview. Normal selection and effect keys
still work there. `p`, `P`, or Esc returns to the small panel (Esc first cancels
Visual mode if active). The main waveform continues to define byte motion and zoom.

Native images refresh after about **200 ms without keyboard input** by default.
The previous image stays visible while you move the cursor or extend a selection;
the waveform and selection readout respond immediately. The next image includes
all changes made during that burst. Initial display, resizing, and returning from
another screen draw immediately. Unrelated text redraws do not resend the image.
Use `:preview immediate` for updates on each change, or `:preview deferred` to
restore the idle delay. Set `WRACK_PREVIEW_REFRESH=immediate` (or `deferred`) in
your shell environment to choose the startup preference. Text previews remain
immediate in either mode.

```text
:preview large
:preview small
:preview text
:preview kitty
:preview iterm
:preview auto
:preview off
:preview immediate
:preview deferred
:overlay
:overlay toggle
:overlay on
:overlay both
:overlay selection
:overlay heat
:overlay off
```

`O` toggles overlays in Normal, Visual, Chain, and Buffers, in either the small
or expanded preview. It preserves the current selection, cursor, and mode, so
you can keep extending a Visual selection after toggling. The large preview
shows the current ON/OFF state and the shortcut in its controls.
`:overlay` (or `:overlay toggle`) likewise switches between the clean image and your last
enabled annotations. `:overlay off` hides all annotations; `:overlay on` restores
them, including a previous `heat`-only or `selection`-only choice. The default is
`both`. The preview legend shows **CLEAN** when annotations are hidden. These
commands affect the small and expanded previews, without altering image bytes.
Preview size,
backend, refresh timing, and annotations are display preferences, not recipe edits or undo steps.
The footer shows available undo/redo counts. `u` / `:undo` restores the previous
edit and its preview; Ctrl-R / `:redo` restores the undone edit. Writing a file
does not change this history, and undo never rewrites an already saved file.

Detection uses terminal environment hints: Kitty, Ghostty, and WezTerm select
Kitty graphics; `TERM_PROGRAM=iTerm.app` selects inline PNG. Use
`WRACK_PREVIEW=auto|text|kitty|iterm|off` to set startup behaviour. `:preview auto`
reapplies that environment preference. Unrecognised terminals and tmux/screen
default to text. Graphics forwarding through multiplexers is not implemented;
run directly in the emulator for native images. An explicit backend override
assumes the terminal accepts that protocol.

## Durations and exact regions

Commands starting with `:` accept exact positions:

```text
:select 1024:8192
:select 10%:40%
:select 250ms:1s
:goto 100ms
:duration 250ms
```

`:select` sets both boundaries. `:goto` moves the cursor; in Visual mode it also
extends the selection. `:duration` selects forward from the cursor. `D` prompts
for a duration. `:select all` selects the whole protected data interval.

Units are bytes (bare or `b`), samples (`smpl`), percent (`%`), milliseconds
(`ms`), or seconds (`s`). Percentages are relative to the writable data length.
Byte/sample counts must be integers. Bounds outside the data are errors rather
than silently truncated selections.

`:codec alaw` and `:rate 44100` set the interpretation for new effects, the
waveform, and subsequent time selections. Time is converted to complete samples:
at 1000 Hz, `10ms` is 10 bytes in µ-law and 20 bytes in `s16le`. Absolute byte
bounds are then stored, so changing the codec later does not move the selection.
Percentage selections retain their percentages when saved.

## Numbered region buffers

`y1` through `y9` store the selected range. `'1` through `'9` recall it. The
yellow register strip shows occupied slots; yellow numbers above the waveform
mark their start positions. `:buffers` opens a panel listing all nine ranges.
Use `j/k` to select a slot, Enter to recall, `y` to store into it, and `d` to clear.

```text
:store 2
:recall 2
:apply @2 reverse
:apply @2 wah rate=2 low=200 high=5000
```

Direct application with `@N` targets that buffer without moving the active
selection. Empty buffers are errors. Buffers hold ranges, not detached byte
copies. Applying an effect processes those positions in the current chain's
output. Already-added effects capture their own region: redefining a buffer
does not retarget them.

`:save` writes buffer definitions into the `.wrack` recipe. Opening it again
with `-r` or `:read` restores the buffers. The CLI also understands `buffer N
START:END` and `use N` instructions. See [recipes.md](recipes.md).

## Chain editing and modes

The mode appears in the top bar. Tab cycles **Normal → Chain → Buffers → Normal**.
Esc returns to Normal. Normal is the keyboard command mode; Visual extends
regions interactively. Effects and Parameters provide effect discovery and
configuration. `:` opens an advanced command prompt from Normal, Visual, Chain,
Buffers, or Effects. Leave Parameters with Esc first.

**Ctrl-C acts like Esc everywhere in the TUI.** It cancels the current prompt,
parameter form, or Visual selection, closes help, or returns from a focused
panel. In Normal mode it leaves your work intact; in a large preview it returns
to the small view. Pending motion counts and buffer prefixes are cancelled too.
A hint shows `:q` to quit and `:x` to save both outputs and quit, disappearing
after three seconds or the next keypress. Ctrl-C does not exit the editor;
`:q` still protects unsaved recipe edits, while `:q!` explicitly discards them.

In Chain mode:

- `j/k` or arrows selects an effect.
- `e` edits its parameters using the same form as the effect browser.
- `t` toggles bypass; `d` removes the effect.
- `J/K` moves the complete effect down/up, with its captured range, codec, rate,
  and random seed.
- Enter makes the effect's region the current selection and returns to Normal.

`u` undoes and Ctrl-R redoes up to 24 edits. Adding, deleting, reordering,
parameter changes, bypass, buffer changes, settings, and recipe loads participate
in undo. Ordinary cursor movement, zooming, and selection navigation do not add
undo entries; undo restores the context present before the edited operation.
`:seed N` sets the seed for the next new effect. Existing effect seeds stay fixed.

The editor imports the effective state of a recipe into independent effects.
Time/sample ranges capture their declaration's codec and rate, and `repeat N`
expands into N independent actions with the original effect's captured context.
Export expands each action into ordinary recipe directives, retaining its
output, buffers, and next-edit settings. Original comments, directive ordering,
and disabled state directives are not preserved. Disabled effects are preserved.
The exported recipe still has the library's 4096-instruction cap; an edit that
would exceed it is rejected without changing the current result.

## Navigation and commands

`^`, `g`, or Home jumps to the data start; `$`, `G`, or End jumps to its end.
Page Up/Down moves a visible span. `o` toggles original/result comparison.
`p` or `P` toggles the large preview, also from Chain and Buffers.

`:repeat` appends another application of the last enabled effect in the chain.
It retains that effect's parameters, captured region, codec, rate, and random
seed, even if the current selection or settings have changed. Bypassed effects
are skipped; an empty or entirely bypassed chain has nothing to repeat.
Every repeat is a separate chain entry, saved in recipes and independently
undoable. Apply an effect, run `:repeat` three times, then press `u` four times
to return to before the original application. Ctrl-R restores each application.
`:render` recomputes the existing chain from the original without adding an
effect or undo step.

`+` (or `=`) zooms into the byte data around the cursor by narrowing the visible
span. Each waveform column then represents fewer bytes, so `h/l` or arrow-key
movements in Visual mode adjust selection boundaries more finely. Zoom in,
press `v`, then move to select a small region. `-` zooms out to show a wider
span, with more bytes per column, for a broader overview. Zooming changes the
view, not the file contents. `H/L` always moves exactly one byte, at any zoom
level. `z` fits the selection to the waveform; `Z` shows all writable data.

The command prompt supports Left/Right, Home/End, Backspace/Delete, Ctrl-U to
clear, Up/Down history, and Tab completion of a command or effect name. Enter
executes; Esc cancels. Filenames after a command may contain spaces and do not
need shell quotes. No command invokes a shell.

```text
:effects             # browse all effects
:effects reverse     # start with a search filter
:buffers             # show saved regions
:undo
:redo
:write result.bmp    # also :w; no path uses the displayed default
:save style.wrack    # also :s; saves the chain, region buffers, and context
:read style.wrack    # replace the session; undo restores the previous one
:help
:x                  # save the image and recipe, then exit
:q
```

The inline `#` comments above explain the examples; do not type them after path
commands. Writing and saving are command-only: use `:w [PATH]` or
`:write [PATH]` for the image, and `:s [PATH]` or `:save [PATH]` for the recipe.
Omit the path to use the current destination. `:w!`/`:write!` and
`:s!`/`:save!` explicitly replace existing files. `--force` at startup permits
replacement throughout the session. Quit with `:q` from the command prompt.
In help and other panels, `q` only closes the screen or returns
to the previous mode. `:q` refuses to discard unsaved recipe/buffer edits; save
or use `:q!`. Writing an image does not save its recipe. Undo cannot restore
files already written to disk.

`:x` (also `:xit`) **writes the processed image AND saves the recipe, then
quits** only if both saves succeed. `:write` writes only the image and stays
open; `:save` saves only the recipe and stays open. The image uses `-o`, the last
successful `:write` path, or `NAME.wracked.EXT`; the recipe uses the last
successful `:save` path, the startup `--save-recipe PATH`, or `session.wrack` in
the current directory. The startup option chooses a destination without writing
until a save command. `:x result.bmp` chooses a different
image destination. Use `:save style.wrack` first to choose the recipe destination.
The image and recipe must have different paths. Recipe saves cannot overwrite
the input image or image output, including with `!` or `--force`; image writes
cannot overwrite the current recipe destination. Existing hard-link aliases
are checked as well.

Files already saved this session with no subsequent edits are skipped. `:x!`
allows replacement of existing files, as does startup `--force`. Any failure
leaves the editor open. Saves are atomic per file, not as a pair: if the image
succeeds and the recipe fails, the image remains saved and the error says so.
Choose a new recipe path with `:save`, or use `:x!` to permit replacement, then
retry; an unchanged image already saved by the first attempt is skipped.

Green shows data, cyan the selection and active values, yellow saved buffers,
magenta modes/navigation, and red protected bytes or errors. Labels and focus
markers also work on terminals without colour. The waveform and image overview
are sampled displays; no audio playback is involved.
