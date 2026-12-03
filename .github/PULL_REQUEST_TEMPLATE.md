**What and why:** the app(s), what they did wrong on the TV, and what this changes

**Patches:** new or changed files in `runtime-build/patchset/` (and their names sort after the existing ones)

**Tested on:** TV model, webOS version, apps; runtime image (the `atl32-*.sqfs` from your atl-build32 run)

**Before / after:** the manager's reports or screenshots

- [ ] general fix (no checks for one app's package or class names)
- [ ] remote navigation (D-pad focus) still works in the apps I tried
- [ ] `sh runtime-build/patch-tree.sh atl /tmp/check` applies the whole set
- [ ] manager changes: page tests and `test_report.py` pass
- [ ] xdgshim changed: `lint.sh` clean and the sha256 pin in `manager/build/build.sh` updated
