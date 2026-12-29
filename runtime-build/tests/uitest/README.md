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

Use `UITEST_CASE=spinners` to check drop-down lists with a background.

Use `UITEST_CASE=animations` to check animations that are reversed, moved on or end themselves while they run.

Use `UITEST_CASE=transforms` to check scaled and turned views, with pivots, animations and an app's own fields of the
same names.

Use `UITEST_CASE=textlook` to check texts cut after some lines, letter spacing (a text must fit into its
measured width), and lines under and through text.

Use `UITEST_CASE=seen` to check what views hear about being seen, and views that ask for their next frame.

Use `UITEST_CASE=drawables` to check pictures with levels, frames and animated parts, and in-between colours.

Use `UITEST_CASE=dialogfocus` to check that the focus frame is seen in a dialog.

Use `UITEST_CASE=viewanimations` to check the animations of `android.view.animation` and their listeners.

Use `UITEST_CASE=memory` to check that what an app let go of is collected while it does nothing.

Use `UITEST_CASE=bars` to check the colours of progress bars and sliders, and an app's own kind of bar.

Use `UITEST_CASE=textstate` to check what texts, check boxes and scroll views answer: colours, lines, line spacing, padding.

Use `UITEST_CASE=calls` to check calls that had no native: skewed matrices, system keys, OpenGL ES 1 with a perspective and buffers.

Use `UITEST_CASE=pictures` to check tints, colour filters and scale types of ImageView.

Use `UITEST_CASE=clips` to check rounded corners (views cut off at their outline), clip bounds and shadows.

Use `UITEST_CASE=hiddenviews` to check views that ask for frames while they are hidden: the window must not be drawn
for them, and they must show their latest content once they are visible again.

Use `UITEST_CASE=reusedbitmap` to check bitmaps that get a new, smaller size (`Bitmap.reconfigure`, `inBitmap`), as image
loaders do with the bitmaps they keep: the picture must fill its view.

Use `UITEST_CASE=recordedsurface` to check surfaces inside a RenderNode, where Compose puts a player's view: a
locked canvas, without hardware video. The second frame must replace the first, and what the app draws above the
surface must stay above it. `UITEST_CASE=recordedopengl` does the same with OpenGL, which must be the right way up; it
needs a display with EGL. Run both with `ATL_SKIA=1`.

Use `UITEST_CASE=growingopengl` to check a view that grows while the app draws into its EGL surface, as a player going to
full screen: the picture must fill the view.

Use `UITEST_CASE=pixelbuffer` to check frames an app renders itself and copies into a bitmap (`copyPixelsFromBuffer`):
shown in an ImageView, copied again for the next frame, read back, and with rows of an odd width.

Use `UITEST_CASE=refilledbitmap` to check a bitmap that a thread fills for every frame while a view draws it: no crash,
and the view is drawn meanwhile. A crash can need more than one run.

Use `UITEST_CASE=recordedviews` with `ATL_SKIA=1` to check a parent that records its children and does so again only when
one of them changed, as a Compose layer does: a child that is hidden, faded or moved, or gets another colour, picture or
text, must look that way.

Use `UITEST_CASE=layers` with `ATL_SKIA=1` to check layers: a mask drawn with a blend mode (fading edge, shimmer) must
work on the layer's content only, and a layer's paint must take effect, for render nodes and for views.

Use `UITEST_CASE=text` with `ATL_SKIA=1` to check text on a canvas: it must be as wide as it was measured, down to the
last letter, also with line breaks in it, keep the colours of its spans, and leave the background colour of the view
alone. A long text wrapped with `Paint.breakText` must take no more than a moment.

Use `UITEST_CASE=typeface` to check bold text: the stem of a bold letter must cover more than a normal one, for every
way an app can ask for it (paint, fake bold, spans, text view).

Use `UITEST_CASE=appfont` to check a font the app brings along, as icon fonts are: on a canvas, in a text view, in an icon
that is scaled, and its bounds. Run it with `ATL_SKIA=1` and without.

Use `UITEST_CASE=viewevents` to check what an app is told about its views: layout and attach listeners, the parent of
a view in an overlay, the size of a `Space`.

Use `UITEST_CASE=earlydialog` to check a full-window dialog that opens before the activity's first frame. Run it with
`UISIZE=` (no `-w`/`-h`): ATL must take the size of the display by itself.

Use `UITEST_CASE=dialogbuffers` with `ATL_SKIA=1` and `ATL_SKIA_GPU=1` to check an activity that changes behind a
full-window dialog: each must keep its own picture. It needs a display with EGL.
