# Changelog

## 0.1.0-rc.1 — 2026-11-30

First public release candidate for testing before the 0.1.0 source release.
This is a pre-release; distribution packages will follow the stable source
release separately.

- C23 `libwrack`, a scriptable CLI, and an ncurses modal editor.
- 39 audio-style and byte effects, six built-in presets, and example recipes.
- Automatic BMP, WAV, PGM, and PPM header/trailer protection; explicit raw modes.
- Recipes with byte, percentage, time, and sample ranges, numbered buffers,
  deterministic seeds, bypass, and captured-context repeats.
- Binary pipelines, batch processing, atomic named outputs, and size limits.
- Visual selection, undo/redo, processing feedback, image previews, optional
  overlays, and deferred native image refresh.
- Complete interactive help via `?`, `--help`, or `wrack help`; printable usage
  via `--help-text`, and an installable `wrack(1)` manual.
- Build configuration tracking, support for user-supplied build flags, staged
  installation, versioned source archives with checksums, CI, and
  regression tests for CLI/TUI recipe parity and file collision protection.

The public library ABI is provisional; rebuild consumers for each release.
Linux is the tested platform. DSP is inspired by Audacity's workflow, with
original implementations rather than bit-exact plugin output. Effects preserve
file length and stop at selection boundaries. Processing buffers the input
(512 MiB default cap); the TUI retains 24 undo states. There is no external
plugin host or compressed-image repair.
