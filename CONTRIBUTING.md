# Contributing

Most app fixes are a patch to ATL (Android Translation Layer): an Android API that is missing or behaves differently
from Android. Changes to the manager (`manager/`), xdgshim (`manager/xdgshim/`) or the TV helpers (`native/`) are
ordinary code changes in this repository.

## What we take

- **General fixes.** Make ATL behave like Android (AOSP is the reference). No checks for one app's package or class
  name; a fix for one app should help every app that does the same thing.
- **One topic per patch or PR.** A patch that fixes two unrelated things is two patches.
- **Say why.** The commit message names the app, what it did wrong on the TV and why, and what the patch changes.
- **Don't regress D-pad focus.** Remote navigation (`android.atl.DpadFocus`) is the part most apps depend on. If your
  change touches keys, focus or dialogs, test navigation in a few apps, not only yours.
- Don't edit `runtime-build/patches/oracle32/`: it is the shared base the whole patch set sits on. Put a fix for a
  patch there in a new patch in `runtime-build/patchset/`.

## Making an ATL patch

1. Get a checkout with every patch applied, the way the build applies them:

   ```sh
   sh runtime-build/patch-tree.sh atl ~/atl-tree
   ```

   It clones upstream ATL at the pinned commit (`runtime-build/build/32/pins.env`), applies
   `patches/oracle32/` and `patchset/atl/` in the build's order and commits that as one commit on branch `series`.
   The same works for `art` (also libcore), `bionic`, `opensles`, `wolfssl` and `vixl`.
2. Change the source and commit it on top (`git -C ~/atl-tree commit -a`).
3. Export the commit into the patch set:

   ```sh
   git -C ~/atl-tree format-patch -1 -o runtime-build/patchset/atl/
   ```

   Choose a four-digit number after the last patch, for example `1200-view-navigation.patch`.
   Keep the original author, subject and explanation. The build applies filenames in byte order.
   The [runtime patch guide](runtime-build/patchset/atl/README.md) lists the areas covered by each range.
4. Run `sh runtime-build/patch-tree.sh atl /tmp/check` in a fresh destination. Inspect the resulting
   working tree and run the relevant tests. For a patch reorganization, compare its source tree ID
   with the one printed by the previous checkout. They must match if no source files changed.

For quick Java-only experiments you can also build `api-impl.jar` locally, but a change is only tested once it runs
in a runtime image on a TV.

## Local checks

Run `bash .github/scripts/test-host.sh` from the repository root on Linux with Python 3, Node.js,
Git and GCC installed. This is the same host suite used by the IPK workflow. It exercises audio queue
recovery, the manager, launchers and wrapper packaging. The GPU test uses a simulated loader.
Check rendering and playback on hardware before claiming device compatibility.

## Building

1. **Runtime image.** Push your branch to your fork and run the workflow **atl-build32** (Actions tab → atl-build32 →
   Run workflow, on your branch). It builds on GitHub's free arm64 runner: about 40 minutes cold, less with caches.
   The image is attached to the release `builds-2` of your fork as `atl32-<name>-<run>.sqfs`.
2. **Manager IPK** (optional). On an aarch64 Linux host with docker and squashfs-tools, with a running 32-bit build
   container named `atl32-build` (the CI's build environment):

   ```sh
   docker build --platform linux/arm/v5 -t atl32-env runtime-build/build/32        # once, about 30 minutes
   docker run -d --name atl32-build --platform linux/arm/v5 atl32-env setarch linux32 sleep infinity
   cd manager/build && ./build.sh <runtime .sqfs> <version> <out dir>
   ```

   The maintainers build with an older container made the same way; if a step misses a package in yours, say so in
   an issue. If you have no such host, attach the `.sqfs` link to your PR and a maintainer builds the IPK.

## Testing

- Install the IPK on a TV in developer mode (Dev Manager or `appInstallService/dev/install`), install the app from
  the manager's page, reproduce the problem without your change and check it is gone with it.
- On the manager page, "Extra logging" set to On, then "Get report" gives the logs of a run; attach the reports from
  before and after to the PR.
- Manager changes: run the page tests (`manager/build/tests/page/`) and `python3 manager/build/tests/test_report.py`.
- xdgshim changes: `manager/xdgshim/lint.sh`, and update the pinned sha256 in `manager/build/build.sh` once tested.

## Pull requests

Every commit of a pull request is checked as it would be after the merge into main:

- **Checks**: changed scripts and JSON files can be read, every patch applies, `test-host.sh` passes. Run the same
  with `bash .github/scripts/check-changes.sh <main>` after merging main. Files you did not change are not checked,
  and there is no style check.
- **Runtime** and **Test package**: both are built when the change can touch them. The run's summary page has the IPK
  as `atl-webos-0.1.<number>`. Its version is older than every release, so the next update replaces it.

The first run of a new contributor waits for a maintainer's approval. A green run does not replace a test on a TV.

Fill in the template: what changed and why, the apps and TV (model, webOS version) you tested on, the reports, and
whether the xdgshim pin or the patch order changed. Bugs and app reports go to Issues (templates there).

By contributing you agree that your contribution is licensed under GPL-3.0 (`LICENSE`).
