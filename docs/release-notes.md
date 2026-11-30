# wrack 0.1.0-rc.1

The first public release candidate of wrack, a C23 databending workbench by
Redline. Please try it and report reproducible problems before the stable
0.1.0 source release. Distribution packages will come later.

## What is included

- A scriptable CLI, modal ncurses editor, and reusable `libwrack`.
- 39 sample and byte effects, six built-in presets, and example `.wrack` recipes.
- Protected BMP, WAV, PGM, and PPM data regions, plus explicit raw modes.
- Pipelines, batches, timed/sample selections, numbered region buffers,
  deterministic seeds, and repeatable recipes shared by the CLI and editor.
- Undo/redo, processing feedback, image selection and effect overlays, and
  native previews in Kitty-compatible terminals and iTerm2.
- Interactive help (`wrack --help` or `?`), plain text help (`--help-text`),
  and an installable `wrack(1)` manual. MIT licensed.

## Try it

Download `wrack-0.1.0-rc.1.tar.gz` and its `.sha256` file into the same directory:

```sh
sha256sum -c wrack-0.1.0-rc.1.tar.gz.sha256
tar -xzf wrack-0.1.0-rc.1.tar.gz
cd wrack-0.1.0-rc.1
make -j
make test
make demo
build/wrack tui build/demo.bmp
```

Linux is the tested platform. Building requires a C23 compiler and headers,
GNU make, ncursesw development files, and pkg-config. Tests and helpers need
Perl 5.36+ with Compress::Zlib, Archive::Tar, and IO::Compress::Gzip. On Ubuntu
24.04 install `gcc-14 make pkg-config libncurses-dev perl libio-compress-perl`
and use `make CC=gcc-14`. See the included README for installation, CLI-only
builds, and recipes.

Please test effect application, region selection, `O` overlay toggling,
deferred previews, undo/redo, and replaying saved recipes from the CLI. Report
problems in Issues with `wrack --version`, OS/compiler and terminal details,
and the smallest reproducing recipe or key sequence. Synthetic examples are
preferred over private artwork. Follow SECURITY.md for sensitive reports.

## Current limits

The library ABI is provisional. Processing buffers the input with a default
512 MiB cap. Effects preserve file length; tails stop at selection boundaries.
The TUI retains 24 undo states. DSP uses original implementations inspired by
Audacity's raw-import workflow; it is not bit-exact Audacity plugin output.
There is no GUI, external plugin host, or compressed-image repair. Work on
copies when experimenting with valuable source files.
