# Changes

Release notes: the section of a version is the text of its GitHub release.

## 0.2.183

- The low-memory close comes later: below 20 MB free (was 30 MB), or during a fast fall (20 MB or more within a
  second) only when free memory would pass 20 MB before the next check, half a second later. It closed apps at the
  critical level (about 50 MB) on any such fall: a video start that left 43 MB, falling 23 MB a second, closed
  SmartTube although the TV survives that. `ENV_ATL_LOWMEM_EXIT_MB=<MB>` sets the close level, 0 turns the close off.
- Below 64 MB free, the app's idle memory goes to swap every quarter second (was every second), so more of it is in
  swap by the time a burst such as a video start reaches the close level.

## 0.2.182

- The smoother video of 0.2.181 also for players that write float audio as bytes (ExoPlayer's float output): that
  write still waited until all of it fit in the output, so the player's video frames could still come late and stutter.

## 0.2.181

- Smoother video in players that play their sound and release their video frames from one thread (ExoPlayer/Media3
  apps: Smarter Purple TV, SmartTube and others). Such players write their audio without waiting
  (`WRITE_NON_BLOCKING`), but ATL's audio track made every write wait until all of it fit in the output, up to a quarter
  of a second when the output was full. Meanwhile the player released no video frames, then dropped them as late (about
  40% of a 1080p60 stream), and the TV's video pipeline was paused and restarted several times a second: the picture
  stuttered. A non-blocking write now takes what fits and returns at once, as on Android, and the audio output asks for
  sound in pieces of at most 50 ms instead of 250 ms (`ENV_ATL_AUDIO_PERIOD_MS=<ms>` sets it).

## 0.2.180

- Back from a video player no longer closes the app a few seconds later: ATL told the player that its video surface
  was gone only after the player had shut down, and the player then ended the whole app (mpvEx). A player's render
  thread that waits for its video area no longer spins at full CPU and hangs the app on a black screen.
- When a video ends, players that close with `finishAndRemoveTask()` go back to their list (mpvEx stayed on the
  finished video).
- The LG keyboard's Enter adds a new line in multi-line fields (mpvEx's mpv.conf) and the keyboard stays open; in a
  one-line field it runs the field's action (Search, Done, Go). Keys an editor gets through its keyboard connection
  now reach it (they were dropped).
- Extra logging is a switch on the manager page: it stays on for every start of the app, also after the TV restarts,
  until it is turned off. Apps installed before 0.2.180 get the new launcher when the switch is turned on (or with
  Reinstall).

## 0.2.179

- Sound on webOS 11.2 (HDHomeRun, Smarter Purple TV): 0.2.176 asked ALSA for its "pulse" output, but ALSA defines
  that only in configuration files webOS 11.2 does not have ("Unknown PCM pulse"), so the sound still went to the
  hardware device that plays nothing. ATL now defines the PulseAudio output itself. Without sound the player's clock
  stalled and it dropped video frames, which made the picture stutter too.
