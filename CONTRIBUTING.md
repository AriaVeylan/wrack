# Contributing

Small, focused patches are welcome. Use C23 for the engine and frontends, Perl
for helper scripts, and the existing compact style. Keep the engine independent
of curses, filesystem paths, and global mutable state. Contributions use the
[MIT license](LICENSE).

## Before a pull request

1. Explain the problem and resulting behavior. Include a small synthetic fixture
   or recipe that reproduces a bug without sharing private artwork.
2. Add regression tests for output or behavior, protected bytes, failure rollback,
   and CLI/TUI parity where relevant.
3. Update `?` help, `--help-text`, the manual, and the relevant guide. Add new
   source files to `MANIFEST`, which controls the public source archive.
4. Run `make test`, `make BUILD=build/cli TUI=0 test`, and `make sanitize`.
   Run `make distcheck` for build, install, or packaging changes.

Tests require Perl 5.36+, `Test::More`, `Archive::Tar`, `Digest::SHA`,
`MIME::Base64`, and `Compress::Zlib`. Terminal tests use Linux util-linux `script`;
the locale regression skips without `de_DE.utf8`. Fix compiler warnings and
sanitizer errors. Use separate build directories for simultaneous configurations.

## Effects and API

Register effects in `src/effects.c`; CLI discovery, forms, and help share that
registry. Document units and bounds. Effects must preserve byte count and stay
within their region. Report progress in expensive loops; avoid allocations
proportional to decoded floating-point sample count. Identity operations must
preserve exact input codewords. Public API changes need a changelog entry and
an embedding-example check. The 0.x ABI is provisional.

## Reports and discussion

Include `wrack --version`, OS/compiler versions, terminal emulator, the exact
command or key sequence, and expected/actual behavior. For display bugs, include
the preview backend and refresh mode. Follow [SECURITY.md](SECURITY.md) for
security-sensitive reports.

Be respectful, explain technical disagreements, and avoid personal attacks or
publishing private information. Maintainers may remove abusive content and
close discussions that do not help the project.
