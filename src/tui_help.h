#ifndef WRACK_TUI_HELP_H
#define WRACK_TUI_HELP_H

/* Keep bindings and aliases in step with key(), parameters_key(), prompt(),
 * command(), and the CLI option table. Effects use the live library registry. */
typedef struct { const char *command, *description; } help_entry;
typedef struct {
    const char *title;
    const help_entry *entries;
    int effects; /* 0: static entries, 1: sample registry, 2: byte registry */
} help_column;
typedef struct { const char *title, *note; help_column columns[3]; } help_page;

static const help_entry help_motion[]={
    {"h / l; Left / Right", "Move one waveform column left / right."},
    {"H / L", "Move one byte left / right."},
    {"COUNT + motion", "Repeat h/l/H/L or arrows; e.g. 10l or 12L."},
    {"^ / g / Home", "Jump to data start."},
    {"$ / G / End", "Jump to data end."},
    {"PgUp / PgDn", "Move back / forward one visible span."},
    {"v / [", "Start Visual selection at cursor. Move to extend it."},
    {"Enter / ] / v", "Accept a Visual selection."},
    {"Esc", "Cancel Visual selection and restore the previous range."},
    {"D", "Prompt for duration from cursor, e.g. 250ms."},
    {"y1 .. y9", "Store selection in numbered region buffer."},
    {"'1 .. '9", "Recall a numbered region buffer."},
    {"+ / =", "Zoom into a smaller byte span around the cursor. Each waveform column covers fewer bytes, so h/l or arrows make finer selections in Visual mode."},
    {"-", "Zoom out to a wider byte span for an overview. Each column covers more bytes. Zoom changes the data view, not file contents; H/L always moves one byte."},
    {"z / Z", "Fit selection / all writable data."},
    {"REGION UNITS", "Bytes (bare or b), smpl, %, ms, s. Bounds are data-relative and end-exclusive. Time uses codec/rate."},
    {nullptr,nullptr}
};
static const help_entry help_edits[]={
    {"e", "Browse effects; Enter configures, then Enter applies."},
    {"a", "Prompt for an effect with named parameters."},
    {"r", "Reverse bytes in the current selection."},
    {"u / Ctrl-R", "Undo / redo up to 24 edits. Also works in Chain and Buffers."},
    {"o", "Compare original / processed data and image."},
    {"O", "Toggle preview overlays off / on, restoring the last annotation style. Works in Normal, Visual, Chain and Buffers, in small and large preview; preserves selection and mode."},
    {":repeat", "Append another application of the last enabled effect, with its captured region and settings. Each repeat is one undo step."},
    {"p / P", "Toggle large / small preview. Also works in Chain and Buffers."},
    {"Esc (large preview)", "Return to small preview; first cancels Visual if active."},
    {":w / :write [PATH]", "Write image from the command prompt; stay open."},
    {":s / :save [PATH]", "Save recipe from the command prompt; stay open."},
    {":x", "Write image AND save recipe, then quit. Both saves must succeed. Uses current paths; see Commands."},
    {":q", "Quit via the command prompt; refuses unsaved recipe/buffer edits. Use :q! to discard."},
    {"IMAGE MARKS", "Cyan: selection. Magenta: cursor. Yellow/orange/red: 1/2/3+ enabled effect targets. :overlay off shows clean pixels."},
    {"GUARDS", "Header/trailer stay locked unless exposed by startup options. Buffers store ranges, not copied bytes."},
    {nullptr,nullptr}
};
static const help_entry help_prompts[]={
    {"Tab (workbench)", "Cycle Normal, Chain, Buffers. Visual also moves to Chain."},
    {"Esc (workbench)", "Return to Normal; cancel Visual or shrink a large preview first."},
    {"Ctrl-C", "Same as Esc in every mode, prompt and help screen. Keeps your work. Use :q to quit; :x saves image AND recipe, then quits."},
    {": / ?", "Command prompt / help from Normal, Visual, Chain, Buffers or Effects. Leave Parameters first."},
    {"PROMPT EDITING", "Applies to command, effect, filter, duration and value prompts."},
    {"Left / Right", "Move text cursor."},
    {"Home / Ctrl-A", "Start of text."},
    {"End / Ctrl-E", "End of text."},
    {"Backspace / Ctrl-H", "Delete previous character."},
    {"Delete", "Delete character at cursor."},
    {"Ctrl-U", "Clear the prompt."},
    {"Enter / Esc", "Accept / cancel prompt."},
    {"Up / Down (: only)", "Previous / next command in history."},
    {"Tab (: only)", "Complete command or effect name."},
    {"PATHS", "Spaces need no shell quotes. Commands do not invoke a shell."},
    {nullptr,nullptr}
};
static const help_entry help_chain[]={
    {"Tab from Normal", "Focus the effect chain."},
    {"j / k; Down / Up", "Select next / previous effect."},
    {"e", "Edit the selected effect's parameters."},
    {"t", "Toggle bypass."},
    {"d", "Delete selected effect."},
    {"J / K", "Move effect down / up, retaining its region and context."},
    {"Enter", "Select effect's target region and return to Normal."},
    {"q / Esc", "Return to Normal."},
    {"Tab", "Focus Buffers."},
    {"u / Ctrl-R", "Undo / redo."},
    {"p / P", "Toggle preview size."},
    {"O", "Toggle preview overlays without leaving Chain."},
    {": / ?", "Command prompt / help."},
    {nullptr,nullptr}
};
static const help_entry help_buffers[]={
    {":buffers / Tab", "Open via command, or Tab from Chain."},
    {"j / k; Down / Up", "Select next / previous slot (1..9)."},
    {"Enter", "Recall selected buffer and return to Normal."},
    {"y", "Store current selection in this slot."},
    {"d", "Clear this slot."},
    {"q / Esc / Tab", "Return to Normal."},
    {"u / Ctrl-R", "Undo / redo, including buffer edits."},
    {"p / P", "Toggle preview size."},
    {"O", "Toggle preview overlays without leaving Buffers."},
    {": / ?", "Command prompt / help."},
    {"CAPTURED TARGETS", "Redefining a buffer does not retarget existing effects. Saving a recipe includes the numbered buffers."},
    {nullptr,nullptr}
};
static const help_entry help_forms[]={
    {"EFFECT BROWSER", "Open with e or :effects [FILTER]."},
    {"j / k; Down / Up", "Next / previous matching effect."},
    {"g / Home; G / End", "First / last match."},
    {"/", "Filter effect names and descriptions."},
    {"Enter", "Open parameter form."},
    {"q / Esc", "Return to Normal."},
    {": / ?", "Command prompt / help."},
    {"PARAMETER FORM", "Edit a new or existing effect. Applying shows a processing indicator with effect number, current-effect percent and elapsed time."},
    {"j / Down / Tab", "Next parameter."},
    {"k / Up / Shift-Tab", "Previous parameter."},
    {"h / Left / -", "Decrease value."},
    {"l / Right / +", "Increase value."},
    {"i / Space", "Prompt for exact numeric value."},
    {"Enter", "Apply new effect or commit edited parameters."},
    {"q / Esc", "Cancel form; return to browser or Chain."},
    {nullptr,nullptr}
};
static const help_entry help_regions[]={
    {":select / :range A:B", "Select exact bounds, e.g. 10%:40%, 100:500, 250ms:1s."},
    {":select / :range all", "Select all writable data."},
    {":goto POSITION", "Move cursor; extend selection in Visual."},
    {":duration LENGTH", "Select forward from cursor, e.g. 250ms or 100smpl."},
    {":store N", "Store selection in buffer 1..9."},
    {":recall N", "Recall buffer 1..9."},
    {":buffers", "Open buffer panel."},
    {":codec NAME", "Set sample interpretation: ulaw, alaw, u8, s8, s16le, s16be."},
    {":rate HZ", "Set interpretation rate, 1..768000; default 44100."},
    {":seed N", "Set unsigned 64-bit random seed for new effects; default 1. Decimal, 0x hex or 0 octal."},
    {"CONTEXT", "New effects capture region, codec, rate and seed. Later setting changes do not alter existing effects."},
    {nullptr,nullptr}
};
static const help_entry help_commands[]={
    {":effects [FILTER]", "Open searchable effect browser."},
    {":apply EFFECT PARAMS", "Apply to current selection."},
    {":apply @N EFFECT PARAMS", "Apply to buffer N without moving selection."},
    {":EFFECT PARAMS", "Shorthand, e.g. :echo delay=12. See Effects for every name and parameter."},
    {":off EFFECT PARAMS", "Add a bypassed effect. Also :apply off EFFECT PARAMS."},
    {":undo / :redo", "Restore previous / undone edit."},
    {":repeat", "Append the last enabled chain effect again, retaining parameters, region, codec, rate and seed. Adds one undo step and a saved recipe entry; requires an enabled effect."},
    {":render", "Refresh the existing chain from the original. Adds no effects or undo steps."},
    {":preview", "Toggle preview size."},
    {":preview large|small", "Choose preview size."},
    {":preview BACKEND", "Choose auto, text, kitty, iterm or off. Auto reapplies environment detection."},
    {":preview deferred", "Refresh native image after 200ms idle (default)."},
    {":preview immediate", "Refresh native image on each change."},
    {":overlay [toggle]", "Toggle clean / annotated preview."},
    {":overlay on|off", "Restore last annotations / hide all."},
    {":overlay STYLE", "Choose both, selection or heat annotations."},
    {nullptr,nullptr}
};
static const help_entry help_files[]={
    {":write / :w [PATH]", "Write image only; stay open. Omitted path uses current output destination."},
    {":write! / :w! [PATH]", "Allow replacing an existing image."},
    {":save / :s [PATH]", "Save recipe only (with buffers and context); stay open. Omitted path uses current recipe destination (startup --save-recipe, otherwise session.wrack)."},
    {":save! / :s! [PATH]", "Allow replacing an existing recipe."},
    {":read PATH", "Replace session with a recipe; undo can restore the previous session."},
    {":x / :xit [PATH]", "Write image AND save recipe, then quit only if both succeed. Optional path chooses image destination. A failed save stays open."},
    {":x! / :xit! [PATH]", "Write image AND save recipe, then quit, permitting replacement of both destinations."},
    {":q / :quit", "Quit; refuses unsaved recipe/buffer edits."},
    {":q! / :quit!", "Discard unsaved edits and quit."},
    {":help", "Open this reference."},
    {"SAVE BEHAVIOUR", "Recipe output must differ from the input and output images, even with force. :x skips unchanged outputs saved this session. Writes are atomic per file, not as a pair; undo does not undo disk writes."},
    {nullptr,nullptr}
};
static const help_entry help_recipes[]={
    {".wrack / -e LINE", "Recipe directives have no leading colon. Applied in order to each input; names are case-sensitive."},
    {"codec NAME", "ulaw (default), alaw, u8, s8, s16le, s16be."},
    {"rate HZ", "1..768000 samples/second; default 44100."},
    {"seed N", "Unsigned 64-bit seed; default 1."},
    {"range A:B / range all", "Data-relative bytes (b), %, ms, s or smpl; end-exclusive. Time/sample units capture the current codec/rate. Default all."},
    {"buffer N A:B", "Define numbered region 1..9 without changing current range. Also accepts buffer N all."},
    {"use N", "Select buffer N for later effects."},
    {"repeat [N]", "Apply the last enabled effect N more times (default 1), retaining its region, parameters, codec, rate and seed. Current settings remain unchanged."},
    {"EFFECT key=value ...", "Append any listed effect. Omitted parameters use defaults. Values must be finite and within bounds."},
    {"off INSTRUCTION", "Bypass an effect or state directive."},
    {"# COMMENT", "Comments and blank lines are ignored."},
    {"PARAMETER NOTATION", "Effect columns show name=default, allowed bounds and integer-only values. Decimal and hex numeric values are accepted."},
    {"DSP SCALE", "Times are milliseconds; frequencies use the interpretation rate. Pitch uses semitones and keeps duration. Delay/reverb tails stop at the region boundary."},
    {"FILTERS / LEVELS", "Notch/shelf frequency must be below half the rate. Shelf type: 0 low, 1 high. Amplify uses dB; gain uses a linear multiplier."},
    {"DELAY / REVERB", "Delay type: 0 regular, 1 bouncing, 2 reverse bouncing. Pitch changes each echo's speed. Reverb wet/dry are dB; wetonly=1 removes dry input."},
    {"UNITS / LIMITS", "Recipes and TUI share range units. Max 511 bytes/line, 4096 instructions and 4096 enabled effect applications, including repeats. Recipes cannot run code or resize files."},
    {nullptr,nullptr}
};
static const help_entry help_shell[]={
    {"wrack [bend] OPTIONS INPUT...", "Process files. Use - as input for stdin; binary stdout stays clean."},
    {"wrack tui OPTIONS INPUT", "Open workbench for one named file; requires 80x24 terminal."},
    {"wrack inspect OPTIONS INPUT...", "Report format, protected bounds, entropy and hash."},
    {"wrack effects [NAME]", "List all effects or details for one."},
    {"--list-effects", "List effects, defaults and bounds."},
    {"--effect-help NAME", "Show one effect's details."},
    {"--list-codecs", "List sample interpretations."},
    {"--list-presets", "List built-in recipes."},
    {"wrack help; -h / --help", "Open this reference on a terminal, starting at Shell. Print shell usage when redirected or built without TUI."},
    {"--help-text", "Always print shell usage and exit."},
    {"--version", "Show version."},
    {nullptr,nullptr}
};
static const help_entry help_options[]={
    {"-e / --effect LINE", "Append effect or recipe directive; repeatable."},
    {"-r / --recipe PATH", "Append .wrack recipe; repeatable."},
    {"-p / --preset NAME", "Append echo, acid, ghost, crunch, shred or bitrot preset."},
    {"--codec NAME", "ulaw (default), alaw, u8, s8, s16le, s16be."},
    {"--rate HZ", "Interpretation rate; default 44100."},
    {"--seed N", "Repeatable random seed; default 1."},
    {"--range A:B", "Data-relative bytes (b), %, ms, s or smpl. Also accepts all."},
    {"--buffer 'N A:B'", "Store a region in buffer 1..9."},
    {"--use N", "Select a stored region buffer."},
    {"--repeat N", "Repeat the last enabled effect N more times, keeping its captured context."},
    {"--save-recipe PATH", "Save assembled recipe. In TUI, choose the destination used by :save and :x."},
    {"--dry-run", "Process and report without writing image files."},
    {"--progress", "Report CLI per-effect progress on stderr, including repeats. Binary stdout stays clean; --quiet still permits requested progress."},
    {"OPTION ORDER", "Recipe, effect, preset and context options append instructions in command-line order."},
    {nullptr,nullptr}
};
static const help_entry help_output[]={
    {"-o / --output PATH", "Output file, or - for stdout (CLI default). TUI defaults to NAME.wracked.EXT."},
    {"-d / --out-dir DIR", "Batch output as NAME.wracked.EXT. Mutually exclusive with -o."},
    {"--offset N", "Manually protect first N bytes; cannot combine with --unsafe."},
    {"--unsafe", "Allow all bytes, including headers."},
    {"--max-bytes N", "Input cap; K/M/G suffixes accepted. Default 512M."},
    {"-f / --force", "Permit replacing output/recipe files."},
    {"-q / --quiet", "Suppress success diagnostics."},
    {"BATCH / TUI", "Multiple bend inputs require --out-dir or --dry-run. TUI excludes stdin, --out-dir and --dry-run."},
    {"AUTOMATIC GUARDS", "Protect uncompressed BMP, RIFF/WAV and binary PGM/PPM headers/trailers."},
    {"ENVIRONMENT", "WRACK_PREVIEW=auto|text|kitty|iterm|off; WRACK_PREVIEW_REFRESH=deferred|immediate."},
    {nullptr,nullptr}
};
static const help_page help_pages[]={
    {"Keys", "Normal / Visual keys. Tab chooses a column; scroll each column independently.",
        {{"Motion / selection",help_motion,0},{"Edits / view",help_edits,0},{"Focus / prompts",help_prompts,0}}},
    {"Modes", "Keys change with focus. Leave Parameters before using : or ?.",
        {{"Chain",help_chain,0},{"Buffers",help_buffers,0},{"Effects / parameters",help_forms,0}}},
    {"Commands", "Type : then a command. [ ] = optional; | or / separates alternatives.",
        {{"Regions / settings",help_regions,0},{"Effects / preview",help_commands,0},{"Files / session",help_files,0}}},
    {"Effects", "Live effect registry: defaults and bounds. Use :apply, a recipe, or shell -e.",
        {{"Sample effects",nullptr,1},{"Byte effects",nullptr,2},{"Recipe directives",help_recipes,0}}},
    {"Shell", "Run these in your shell, outside the TUI. OPTIONS may be omitted.",
        {{"Commands / discovery",help_shell,0},{"Effect options",help_options,0},{"Files / safety",help_output,0}}}
};

#endif