- Folder and file pickers no longer close the app: webOS minimizes the app's window under a picker, and that was
  taken for Home, so the app closed 3 s after the picker opened (mpvEx's folder choice).
- Apps can save through `ContentResolver.openOutputStream(uri, mode)`: it returned nothing, so mpvEx said "mpv.conf
  saved" but nothing was written.

## 0.2.178

- MPEG-2 video (HDHomeRun channels) is decoded by ATL in software: 0.2.176 sent it to the TV's media pipeline, which
  accepts an MPEG-2 stream but then refuses every frame of it, so the picture stayed black. Press Rebuild on the app in
  the manager (the video helper is part of each app).

## 0.2.177

- Apps start on TVs where the Java heap could not be reserved (webOS 4.4, LG C8): ART reserves 512 MB at start,
  which failed there ("Failed anonymous mmap ... 536870912: Cannot allocate memory"), so every app ended within
  3 s. ATL now uses the largest of 512, 384, 256 and 192 MB that fits; `ENV_ATL_HEAP_MB=<MB>` sets it.
- That start failure is no longer taken for a GPU failure: the launcher turned the GPU off for every such app
  ("can't use the GPU, using the CPU"). Press Reinstall on apps it turned off to turn the GPU on again.

## 0.2.176

- MPEG-2 video (broadcast TV: ATSC, DVB): apps get an MPEG-2 decoder (`video/mpeg2`), on the TV's hardware decoder
  when the video helper offers it, else in software. HDHomeRun played only the sound of MPEG-2 channels ("audio
  only", black picture). The video helper is part of each app: press Rebuild on the app in the manager.
- Sound on webOS 11.2: ATL opened ALSA's "default" output, which is PulseAudio on webOS 10 but the hardware device
  on webOS 11.2, where the audio was taken without being played (no sound, an underrun at every write, the player
  kept buffering). ATL now plays to PulseAudio directly when its socket is there.

## 0.2.175

- Players that change quality or stream no longer close (Smarter Purple TV on webOS 11.2, picking 1080p60): ALSA
  plays through a SIGIO handler, and when the player released its audio track the TV still sent a SIGIO, whose
  default action ended the app (signal 29). The launcher then took that for a GPU failure and turned the GPU off for
  the app (Reinstall turns it on again). Stray SIGIOs are now ignored.
- Sound on TVs where the PulseAudio socket is not at /var/run/pulse/native: the launcher looks for it in the other
  usual places and logs where it found it (`sound:` in the launcher log of a report). Without it, ALSA falls back to
  a hardware device that takes the audio without playing it: no sound and an underrun at every write (webOS 11.2).

## 0.2.174

- The low-memory close of 0.2.169-0.2.173 closed big apps while their screen of pictures loaded: free memory sat at
  45-50 MB for a while, which the TV survives (NetMirrorTV closed after about 10 posters, 0.2.168 showed them all).
  ATL now closes the app below 30 MB, or below the critical level (about 50 MB) only while free memory falls by
  20 MB or more within a second, the kind of burst after which the TV restarted. Tested: the catalogue loads and
  stays open at 46-50 MB free; pressing Play with too little memory still closes the app (71 MB gone within a
  second) and the TV stays on.

## 0.2.173

- 0.2.172 could make a 1.2 GB TV restart during a big app's video start: close to the low-memory close level it
  moved all of the app's memory to swap at once, the app took it straight back, and the TV thrashed (partly on its
  flash swap) for minutes until it restarted. That step is gone, and idle memory now goes only to the fast
  compressed swap (zram), not to the flash swap partitions. Tested: the app is closed at the low-memory level as in
  0.2.171 and the TV stays on.
- Apps that read `Application.mLoadedApk` by reflection work (WATCHED): the common WebView proxy helper walks
  `mLoadedApk.mReceivers`; it threw NoSuchFieldException, and the React Native app showed an error screen instead of
  its UI (the app then closed on Back).

## 0.2.172

- GPU drawing on TVs whose driver destroys its Wayland event queue too early (ARM Mali-G31 r17p0, webOS 8): the GPU
  check crashed in `wl_list_insert` (address 0xc, step glClear) and apps were drawn on the CPU. The driver destroys
  its queue while some of its objects are still on it and later creates new objects from them; the libwayland in
  ATL (1.23) leaves those objects with no queue, older versions did not. ATL now moves such objects to the default
  queue first, in the apps and in the GPU check. Tested with a program that does what the driver does: it crashed in
  the same place before and runs now.
- Video in sync with the sound in players that give no frame rate (NetMirrorTV, Media3): the TV's pipeline guessed
  one from the frame times and changed it during playback (60, 30, 24, 15 fps), and the picture fell up to 17 s
  behind the sound. An H.264 stream without a frame rate in its format now gets the one its stream header gives.
  When the picture still falls more than 1 s behind (the TV short of memory), the video helper catches up as after
  a seek instead of staying behind for the rest of the film. Tested: the error stayed under about 2 s and came back
  each time, before it grew to 13-17 s. The video helper is part of each app: Rebuild the app in the manager.
- Fewer low-memory closes when a video starts: ATL moves the app's idle memory to swap just before the video
  decoder opens (the TV's media pipeline then takes about 50 MB within a second or two), checks 5 times a second
  while memory is short, and moves all of the app's memory to swap at once close to the close level.

## 0.2.171

- Big apps fit in the memory of a 1.2 GB TV (NetMirrorTV now plays):
  - Each picture an app decoded was held twice: its pixels in memory and a GPU copy made by the renderer. Decoded
    pictures now live only on the GPU (about 15-20 MB more free memory with a screen of posters).
    `ENV_ATL_BITMAP_GL=0` turns this off.
  - Android TVs with 1-1.5 GB of RAM run these apps because Android moves the memory an app is not using into
    compressed swap long before it runs out. webOS has that swap too (zram, almost all free) but only uses it at the
    last moment, and starting a video took about 50 MB in 1.5 seconds, too fast for it, so ATL closed the app. ATL
    now moves the app's idle memory into swap while free memory is below 1/6 of the RAM. Tested: NetMirrorTV went
    from the catalogue to its player and played sound and hardware video to the end of the test, with 150-200 MB of
    its memory in swap and at least 64 MB always free (the video still falls behind the sound). `ENV_ATL_PAGEOUT=0` turns this off.
- `MediaCodec.setCallback` (asynchronous mode, used by ExoPlayer/Media3 on Android 12+) works: the player was stuck
  on its spinner and the video stayed black.
- The low-memory close message has clearer wording.

## 0.2.170

- The low-memory close of 0.2.169 came too late on a 1.2 GB TV: loading a screen of pictures used up the last
  35 MB in under a second and the TV restarted anyway (LG TVs restart when the memory runs out). ATL now closes the
  app below the critical level (about 50 MB, at least 48 MB) and checks 4 times a second while memory is short.
  Tested: the app was closed at 44 MB and the TV stayed on.

## 0.2.169

- Big apps on TVs with little free memory (a 1.2 GB TV has about 240 MB free with only Home open):
  - ATL told apps that memory was critical below about 100 MB free (1/12 of the RAM). A React Native app with rows
    of pictures sat below that all the time, its image loader dropped its pictures at every warning and the screen
    stayed blank or flickered (NetMirrorTV). The levels are now based on 1/24 of the RAM: critical below about
    50 MB on a 1.2 GB TV.
  - When the memory runs out, webOS restarts the whole TV. ATL now closes the app first, when less than about 35 MB
    stays free for 2 seconds, and shows a message. `ENV_ATL_LOWMEM_EXIT_MB=<MB>` in the app's settings changes the
    level, `0` turns it off.

## 0.2.168

- mpv-based players (mpvEx) decode video on the TV's hardware decoder: a video decoder's output format now has a
  colour format, as on Android; FFmpeg's MediaCodec decoder needs it and closed the hardware decoder right after
  starting it, so mpv decoded in software. In mpvEx set Settings > Advanced > mpv.conf to
  `vo=mediacodec_embed` and `hwdec=mediacodec` (mpv's default GPU output cannot show the TV's video plane). Tested:
  720p H.264 on the hardware decoder, about 30 frames per second, with sound.
- The picture-in-picture parameters of 0.2.167 are compiled in now (0.2.167 still had the generated stub).

## 0.2.167

- Buttons and check boxes in dialogs often needed several clicks (mpvEx's "Save" in Add Network Connection): while a
  button was held, a hover event from the pointer arrived and the app took it as another input device and dropped
  the click. No hover events are sent while a button is held now, as on Android. Events that had time 0 get the
  current time.
- mpvEx and other mpv-based players had no sound: mpv's Android audio output needs `AudioTrack.getLatency`, which was
  missing, and the fallback output (OpenSL ES) refused float samples. `getLatency` and `getBufferSizeInFrames` are
  there now; together with the float and 5.1 support of 0.2.166 the audio plays.
- Players that prepare picture-in-picture on start (mpvEx) stopped part of their start-up there: the parameters'
  builder returned nothing. It returns them now (picture-in-picture itself stays off on the TV).

## 0.2.166

- Live TV in HDHomeRun (#14): choosing a station gave a blank screen. Three things stood in the way, all fixed:
  - Web pages that call the app with a list (a JavaScript array, such as a station's stream URLs) now pass the list
    on. It arrived empty, so the player had nothing to play.
  - Players that ask for "a decoder for this video type" or read the name of the decoder they got now get one.
    Before, they got nothing, marked the decoder as broken and tried again for ever.
  - Sound in float samples and in 5.1/7.1 (what such players send on a TV) now plays, mixed down to stereo. It was
    silent before, and with no sound the picture never started either.
  Tested with a station stream: hardware video at about 29 fps, sound without underruns.

## 0.2.165

- Typing with the TV's on-screen keyboard: some of its keys send codes that are no characters, and they were typed
  into the field as "����" (seen in mpvEx and SmartTube). They are now ignored.

## 0.2.164

- Hardware video after a seek while playing: the new picture comes about 0.2 s after its time instead of about 1 s,
  with fewer dropped frames while it catches up. The decoder is now fed at most 0.3 s ahead (was 1 s); what it
  still holds from before the seek plays out first. Normal playback is unchanged on the TV this was tested on.

## 0.2.163

- OK on an item that has no click handler of its own now taps it the way a finger would, through the whole screen.
  React Native apps handle every tap at the top of the screen and find the item from where it was touched, so OK on
  their cards and buttons did nothing.

## 0.2.162

- React Native TV apps follow the remote: moving with the arrows now moves the app's own focus too, so OK opens the
  item that is shown as selected. The app was never told that the focus moved, so it kept its focus on the first
  item and OK did nothing.

## 0.2.161

- React Native apps show the content of their scrolling pages (a black page with only the side bar): a scroll view
  never learned its size, so the area it keeps its items in stayed empty and every item was left out. Scroll views
  also report scrolling to the app now, so items further down appear as they scroll in.

## 0.2.160

- Pictures drawn in perspective (cover flows, tilted cards) show: `Matrix.setPolyToPoly` was missing, so such
  screens stayed blank and the app ended after a while (issue #17). They look the same on the GPU and on the CPU.
- An error while an app draws a frame is logged and no longer ends the app at the next key press.
- Reinstall turns the GPU back on for an app that was moved to the CPU, and an app that ends because of such an
  error (a missing runtime function, a JNI error) is no longer moved to the CPU for it.

## 0.2.159

- Hardware video after a seek (SmartTube, CloudStream and other ExoPlayer apps): the frames a player decodes only to
  reach the seek target (up to a whole keyframe interval, often 2-5 s) were shown like normal frames, so after each
  seek the picture ran seconds behind and caught up over 10-20 s with dropped frames and stutter. They are now
  decoded without being shown, the first frame the player shows lands on its time, and the decoder is fed at most
  1 s ahead, so what it still holds from before the seek is short.

## 0.2.157

- React Native apps show their lists and scrolling pages: items a list keeps out of view until they scroll in
  (Android's default for React Native lists) were never put back, so pages stayed empty apart from fixed parts such
  as a side bar.

## 0.2.156

- Diagnostics: `ENV_ATL_VIEW_DUMP_AT=40,80` in an app's settings writes its screen's view tree to the app log at
  those seconds (positions, sizes, visibility, what is shown; for text only the length), for screens that stay
  empty on the TV.

## 0.2.155

- Rounded images show: image views that round their corners by painting the background colour around the image
  (React Native and many other apps) covered the whole image with that colour, so thumbnails showed as empty boxes
  and round pictures as black discs. Shapes now use the fill rule the app asks for, holes drawn the other way round
  stay open, and circles are drawn.

## 0.2.154 (not released: its manager build stopped at the display bridge check)

- Typing works in every text field of apps that draw their fields themselves (Compose apps such as mpvEx): after
  the first field, the TV keyboard opened and the cursor was in the next field, but no letter appeared.
- The TV keyboard's "delete to the end" no longer reaches the app as a delete of 4 GB of text, and characters
  outside the basic set (emoji) arrive intact.
- The app log notes each typing session and, for each piece of typed text, its length and whether it was plain
  text, other characters or broken characters (never the text itself), to find where odd characters come from.

## 0.2.153

- Web page apps on the TV's web engine: keys an app sends to its page arrive as a key press again, not only as a
  key release. In 0.2.152 the page rejected the press, so BACK in apps that turn it into their page's own back key
  (issue #10) did nothing.
- The manager and the apps wait up to 20 s for their display connection to start. On a TV short of memory it can
  take longer than the 4 s they waited, and the manager then failed to open with "no TV window (display bridge)".

## 0.2.152

- Text drawn by an app's own text layouts keeps the colours, sizes, bold, italic, underline and strikethrough the
  app gives parts of it. The runtime drew the whole text in one colour, so apps that set the text colour that way
  (all React Native apps do) showed black text, often unreadable on a dark background.
- Text an app lays out off its main thread uses the same font as the rest of the app, not a serif font.
- Web page apps on the TV's web engine: BACK on the page reaches the app as a real key press. Apps that handle BACK
  themselves (for example to send their page its own "back" key) go back a page instead of closing.
- Keys an app sends to its web page reach the page (issue #10).
- Web page apps whose page the app serves itself (pages at `https://appassets.androidplatform.net/` and similar
  addresses that exist only inside the app) load on the TV's web engine instead of showing the engine's error page
  (issue #14). Only the app's own web engine window can read these pages.
- The app log shows how audio output keeps up (audio written against the clock, how much is queued, underruns),
  to find out why some TVs play video without sound.
- Builds: the runtime build tries ATL's step again when the code converter crashes (it does now and then on
  GitHub's ARM machines).

## 0.2.151

- Apps whose screen stayed blank now draw their text: two of Android's text direction settings were
  missing from the runtime, so an app that asked for one got nothing back and every piece of text it
  tried to lay out failed.
- Apps that check the server's certificate themselves work again: the certificate chain reached the
  app's check in the wrong order (the certificate authority first), the app read it as the server's own
  certificate, and every HTTPS request failed ("verify problem on certificate") although the connection
  was good.
- Apps that pin certificate authorities (most large apps do) connect: Android hands such an app the
  validated chain up to and including the trusted root, and a pin on a root only matches with it there.
  The runtime returned the chain it was given, without the root, so every pin failed and the app
  showed its "check your connection" screen on a working network.

## 0.2.150

- webOS 4.x: the manager's uninstall marker and the cleanup helper run there too. Their services used JavaScript
  that webOS 4's Node.js (0.12) cannot read, so removing the manager left its Android apps behind on those TVs.
- The IPK's files are stored the way webOS's own packager stores them (without a leading `./`), so tools that read
  an IPK by its file names find them.

## 0.2.149

- Video in SmarterPurpleTV (and other web page apps that start the app's player from the page) plays on the TV
  engine (issue #10): a JavaScript `undefined` handed to the app now arrives as on Android (the text "undefined"),
  not as nothing, which made the app's player start fail ("NullPointerException: uriString") and the stream stay
  black. Press **Reinstall** on the app after the update.

## 0.2.148

- Compose apps that read the remote in their Activity (Klangbild, issue #15): OK and a long OK work. With nothing
  focusable on screen, the full-window Compose view took the OK key-down, so the app saw only the key-up and
  ignored it. As on Android, the app now gets OK first when nothing is focused in the Compose view.

## 0.2.147

- WebView apps on the TV's web engine: the app's report shows which calls the web page makes into the app (how
  such apps start their video player), to find why SmarterPurpleTV's streams stay black on webOS 11.2 (issue #10).

## 0.2.146

- Apps that act on a key when it is released, or on a long press, work with the remote (Klangbild, issue #15: OK
  did nothing and holding OK did not open its settings): keys now reach the app with Android's key tracking, and
  holding a key gives the app its long press.

## 0.2.145

- WebView apps on webOS 11.2 work (SmarterPurpleTV tested on an OLED C5, issue #10, likely also HDHomeRun, #14):
  webOS 11.2 hid the app as soon as its web page window carried the app's id. The page window now has no app id
  there, so the page shows and the remote works. Press **Reinstall** on your WebView apps after the update.
  (The 0.2.142 test build found this setting by itself; it now applies without a test.)

## 0.2.144

- TVs where the GPU window check fails (Mali-G31 with an older driver, issue #12): the check now records each
  step, where it crashed, the driver's own buffer protocol, the window bridge's log, and the same check straight
  on LG's compositor (as Kodi, Moonlight and other homebrew apps draw). "Report for all apps" shows it in
  `manager/gpu.txt`. Drawing decisions are unchanged.

## 0.2.143

- React Native apps no longer hang after text is typed into a field (NetMirrorTV, issue #12): Android's text
  type Editable also offers the span methods of Spannable (getSpanFlags and others), and ATL's did not, so React
  Native's text field failed each time it updated its text.

## 0.2.142

- Test build for webOS 11.2 (issue #10): the app finds the web page window setting webOS 11.2 accepts by itself.
  Each start tries the next of 8 settings; when webOS hides the app within a few seconds, the app starts again
  with the next one, and the first that stays on screen is kept. The results are in the app's report
  (`webview-window-test.txt`). Other webOS versions are unchanged.

## 0.2.141

- Apps whose native libraries Android loads straight from the APK (`android:extractNativeLibs="false"`, most new
  apps) see the same library names as on Android (`<apk>!/lib/armeabi-v7a/<name>`). Tata Play Smart's app
  protection looked for its APK through those names, opened a small library instead and crashed at start. Press
  **Reinstall** on such apps after the update.

## 0.2.140

- Typing into text fields of React Native apps works (NetMirrorTV and others, issue #12): ATL's text field told an
  app's text watchers about a change without first telling them what the text was before, as Android does. React
  Native checks that and stopped the app at the first typed character. Text watchers now get the old text, the
  changed range and the new text, in Android's order.

## 0.2.139

- Test build for webOS 11.2 (issue #10): 11.2 hides the app as soon as the web page's window joins it. The web
  engine helper's window type, app id and surface group can be switched per app with `ENV_` lines in the app's
  `run/settings.conf`: `ATLCBE_WINDOW_TYPE=card|overlay|popup|floating|none`, `ATLCBE_WINDOW_APPID=<id>|none`,
  `ATLCBE_GROUP=0`. Without them it behaves as 0.2.138.

## 0.2.138

- webOS 11.2: apps start again after a Reinstall (issue #10). Since 0.2.133 every app carried LG's jail file for
  the TV's webOS version (for USB storage), and 11.2's made LG's jailer fail ("copyFile failed"): the app went back
  to Home right after its splash. Apps now carry LG's jail file only on webOS versions it was tested on (10.x,
  11.0); elsewhere they run without it and the move to USB stays off. Press **Reinstall** on your apps after the
  update.
- WebViews on webOS 11.2: the web engine helper knows 11.2's engine (Chrome 132), from a report of 0.2.137. Its
  start-up callback table has two functions (one before), which crashed the helper on 0.2.134 and older ("helper
  exited with 139", issues #10 and #14); video inside web pages uses 11.2's slots.

## 0.2.137

- WebViews on webOS 11 (and other versions ATL has no engine layout for): apps such as HDHomeRun and
  SmarterPurpleTV showed a black screen because the TV web engine helper crashed ("helper exited with 139", issues
  #14 and #10). This version does not fix that yet; it makes the app's report hold what the fix needs. After the
  update, press **Reinstall** on the app in the manager page (it gets the new web engine helper), open the app
  once, then send its report (**Get report**):
  - `webview-engine-layout.txt`: the TV web engine's class layouts, read from the TV's own engine libraries (only
    library symbol names, nothing about you)
  - `webview-helper.log`: each start-up step, a check of the engine against the layout ATL used, and on a crash
    where it happened (signal, thread, code addresses with their library offsets and names)
- The helper's logs no longer grow without bound (the last 256 KB are kept). Extra logging adds the web engine's
  own info logs.

## 0.2.134

- Films with Dolby (AC-3, E-AC-3), DTS or TrueHD sound play with sound: ATL decodes them (and FLAC, Vorbis, MP2,
  ALAC) through FFmpeg and downmixes 5.1/7.1 to stereo. Only AAC, MP3 and Opus were offered, so players such as
  CloudStream played those films silently.
- Apps with AndroidX transitions (CloudStream and others) no longer hit an error at each animated screen change:
  View.getWindowId() returns the view's window, as on Android

## 0.2.133

- USB storage on every webOS version: the manager now knows LG's signed jail files for webOS 3 to 12 (it trusted
  only webOS 10.3's, so the page said "no verified jail files ... the LG download failed" on other TVs)
- Mali GPUs, second part: ARM's driver also hands frames over through its own buffer protocol
  (mali_buffer_sharing), and the window bridge dropped that buffer's file descriptor too. LG's compositor refused
  the frame, so apps on Mali TVs fell back to the CPU (seen on a 2025 QNED, Mali-G57). Apps that were moved to the
  CPU need to be added again to use the GPU.
- No sound after pause and resume (issue #13): AudioTrack.flush() works as on Android, so players that time their
  audio by the playback position (Sendspin players such as Klangbild, ExoPlayer after a seek) play again

## 0.2.132

- TVs with a Mali GPU (many LG models, webOS 5 to 11): apps can draw with the GPU. ARM's Mali driver hands its
  frames to the TV as dma-buf buffers, and ATL's window bridge dropped the buffer's file descriptor on the way, so
  LG's compositor closed the window at the first frame ("Error flushing display: Invalid argument", issues #9 and #10)
- App reports include the TV web engine's logs (why a WebView did not start)
- New runtime: faster app starts, closer to Android (SmartTube's first screen 8.8 s -> 6.0 s, Zoomi's 10.4 s ->
  5.9 s on an LG webOS 10.3 TV). App classes load in ART's native path, as on Android; debug logging is off unless
  asked for; APK resources open without a second signature check.
- React Native apps (NetMirror and others) no longer stay on a blank or white screen (issue #12): the TLS
  certificate store is read once and buffered, so the image library is ready before the first screen

## 0.2.131

- LG C1 and other webOS 5/6 TVs with a Mali GPU (issue #9): apps no longer die at their first frame with "Error
  flushing display: Invalid argument". A driver that only has a default display gets the same window check as
  other Mali TVs, which uses the TV's own wayland-egl.
- An app that fails on the GPU within a minute now starts again by itself without the GPU, and stays that way
  (adding the app again turns the GPU back on). Before, you had to open it again yourself.
- Apps added as a bundle (.apks, .xapk, .apkm) keep their META-INF/ files (only the old signature is dropped).
  Apps that find their parts through Java's ServiceLoader no longer stop at start: GeForce NOW ended after 7 s
  with "No GrpcSenderProvider found". Add such apps again to get the fix.
- Same runtime as 0.2.125

## 0.2.130

- TVs with a Mali GPU: Android apps no longer close at once. ATL checks the GPU the way an app draws, finding the
  TV's own driver libraries and display as WebOS Chromium does. It uses the GPU when that works and draws on the CPU
  otherwise. An app that crashes on the GPU within a minute draws on the CPU from its next start. Apps added
  before 0.2.130 draw on the CPU on these TVs until they are added again.
- "Report for all apps" includes every app's last logs, so one report covers everything
- Opening another app right after ATL WebOS is no longer reported as "could not open"
- Same runtime as 0.2.125

## 0.2.129

- When ATL WebOS can't open, its phone page stays up for 10 minutes, and the message on the TV gives its address
  and PIN, so you can get a problem report without the TV window
- The message names what the TV's display did (for example "compositor closed") instead of only "code 0"
- The GPU check in problem reports now finds Mali GPUs (it looked for the TV's display in the wrong place)
- Same runtime as 0.2.125

## 0.2.128

- Some TVs start apps with a broken LD_PRELOAD setting: the manager now clears it. Its harmless "cannot be
  preloaded" warning no longer hides the real error in the message ATL WebOS shows when it can't open.
- Same runtime as 0.2.125

## 0.2.127

- The ATL WebOS window draws without the TV's GPU. On some TVs (a 2025 QNED on webOS 10.3.2) the GPU path closed
  the window at once with "Error flushing display: Invalid argument".
- Problem reports name the TV's chip and GPU (what the GPU check found), to fix apps on other GPUs such as Mali
- Same runtime as 0.2.125

## 0.2.126

- When ATL WebOS can't open, a message on the TV now says why (a crash, a missing file, the TV window not
  starting). Please put that message in your GitHub issue.
- Same runtime as 0.2.125

## 0.2.125

First release without root. Runs in Developer Mode; each Android app becomes its own webOS app.

- Android TV style D-pad focus, or the Magic Remote pointer; BACK works in every app
- Hardware video through LG's decoder, GPU drawing, WebViews on the TV's own web engine
- Apps added from your phone (.apk, .apks, .xapk, .apkm); app data can move to USB
- Faster starts: the web engine starts only when an app shows a page, and the manager prepares apps again after
  an update
- Clean uninstall: removing the manager removes its Android apps
- One-tap problem reports (see REPORTING.md)
