# Preparing a release

The current candidate is **0.1.0-rc.1**, for public testing before the stable
0.1.0 source release. A release candidate is a versioned testing release;
distribution packages can follow later. Linux is the tested platform. The
public library ABI is provisional; consumers should rebuild for each release.

## Check the source

1. Keep `WR_VERSION` in `include/wrack.h`, the manual's version/date,
   `CHANGELOG.md`, README status, and `docs/release-notes.md` in sync. Source
   archive tools accept `X.Y.Z` and `X.Y.Z-rc.N` (N starts at 1).
2. Review documentation, example recipes, and `MANIFEST`. Add new public files
   explicitly. Keep all personal images and sessions in ignored `personal/`.
   Keep generated output in `build/` or `dist/`.
3. Review the actual staged file list before committing. `.gitignore` does not
   remove files that have already been tracked; check repository history before
   the first public push. Tests generate their own fixtures.
4. Confirm the MIT license attribution and Git author identity. Set the GitHub
   repository description and topics, enable Issues, and enable private security
   reporting if desired. Review the instructions in `SECURITY.md`.

## Verify a candidate

```sh
make -j test
make -j CC=clang BUILD=build/clang test
make sanitize
groff -man -Tutf8 docs/wrack.1 > /tmp/wrack-man.txt
make distcheck
```

Use compilers with C23 language support and `<stdbit.h>`/`<stdckdint.h>`. The
GitHub workflow covers GCC 14 and Clang 18 on Ubuntu 24.04. Wait for it to pass
on the actual release commit. Local checks do not confirm a remote CI run.
The workflow tests pushes and pull requests; it does not publish releases.

`make distcheck` builds the source archive using `MANIFEST`, extracts it into a
temporary directory, tests TUI and CLI-only builds and user-supplied build
flags, generates a demo, installs under a staged prefix, builds the library
embedding example with static and shared linkage, then uninstalls and checks
for leftover files. It does not install into the host system or upload anything.

From the clean release commit, make reproducible assets using its timestamp:

```sh
SOURCE_DATE_EPOCH=$(git log -1 --format=%ct) make distcheck
tar -tzf dist/wrack-0.1.0-rc.1.tar.gz
(cd dist && sha256sum -c wrack-0.1.0-rc.1.tar.gz.sha256)
```

The manifest fixes file membership; `SOURCE_DATE_EPOCH` fixes archive
timestamps. The same source, file modes, and epoch produce identical archives.
The tools also work from an extracted source archive without Git metadata.

## Publish the first candidate on GitHub

1. Create an empty GitHub repository under the intended account, add its URL
   as `origin`, and push `main`. Do not initialize a second README or license
   on GitHub. Review the public file list and wait for CI to pass.
2. Tag the tested commit and push the tag:

   ```sh
   git tag -a v0.1.0-rc.1 -m "wrack 0.1.0-rc.1"
   git push origin v0.1.0-rc.1
   ```

3. Under **Releases → Draft a new release**, choose that tag and use
   **wrack 0.1.0-rc.1** as the title. Paste `docs/release-notes.md` as the body.
4. Attach `dist/wrack-0.1.0-rc.1.tar.gz` and its `.sha256` file, built from the
   tagged commit. Select **This is a pre-release**. Review the draft and publish
   when ready. No compiled binaries are needed for this source testing release.

GitHub's [release instructions](https://docs.github.com/en/repositories/releasing-projects-on-github/managing-releases-in-a-repository)
describe the draft, asset upload, and pre-release controls. The generated
GitHub source downloads are also usable; the attached archive has the exact
membership checked by `make distcheck` and a checksum for verification.

## Collect feedback and promote to stable

Ask testers to build on their systems, try pipelines and recipes, test selection,
overlay toggling and undo in their terminals, and check saved recipe replay.
Use `make demo` for a synthetic image. Reports should include the version,
compiler/OS, terminal/backend, and a minimal command, recipe, or key sequence.

Fix blockers in new commits. If another testing round is needed, change the
version to `0.1.0-rc.2`, update the release metadata, rerun the checks, and publish
a new tag and pre-release. Keep earlier tags and their assets intact.

Once testing is satisfactory, change the version to `0.1.0`, record the stable
release date and changes in the changelog, update the README and release notes,
and run the checks again. Publish `v0.1.0` with its source archive and checksum
as a regular release. Update the versioned commands above for each release.

Distribution packaging is a separate next step. Before promising a stable
shared-library package, decide its ABI/SONAME policy and library install paths;
then add package metadata and installation tests for each target distribution.
Only advertise platforms and binary packages that have actually been tested.
