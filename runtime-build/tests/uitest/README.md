# Screen test

Checks pixels, not API results: each case draws a known colour the way a real app or library does it (leanback
backgrounds, grids with a drawing order, layer lists, fragments, the first focus of a screen), and `uicheck.py` reads
the screenshot and compares each tile with the colour Android would show. No key is pressed during the run.

    sh build.sh .                                   # uitest.apk
    sh uirun.sh uitest.apk com.atl.uitest > tiles.txt   # on the harness: run, screenshot after READY
    python3 uicheck.py /tmp/uishot-com.atl.uitest.png tiles.txt   # PASS/FAIL per tile, DONE fail=N

Run it with `ATL_SKIA=1` and without. `UITEST_CASE=bgm` runs the leanback BackgroundManager case alone.

Use `UITEST_CASE=focusframe` with the same runner to check focus after a slow frame.
A key-handling view opens a new item and deliberately overruns one frame. The next
callback must see the item already placed. The tile stays red on failure and turns
green on success. Run this case with the D-pad enabled, with either outline setting.
