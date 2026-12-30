# Changes

Release notes: the section of a version is the text of its GitHub release.

## 0.2.267

A version for testing. Most of its new parts have run only without a TV so far, so please report how it goes. Everything from 0.2.263 to 0.2.266 is in it as well, such as web pages inside apps on webOS 3.

- **Saved games and settings.** Some older games and apps thought that they had saved, but nothing was in the file. Settings were gone after a restart, and a new game could not be opened. They now save.
- **Signing in on a web page.** An app that opens a sign-in page now gets the session from it, so signing in no longer fails at the last step. This does not work on webOS 3 yet.
- **Vorbis sound.** An app closed when it played a WebM or OGG file with this kind of sound. The file now plays.
- **A smoother start on TVs with 2 GB of memory or more.** More of an app is compiled ahead of time there. That takes a few seconds once for each app, and some storage. **Startup** on an app's page switches it back to **Normal**.

## 0.2.266

A version for testing. Its new parts have run only without a TV so far, so please report how it goes.

- **Games keep their picture.** When a game opened a text field, for a chat for example, its picture was gone. It now stays, and what is typed arrives.
- **Held arrow keys stop.** After a long press an app did not learn that the key was let go, so a game went on moving. It does now.
- **Sound at the right speed.** Apps that ask for stereo in an old way got a single channel, and the sound was slow and too low.
- **Saved games and settings.** Apps that use fixed folder names such as `/sdcard` or `/storage/emulated/0` find their own storage folder there and can save in it.
- **Remote control.** More buttons and text fields react to the keys an app has its own use for. In apps made with Jetpack Compose, the arrows go on from the item that was selected when a list changes.
- **Popups.** They open where the app wants them, and without a light box that the app did not ask for.
- **Web pages inside apps.** A link that opens a new window no longer ends the page, and some sign-in pages no longer load for ever.
- **Smoother apps.** Apps made with Jetpack Compose draw only what changed, and the first key press after a pause is quicker.
- **webOS 3: web pages inside apps**, as in the experimental versions 0.2.263 to 0.2.265. On these TVs open ATL WebOS once after the update and leave it open for a minute.

## 0.2.265

An experimental version for TVs with webOS 3. It takes the place of 0.2.264. On newer TVs there is no reason to install it.

- **webOS 3: the next page is visible.** After a page was closed, the next one loaded but had no size, so nothing was to be seen. webOS 3 does not answer some of the messages an app's window sends, and the window waited for them for ever. ATL WebOS now takes care of these answers itself. This is tested only without a TV so far, so please report how it goes.

## 0.2.264

An experimental version for TVs with webOS 3. It takes the place of 0.2.263, which should not be used any more. On newer TVs there is no reason to install it.

- **webOS 3: web pages inside apps.** Sign-in and help pages stayed empty, because webOS 3 had no web engine that ATL WebOS could use. The TV's own browser now shows them, through a small web app that ATL WebOS installs by itself. The first test on a TV with webOS 3.9 went well: the page, BACK and Home work.
- **webOS 3: the next page.** After a page was closed, the app could not open another one until it was started again. The next page should now open. This is tested only without a TV so far, so please report how it goes.
- **webOS 3: safer pages.** In 0.2.263 a page inside an app could read other sites with what you were signed in to there, and some of the app's own files. That is closed. This part comes with the small web app, so open ATL WebOS once after the update.

## 0.2.263

An experimental version for TVs with webOS 3. On newer TVs there is no reason to install it.

- **webOS 3: web pages inside apps.** Sign-in and help pages stayed empty, and apps that load something in a hidden page waited for it for ever, because webOS 3 had no web engine that ATL WebOS could use. The TV's own browser now shows these pages, through a small web app that ATL WebOS installs by itself. It is tested only without a TV so far, so please report how it goes.
- **Media files.** Apps that read a part of a file, or read with a buffer that is too small, get the right data or an error, as on Android.

## 0.2.262

- **webOS 3.4 with a PowerVR graphics chip.** The picture was garbled, because the graphics driver refused the programs that draw it. It should now be right, still drawn by the graphics chip. If a driver refuses them on another TV, the app starts again without the graphics chip.
- **webOS 3: Flutter, Unity and other OpenGL apps.** They closed with their first picture and should now stay open.
- **webOS 3: hardware video.** Videos started five seconds late and the processor decoded them. They now use LG's own player, without a switch. If it does not work on a TV, the video goes on in software. webOS 3 is still not officially supported, so reports from such TVs help.
- **webOS 3: removing apps.** A removed app stayed in the list with "remove failed", and later could not be installed again. Both are fixed.
- **webOS 4: small videos on TVs below full HD.** A video that does not fill the screen should now be at its right place and size.
- **Smoother apps that need less memory.** Apps made with Jetpack Compose draw faster. Moving shapes and texts no longer take more and more memory while an app runs.
- **The screen stays on when an app asks for it.** The TV's screen saver no longer comes up over games and slide shows.
- **Apps know the TV better.** They see its real volume, sound output, USB devices and network connection, and they notice when the network goes away and comes back. They also get exact answers about which videos the TV can play.
- **Two new switches on an app's page.** One allows videos above full HD, the other the microphone. Both are off by default.

## 0.2.261

- **webOS 7 with a PowerVR graphics chip.** Apps closed with their first picture there. They should now stay open.
- **webOS 3.** On some TVs only the start picture came and then everything closed. ATL WebOS and its apps should now start there, and secure connections work. With hardware video switched on, the sound now plays through the app's own output. webOS 3 is still not officially supported, so reports from such TVs help.
- **webOS 4.5: apps made of web pages.** They found no usable web engine on that version and now open.
- **Videos.** A video opened right after another one with a different kind of sound had no picture. It now plays. A video without sound starts at once and loses fewer frames in its first seconds.
- **Smoother apps.** Apps made with Jetpack Compose drew their whole screen again for every frame. They now draw only what changed, in step with the screen.
- **Remote control.** Text fields, switches, sliders and drop-down lists can be reached and used with the arrow keys and OK, and the focus stays in its place when the selected item goes away.
- **Music players.** Fixed a crash when a song starts, a leak with every song, and prepared songs that played silently.
- **Fewer apps that wait for ever or close by themselves.** An app whose ads cannot load goes on to the video, and small memory errors that Android forgives no longer end an app.
- **Secure connections.** Fewer servers are refused, because their certificates are checked as on Android.
- **Less memory and faster installs.** An app's icon no longer stays in memory while the app runs, and apps with large resource files are read much faster.

## 0.2.260

- **A smaller download, and more free storage.** The package is about 10 MB smaller, on the TV too. Apps you install from now on take less room as well, because their code is stored once instead of twice: about a fifth less over the apps we tried. For an app you already have, install its APK again.
- **Faster installs.** An app's icon and start picture are made about ten times faster. In our tests that saved one to two seconds for most apps, and more for apps with a very large icon.
- **Less work and memory for pictures.** Pictures are decoded at the size an app asks for, not larger. An app that only shows a still screen no longer keeps the processor busy for the frame around the selected item.
- **Fewer apps that close by themselves.** An app that reads the TV's ID the old way, or that uses an animation without a name, no longer closes.
- **webOS 3: sound.** Apps were silent on TVs with the old sound server. Hardware video is prepared there but off by default. webOS 3 is still not officially supported.

## 0.2.259

- **Much less work for the processor while some apps play.** Apps that load over the network with Google's Cronet library kept several threads busy for nothing: a wait with a time limit ended at once and started again, about 20,000 times a second. In a video app on our test TV, playing took between one and a half and two processor cores. It now takes less than half of one.

## 0.2.258

- **Some apps with ads no longer close shortly after their start.** ATL WebOS prepares an app's code when you install it. For some apps this went wrong: they closed as soon as they asked for the advertising ID. Apps you have installed are prepared again after the update.
- **Newer apps that ask for the TV's chip start.** Android answers "unknown" when there is no value, ATL WebOS gave none, and some apps closed at once.
- **webOS 3: apps are installed completely.** The installer there left out the files that start an app. webOS 3 is still not officially supported.

## 0.2.257

- **Animations come to their end.** An animation that was reversed or moved while it ran stood still and kept the processor busy, and so did the one for the focused card in Android TV apps, which 0.2.256 started. They now run and stop as on Android. The card itself is not zoomed yet: ATL WebOS cannot scale views.

## 0.2.256

- **Animation of the focused card, not finished.** Many Android TV apps animate the card you are on. That animation now starts, but it stands still and keeps the processor busy. In 0.2.257 it runs and stops.
- **Fewer apps that close by themselves.** Some calls in menus, dialogs, scrolling lists and password fields closed the app, although Android does nothing special there.
- **Secure connections in more apps.** Apps that ask Android for its list of trusted certificates got an empty one, and could refuse every connection. They now get the full list.
- **Apps on a USB drive.** Moving an app to a FAT or exFAT drive works, the original is removed only when the copy is complete, and the app is found again when the drive comes back under another name.
- **Installing.** Bundles with a `universal.apk` are accepted, an APK that holds other APKs is no longer taken for a bundle, and an apostrophe in an app's name no longer breaks Reinstall and Uninstall.
- **Long sessions and the Home button.** Files of old GPU pictures stayed open while an app ran; they are closed now. An app you came back to is no longer closed at once by the next press of Home.

## 0.2.255

- **Settings can be saved on every TV.** On a TV with webOS 4.10, changing an app's setting failed with "Permission denied", because ATL WebOS may not write into the app's folder there. The setting is now kept in its own folder, and the app takes it over at its next start. The same goes for Extra logging and for another try with the GPU. If the page asks for it, tap Reinstall on the app once.
- **Reports show more.** A report names the owner and the permissions of an app's folders, which such a problem needs.

## 0.2.254

- **Less memory in apps that draw their own pictures.** Pictures an app had already dropped stayed in memory, up to 256 of them. A music visualiser grew to 690 MB within a minute; it now stays below 450 MB.
- **Fewer crashes in apps with native code.** Android hands out memory at addresses divisible by 16, ATL only by 8. An app that relies on it could close at the start.
- **Sound in more apps.** Native audio engines that send float samples were refused and stayed silent.
- **Pictures that apps draw themselves appear.** Visualisers, emulators and picture filters showed an empty picture.
- **Apps made with Jetpack Compose show more of their content.** Pictures and texts embedded in them could be missing, and fading edges and loading placeholders left see-through bands.
- **Text is complete.** The last letters of a text could be cut off, and words lost their own colours.
- **Bold and italic text.** Headings in many apps were shown in normal weight.
- **Complete dialogs.** A message that opens together with the app got a quarter of the screen, and its buttons could be missing.
- **Dialogs stay visible.** The app behind a full-screen dialog could draw over it.

## 0.2.253

- **Hidden animations no longer slow an app down.** A loading animation that went on behind the finished page redrew the whole screen about 70 times a second and kept one CPU core busy.
- **Pictures fill their cards.** In apps that reuse the memory of earlier pictures, some covers filled only a corner of their card or did not appear.
- **Smoother lists and animations.** Only the parts of the screen that changed are drawn again. On one TV a list with small animations went from 18 to 33 frames a second, with less work for the CPU.
- **Sound and pictures take less CPU time.** Sound decodes 4 to 25 times as fast, JPEG and WebP pictures twice as fast and PNG a third faster.
- **A smaller package:** 94 MB to download and 205 MB installed, instead of 114 and 256 MB. Files that nothing on the TV reads are left out.

## 0.2.252

- **Video fills the screen when a player grows.** A player that draws the video itself and goes from a small view to full screen kept the small size inside. The picture was zoomed into a corner or, with the TV's decoder, black. Other apps that draw with OpenGL and change the size of their view are fixed too.

## 0.2.251

- **Apps start on TVs with little free memory.** On older webOS versions (seen on webOS 4), every app could close within a second of opening. Android reserves 512 MB for each app, and the older kernel refused that when less was free, although the app never needs all of it.
- **Get report and Copy summary answer at once.** After a crash that filled the log with one repeated line, they took so long that nothing seemed to happen, and the cause was missing. Repeated lines are now counted instead of listed, the page says that it is working, and an error names its reason.
- **The phone page gets a second try.** When it stops right after opening ATL WebOS, it is started once more before the TV shows an error.
- **A message instead of a silent close.** An app that cannot write to its own folder now says so on the TV and asks for a restart.

## 0.2.250

- **Players with their own video engine use the TV's decoder.** They decoded on the CPU: full HD stuttered, and 4K played sound without a picture. The TV now shows the video, with the player's subtitles on top.
- **No skipped pictures in native players.** Pictures that a player shows without giving a time were treated as not shown.
- **Dolby Vision.** On TVs that support it, apps can play Dolby Vision video (profiles 5 and 8) as Dolby Vision. Video from UHD Blu-ray (profile 7) plays as HDR10, also on HDR TVs without Dolby Vision. Profiles 5 and 7 had no picture in most players.

## 0.2.249

- **Closing a video no longer freezes the app.** Players that bring their own video engine could lock up together with their screen when a video was closed.
- **Closed videos and games give their memory back.** Each one drawn with OpenGL kept up to 60 MB until the app itself was closed. On TVs with little address space the app ended after some of them.
- **No freeze without sound output.** When the TV gave ATL no sound device, a player that sends a lot of sound at once could hang.
- **Players with their own video engine show the picture.** With hardware decoding on, some stayed black for half a minute and then closed. They now start at once and decode such a video themselves.

## 0.2.248

- **Video shows without the hardware decoder.** In some apps, video that the TV decodes in software, and OpenGL content, stayed black. It is now drawn.
- **Apps use less memory.** ATL kept a second full copy of every native library an app loaded. Apps with large libraries now need up to half as much memory of their own after the start.
- **No false error when ATL WebOS closes.** Opening an app or pressing Back within seconds of opening ATL WebOS no longer shows "could not open: the TV closed the window at once".
- **Players that draw video themselves no longer crash.** Some closed at the first picture of a video that the TV did not decode in hardware.
- **Install from a Downloader code.** The link field on the phone page also takes a Downloader code. It shows where the code leads and downloads only after you confirm. A link to a web page now says so instead of failing with "not an APK".
- **Adding apps from the phone is more reliable.** Install no longer stays off after ATL WebOS prepared apps in the background, and phones that greyed out `.apk` files in the file picker can now choose them.
- **One bad start no longer takes the GPU away from an app.** An app that closed early was moved to drawing on the CPU for good, even when the GPU was not the cause. Now only a graphics failure counts, the next start tries the GPU again, and only a second failure in a row turns it off. An update of ATL WebOS or of the TV gives the GPU another try, so apps that were moved to the CPU earlier can recover.
- **Large apps fit on TVs with little address space.** Some TVs (seen on webOS 6) give an app only 2 GB of addresses, and ATL reserved half of them for Java. A large app could close when it opened its own video player.

## 0.2.247

- **The remote reaches lists that open over a screen.** In some apps, opening a list or details panel over a grid left the remote moving through the hidden grid behind it. The new list now takes the focus.

## 0.2.246

- **Hardware video on webOS 4.** On webOS 4.x TVs, apps' videos now play on the TV's own decoder through LG's video plane for that version.
- **The picture updates when a video starts or stops.** In some apps the screen kept showing the old picture, or a black area, until something else on screen changed.

## 0.2.245

- **Apps no longer freeze while saving pictures.** An app that saved or compressed a picture on a background thread could lock up together with its screen. Pictures are now kept where both threads can read them, which also lowers the memory peak of image-heavy apps.
- **Sounds play to the end and restart correctly.** An app's sound position could stop short of the end, so apps waiting for a sound to finish never saw it finish, and a restarted sound kept its old position. Very short sounds (under 100 ms), which could stay silent, now play.

## 0.2.244

- **Installing uses much less memory.** The manager writes an app's package to storage as it builds it, instead of building it in memory first. On a 1.2 GB TV, installing a large app now peaks at about 36–76 MB instead of up to 200 MB.
- **Installs report what really happened.** A reinstall that failed is no longer shown as installed, an upload that was cut off is refused before it is installed, and the manager no longer leaves temporary files behind after a failed or busy upload.
- **More split bundles install.** Bundles made with bundletool (`.apks` with `splits/base-master.apk`) now use the right base package, and bundles without native code no longer count as 64-bit only.
- **A move to USB that fails halfway is undone,** so the app stays complete on internal storage.
- **Android TV apps start full screen.** They open at 1920×1080 from the first frame, so their first dialogs are no longer laid out for a smaller window. Reinstall an app to get this.
- **More H.264 video plays in hardware,** and apps that decode video into memory instead of onto the screen now get their frames.
- **Sound and video keep playing when memory runs low.** Before, a failed allocation could throw away all the audio waiting to be played.
- **More apps with native libraries start.** Libraries with a read-only part after their data part no longer crash when they load.
- **The Screen on GPU light is right on more Mali TVs.** On TVs whose GPU driver has only its default display, the light showed red although apps drew on the GPU.
- An app that opens a web page with extra headers no longer closes on a TV without a web engine.
- On rooted TVs, the manager keeps the compiled code of apps that an optional USB store has moved, so they don't compile again at every start.

## 0.2.239

- **Android apps can see your USB drive.** Apps that offer to save downloads or open media on removable storage now list each USB drive the TV has mounted, next to internal storage. A read-only drive shows as read-only, and a drive plugged in later appears the next time the app looks. ATL mounts nothing and changes no permissions: an app sees only what webOS already lets it read.
- **The manager leaves apps moved by a rooted USB store alone.** On rooted TVs, an optional root tool can move an app's APK and data to a USB drive. The manager now recognises such apps. It doesn't move, uninstall or repackage them, and it hands a new APK for them to that tool to apply. Nothing changes on TVs without it.

## 0.2.238

- **Native apps that read the device configuration start.** Apps written in native code (Rust apps, for example) ask Android for the device's configuration at start. ATL gave them nothing, so they crashed before drawing. They now get the same locale, screen size, density, orientation and TV settings as other apps.
- **Taps land where you press in native apps.** These apps read the touch position in a way ATL answered with 0, so every tap hit the top-left corner.
- **Typing works in native apps:** capital letters, `:` and the other shifted punctuation now come through, so you can type a URL.
- **Apps that draw only when something changes show their latest frame.** Before, the last frame could be missed (typed text not appearing, for example), and long use could stall such an app's drawing.
- Native libraries that load a small embedded piece of Java code at start no longer crash.

## 0.2.237

- **Uninstalling ATL WebOS removes its apps on more webOS versions.** On webOS 4.x the cleanup helper stopped a fraction of a second after it started, before the TV's database answered, so no app was removed. On webOS 11.2 the manager's own marker service stopped the same way before it saved its marker, so the cleanup was never set up. Both now stay running until each answer arrives (at most 30 seconds). The manager also no longer logs that the cleanup is set up when every try failed. Tested on webOS 4.4, 4.10, 8.4, 9.2 and 11.2. Opening the manager once updates the helper.
- **An app that fails while starting stops with its own error.** When an app failed as it was being created, ATL went on and ART then crashed the process, which hid the app's real error. ATL now stops the app at once, and its report shows the actual error.

## 0.2.236

- **No white border over video.** Some apps play video behind a transparent view that fills the whole screen. When that view had the focus, the D-pad outline was drawn around the whole screen, and it showed as a white border over the video. The outline is now hidden when it would go around the whole window, and it comes back as soon as the focus moves to a button or a smaller view.

## 0.2.235

- **Uninstalling ATL WebOS removes all its Android apps.** The cleanup helper stopped after the first app: webOS ended it a few seconds after it started, while it was still checking that the first app was gone. The helper now keeps itself running until it has gone through every app. It also checks with the app list webOS lets it read, so it can tell when an app is gone and remove itself at the end. Before, every check failed, and the helper stayed installed. If a pass stops early, for example because the TV switched off, the helper finishes within the hour. Opening the manager once updates the helper.

## 0.2.234

- **Up and Down work on screens with rows of cards.** Many TV apps move between their rows themselves when you press Up or Down. When the row they picked couldn't take the focus yet, the key did nothing, so Up or Down seemed broken on those screens. The focus now goes to the next row in that direction instead, and a row that is only partly on screen scrolls into view.

## 0.2.233

- **The uninstall cleanup keeps its app list up to date.** Since 0.2.232 the helper saved its list the first time, but every later save failed, because webOS's database replaces an entry only when it is told the entry's current revision. The helper now reads that revision first, so the list follows every app you add or remove.

## 0.2.232

- **The manager stays open on Mali TVs.** At every start, the manager tested the GPU, and on TVs whose GPU driver needs a window to draw (Mali), that test opened a small window of its own. When the test window closed while the manager's window was up, webOS closed the manager within a second, often several times in a row. The manager no longer opens a test window. On those TVs, **Screen on GPU** now shows the result of the GPU check that each Android app runs when it starts.
- **The uninstall cleanup saves its app list again.** The cleanup helper's database entry had an ID longer than webOS's database allows, so it never saved which apps to remove, on any TV. It only knew them from the apps folder. Opening the manager once updates the helper.

## 0.2.231

- **Each Android app keeps its data private.** At its next start, an app moves its data and home folder into its own `run/private` folder, which only that app can open, and its WebView's cookies and storage get the same protection. webOS opens all developer storage to every developer app each time the TV starts, so each app closes its folder again when it starts. Between a TV restart and the app's next start, its data is not protected, and other developer apps can still change ATL WebOS's own program files: only install apps you trust.
- **The manager's PIN can only be read by the manager.** Before, other apps on the TV could read the current PIN.
- The manager updates older apps' launchers as soon as it starts. If an app's data can't be moved, the app doesn't start, and its files stay where they were.

## 0.2.230

- The TV screen's header is larger, so the logo, name and subtitle line up with the status lights on the right, and the version shows as a chip next to the name.

## 0.2.229

- **Drawing has two choices: Standard and Skia.** Skia draws on the GPU when it can and on the CPU when it can't, so the separate Skia (CPU) choice is gone. Apps set to it draw as Skia from their next start. Choosing Skia again retries the GPU after it failed.
- **Get report** and **Copy summary** sit side by side on an app's card, like Reinstall and Uninstall.
- The manager page is shorter: the explanations under Startup and CPU buffers moved to the README's new **Per-app settings** section, and the PIN page only says the connection is not encrypted.

## 0.2.228

- **No red and blue frames over apps.** ATL told apps that Android's "Show layout bounds" developer option was on. Compose apps made for Android 11 and newer then drew a frame around every element on screen. Views now report it off, as on a normal Android device.

## 0.2.227

- **Bundles keep their screen-density resources.** A `.apks`, `.xapk` or `.apkm` upload now installs its density split (xhdpi for the TV, or the nearest one) next to the app, and ATL loads both. Apps whose images are only in that split no longer stop with a missing-resource error. Reinstall keeps the split. Apps already installed from a bundle get it when you upload the bundle again.
- **System properties agree with each other.** Native code that lists the TV's Android properties, or reads them through a property handle, now gets the same values as a direct read. Before, it saw no properties at all, and an app with a device-fingerprinting library crashed a few seconds after start.

## 0.2.226

- The manager's PIN limit holds when several PIN attempts arrive at once: checking the lock, comparing the PIN and counting a wrong one are one step, so no more than 5 wrong PINs are tried before PIN entry locks for 10 minutes. A counter file that can't be read locks PIN entry, and if the count can't be saved, the limit still holds until the manager closes.

## 0.2.225

- Includes the GPU, memory, package and startup changes from 0.2.224. Focus mode is the default. An unhandled Red button switches to Cursor and Red returns to Focus.
- Follow a key release when a button loses focus. Clear pressed state when focus changes. Report touch mode to the active view tree on click and leave it on a navigation key.
- Forward unhandled transport keys to an active media session. Send keyboard requests directly to the input bridge. Guard hover exit before the first touch.
- Use Drawing → Skia GPU to retry a GPU fallback. Leave Startup on Normal for smaller caches. Optimize uses more storage and may increase RAM use.

## 0.2.224

- Arrows default to Focus. Use Movement → Cursor for apps that need a mouse. In Focus mode the app gets Red and Channel/Page keys first. If ignored, Red switches to Cursor and Channel/Page scroll. Red returns to Focus. Real pointer movement can take over sooner.
- Shared key timing and repeat counts, paced held arrows, fewer duplicate focus moves and OK clicks, long-click handling, mouse hover and two-axis scroll. Back supports registered activity callbacks. Input traces and GPU diagnostics are under Extra logging.
- Skia GPU stays the default. Selecting it again retries a previous GPU fallback. TVs without a usable driver retain software drawing. Removed startup GPU diagnostic flushes and reduced memory polling work.
- Startup → Optimize recompiles compatible internal apps with their startup profile. Close the app first and wait for the manager to finish preparing it. This may increase memory and storage use. Normal restores regular compilation. CPU buffers → Low RAM trades software scrolling speed for memory.
- Smaller package through compression and sharing identical files.

## 0.2.222

- **The new A/V pipeline is the default for every app.** An app's sound now goes into the TV's video pipeline with
  the picture, on one clock (Mode B), unless the app is set to Old on its card. Apps already set to Old or New keep
  their choice.
- **General settings on the manager page**, a section above the installed apps, closed until you open it with the
  arrow on its right. It has the **memory guard**: when on, an app closes itself when the TV is about to run out of
  memory (under 10 MB free, or falling fast towards it), before webOS restarts the TV. It is **on by default, at
  10 MB** instead of the 20 MB before, so an app that needs a burst of memory (4K video in mpvex or VLC) has more room;
  turn it off to never close apps for memory (webOS may then restart the TV). The settings apply to every app the next time it starts; installed apps' launchers
  are updated in place when the manager opens.

## 0.2.221

- **Video in a Compose app's player shows with Skia drawing.** Compose draws a view it embeds (a player's TextureView
  or SurfaceView) into its own layer, a recording, where the view's widget that cuts the hole for the TV's video plane
  cannot go. The hole was never cut and the app's background covered the video: sound, no picture (Flow). The
  player is now marked in the recording; while its hardware video plays, the window's drawing clears its area there,
  below anything drawn above it (controls), and keeps the window's alpha.

## 0.2.220

- Uninstall cleanup: the helper's seven days for USB data count from the first pass that could list the installed
  apps.

## 0.2.219

- **Uninstall cleanup: a pass that could not list the installed apps is not the last one.** When neither the apps
  folder nor webOS's app list can be read, the helper stays and tries again, so an app the saved list missed is still
  found later.

## 0.2.218

- **Uninstall cleanup finds the manager's apps itself.** Besides the list the manager saved, the helper reads
  webOS's own app list and the apps folder at each pass, so an app installed just before the manager was uninstalled
  is removed too, even if the manager had no time to save its list. The README says where the manager's files on a
  USB drive are, for the case that they stay after the helper's week of trying.

## 0.2.217

- **Uninstall cleanup: a USB drive that cannot be read counts as not done.** Before, a drive the helper could not list
  looked the same as no drive, so the helper could stop while that drive still held the manager's folders; now it tries
  again. After seven days it stops trying for USB data in any case (files on a drive harm nothing once the apps are
  gone); an app that is still installed is never given up.
- **The manager saves its app list for the cleanup helper again when that fails**, up to five times, and at its next
  start, so an app installed just before an uninstall is not left out.

## 0.2.216

- **Uninstall cleanup: errors count as "not done yet".** An app counts as removed only when webOS confirms it (its
  folder is gone from a readable list, or webOS answers that it does not know the app); a failed lookup keeps it on
  the list. A failed read of the helper's own state no longer removes the helper, and its state is replaced in place,
  so a failed write keeps the previous one. On a USB drive, an error reading or deleting one of the manager's folders
  keeps the drive marker for the next try, and only a drive that stays unplugged is given up after seven days.

## 0.2.215

- **Uninstall cleanup, safer in the cases a review found.**
  - The USB drive's marker is deleted last, and only once the manager's folders on it are gone, so a later try still
    finds a drive whose deletion failed halfway.
  - The cleanup helper learns about USB data as soon as a drive is set up for ATL or an app moves to it (before, only
    at the next install or removal).
  - A retry does nothing unless webOS clearly says the manager is gone: a failed lookup no longer counts as an
    uninstalled manager.
  - An app that could not be removed is tried again every hour until it is gone; the helper no longer gives up on it
    after seven days. (Installing the manager again also brings such an app back under it.) Only USB data on a drive
    that stays unplugged is given up after seven days.

## 0.2.214

- **No Google Play stand-in for licence checks.** ATL told every app it had been installed from Google Play and
  answered the Play licensing service itself, so apps whose licence check trusts the installer started as if Play
  had verified them. Apps now see no installer, as for an app installed with adb, and the licensing service is not
  there, as on a device without Google Play. Apps that require a Play licence show their own message instead.
- **Uninstall cleanup that finishes the job.** When the manager is uninstalled, the helper now closes each app before
  removing it, checks that it is gone and tries three times. It also deletes what the manager put on a USB drive
  (each app's folder, the runtime copy and the drive marker; files of your own stay). It removes itself only when
  nothing is left: otherwise, for example while the USB drive is not plugged in, it tries again every hour for up to
  seven days.
- **A shorter-lived PIN and login for the manager page.** The page is plain HTTP on your home network, so the PIN is
  new at every start of ATL WebOS and a login lasts only until it closes (it was kept for a year). The PIN page says
  the connection is not encrypted.

## 0.2.213

Everything since 0.2.183, in one update (0.2.184 to 0.2.212 below were test builds):

- **Drawing through Android's own engine (Skia), on the TV's GPU, for new installs.** Blend modes, colour filters,
  layers with alpha, sweep and bitmap-shader fills, `Picture` and Jetpack Compose's layers now draw as on Android;
  Android's CTS UI rendering tests: 62 passed before, 224 now. A window is drawn whole into one surface, which also
  cuts GPU memory while an app redraws. The **Drawing** row on an app's card switches between Skia GPU, Standard (GTK)
  and Skia on the CPU. Apps installed before keep their drawing until Reinstall.
- **Sound in the TV's video pipeline (Mode B, beta, per app).** With **A/V pipeline: New** on an app's card, the app's
  sound goes into the same LG pipeline as its hardware video, and the app's clock comes from it: picture and sound
  stay together after starts and seeks, and AC-3 / E-AC-3 go to the TV or a soundbar as they are (passthrough).
- **What the TV's decoder can do is what apps are told:** AV1, VP8 and HDR profiles where the TV reports them, 4K as
  an opt-in, no NDL calls on webOS 4 where they crash, no hardware video on 2019 TVs whose jail lacks `/dev/rtkmem`.
- **MediaPlayer, VideoView and MediaExtractor play** (FFmpeg's libavformat in the runtime); media sessions and
  controllers inside the app; `AudioTrack.stop`; ClearKey-protected streams play (decrypted in software).
- **Signing in through an app's own web page works:** a page that hands the result back with a link to the app's own
  scheme reaches the app, also through a server redirect.
- **Memory on TVs under 2 GB:** a tighter Java heap trimmed when memory runs low, one C heap instead of one per
  thread, the memory class apps are told matches the TV, a start splash without 100 MB of GPU memory, and apps start
  about 0.4 s sooner.
- **Remote:** a held OK clicks a button once; screens get their first focus without a key press; leanback backgrounds
  and selector bounds draw as on Android.
- **Fixes:** settings that apps watch apply at once (SharedPreferences listeners); transparent backgrounds no longer
  draw black; React Native text is measured at its own size and its controls are laid out again when shown; an audio
  device that opens but cannot be set up is not used; Firebase Firestore connects.
- **Manager:** open apps from its TV screen, which shows what works on this TV; per-app Drawing and A/V pipeline
  settings; IPKs in plain USTAR tar; Extra logging records an app that hangs at start.
- **Build:** FFmpeg is built from source in CI (`runtime-build/build/32/ffmpeg/`), and libatlskia.so from the pinned
  Skia (`runtime-build/build/32/atlskia/`). New test apps in `runtime-build/tests/`.

## 0.2.212

- **Sign-in hand-back, on the TV's engine for real.** 0.2.211 passed a dropped app link to the app, but on the TV the
  engine never reports such a link as failed or aborted, so 0.2.211 alone did not catch it there. The web engine
  helper now finds the link where the engine does show it:
  - a page that opens the link itself (script, link click): the engine's navigation start names it;
  - a server redirect to the link (the usual end of a sign-in, `302 Location: myapp://...`): no engine callback
    names it, so the helper reads the engine's own network log and catches the redirect's `Location` header. The
    log goes into a pipe the helper reads as it is written, never to the disk. Only a redirect during a page
    navigation counts, and the helper's log names the link's scheme only (the link carries a one-time sign-in code).
  Checked on a webOS 10.3 TV with `linktest`: a page script's link, a server redirect (`linkredir.py`, a 302 from
  127.0.0.1) and an app that takes the link itself all reach the app once. Before, none did.

## 0.2.211

- **Signing in through an app's own web page works.** Many apps sign you in on a web page inside the app. When you
  finish, the page hands the result back with a link to the app's own scheme, such as `myapp://login?code=...`. The
  TV's web engine has no handler for such a link, so it dropped it without telling the app. The sign-in page went
  blank and the app never finished signing in (Box: a white page after logging in, then the login screen again). ATL
  now passes that link to the app the way Android's WebView does: it asks the app first, and if the app lets it load,
  reports the page as started at that link. `intent:` and `market:` links from pages reach the app the same way.
- Also in this build, from 0.2.210: FFmpeg is built from source in CI, and the patch series is cleaned up. Video,
  audio and app behaviour are unchanged (checked against 0.2.208 on 54 apps and 14 media files).
- New test apps in `runtime-build/tests/`: `linktest` (the sign-in hand-back above, with `fakecbe.py` standing in for
  the TV's engine on the harness) and `input/` (`keytest`, `backtest` and the scripts that drive them: every key and
  pointer event an app gets, and which Back handler runs).

## 0.2.208

- **NetMirror's player shows its pause and fast-forward buttons again.** The player bar showed only previous and
  rewind. The player library (react-native-video) sizes the play/pause button's slot to the whole player once playback
  starts. On Android the next layout pass shrinks it back to button size, but ATL skipped two steps of that pass. A
  view measured again at its old size was not laid out again, and a view laid out by GTK while it waited to be measured
  was not measured first. So the slot stayed as big as the screen. The pause button sat outside the bar, and
  fast-forward and next were pushed past the right edge. ATL now does both steps as Android does, and the bar shows
  rewind, pause and fast-forward in a row. The test app `runtime-build/tests/laytest` replays the library's steps and
  says PASS or FAIL.
- **Buttons an app hides by making their image transparent are hidden.** `ImageView.setImageAlpha` did nothing, so
  NetMirror's "previous" button stayed visible although the app hides it. It now sets the image's opacity.
- **React Native text is no longer cut off.** In NetMirror the year "2026" showed as "202" and the audio button
  "1. Hindi" as "1.". React Native gives a text's size only as a style span and asks how wide the text is.
  ATL measured the text without its spans, at a small default size, so React Native made the text's box too narrow.
  The text then wrapped inside it, and the label, drawn at the real size, was clipped. ATL now measures text with its
  spans. A line's width is also rounded up rather than down, so the last letter keeps its last pixel.

## 0.2.207

- **ClearKey-protected streams play.** Some apps protect their streams with ClearKey, the simple DRM system where the
  app gets the decryption keys itself. Crexify TV's live matches are an example. ATL had no DRM at all, so these
  streams stopped at the key request. ATL now does what Android's own ClearKey does. It answers the key request, keeps
  the keys the app hands back, and decrypts each audio and video sample (AES-CTR) before it reaches the TV's decoder.
  The decoders, Mode A and Mode B, get a normal clear stream. The app's log says when decryption starts and, every
  30 s, how much it decrypted and how long that took. Widevine and PlayReady streams still cannot play: their keys
  never leave a protected module that ATL does not have. The build tests the decryption against the AES standard and
  Java's own AES (`runtime-build/tests/clearkey-test.sh`).

## 0.2.206

- **Mode B: 0.2.205's audio clock fix reaches the TV.** The app-side audio code (`atl_avb.c`) exists twice: in
  `native/atlvdec/`, where the bench tests it, and in the runtime's patch set, which the TV runs. 0.2.205 changed only
  the bench's copy, so the TV kept the old code. After every seek, ExoPlayer's clock lagged for 10 s. The video helper
  moved the picture 100 to 330 ms onto that clock, then moved it back 11 s later. In NetMirror this showed as skipped
  and repeated frames after each seek. The runtime now has the fix (patch `zzz93615`). The build first checks that the
  two copies are the same (`runtime-build/tests/avb-same.sh`) and stops if they are not.
- **Mode B: the first check after a start or seek does not follow an old app clock.** The helper estimates the TV
  pipeline's clock from its frame reports. That estimate can move after the app has taken its audio timestamp, which
  ExoPlayer keeps for 10 s. The app's clock starts again when a segment goes live and when playback resumes after a
  pause. If the estimate moved more than 20 ms in the 10 s after such a start, a check now leaves the picture where it
  is, and the helper measures again 11 s after that start. Every check logs how far the estimate moved.
  The bench stub can send its first frame reports late (`SFSTUB_CB_LATE_MS`), as a busy TV does.
- **The app's log names the DRM system a protected stream asks for.** ATL has no DRM decryption. Crexify TV's
  protected streams failed with only "no CDM - key requests unsupported". The log now names the scheme (Widevine,
  ClearKey or PlayReady) with its UUID. ClearKey could be added in software; Widevine and PlayReady cannot.

## 0.2.205

- **Mode B: the picture stays with the sound after every start and seek.** In NetMirror the picture ran 0.1 to 0.25 s
  off the sound for stretches after a seek. ExoPlayer, the player in most apps, reads the audio track's position
  once when it starts moving, then runs on the system clock for 10 s before it reads it again. ATL's Mode B track
  started its position by creeping up from 0. Right after a seek the TV's pipeline clock starts up to ~200 ms ahead
  of where it was held, so the position started that far behind, and ExoPlayer's clock stayed behind until its next
  reading. The video helper measured the offset 1.6 s in, moved the picture onto that wrong clock, and the picture
  stayed off for the rest of the stretch. Now:
  - A track's position starts where the pipeline's clock really is.
  - The helper corrects offsets up to 0.5 s at the start of a stretch. The limit was 0.1 s, and one NetMirror seek
    stayed 0.2 s off.
  - It checks again 11 s in, after ExoPlayer has read the position a second time, so a correction made on a wrong
    clock cannot last.

  The bench test plays the app's clock as ExoPlayer keeps it (`AVBTEST_EXO_POLL=1`, `AVBTEST_EXO_BIAS_MS`), and the
  stub pipeline's clock can jump at a start as the TV's does (`SFSTUB_PLAY_JUMP_MS`). With ExoPlayer's clock, 0.2.204
  kept the picture 80 ms off the sound; 0.2.205 stays within 10 ms.
- **Manager updates reach the video helper of every app.** Each app has its own copy of the video helper. Apps
  installed by the 0.2.203 manager had a helper folder the manager could not write to, so they kept their old helper
  without any message. NetMirror ran 0.2.204 with the 0.2.203 helper. New installs get a writable folder. For an app
  the manager still cannot update, its status line says to press Rebuild on that app.

## 0.2.204

- **Mode B: the sound stays with the picture after a seek in videos with few key frames.** After a seek, the app first
  decodes from the key frame before the new position and skips those frames. The video helper waited at most 3 s for
  the first frame the app shows; NetMirror's streams have key frames up to ~14 s apart, so the app was still skipping
  at 3 s. The helper then took the next frame as the start, which was 2.5 s too early, and the picture stayed 2.5 to
  2.7 s behind the sound until the next seek. Now:
  - The helper waits as long as the app is still skipping frames (up to 15 s), and gives up only after 2.5 s without
    one.
  - If it does have to guess, it measures how far off the picture is and moves it there, at double speed (or two
    thirds speed) while it catches up, for errors of any size. Before, it corrected only errors under 0.1 s.

  The Mode B bench test (`avbtest.py`) can now seek from a far key frame (`AVBTEST_SEEK_BACKLOG_S`,
  `AVBTEST_SKIP_FPS`) and stall halfway through (`AVBTEST_SKIP_STALL_S`). With NetMirror's figures (14 s, 90 frames a
  second) 0.2.203 fails and 0.2.204 passes within 10 ms; with a stall it catches up and then passes too.
- **The manager's TV screen: the remote's arrows move the focus again.** Since 0.2.198 the arrows did nothing; only
  OK worked, on the first tile. The first tile got the focus directly, which left the tile grid's own cursor unset,
  and the grid then swallowed every arrow. The focus now goes through the grid. Also:
  - Up from the tiles goes to Check again (GTK's tile grid reported it as Down), and Down comes back to the same tile.
  - After an arrow, the pointer takes the focus again only once the Magic Remote moves 24 px, so a still pointer
    cannot pull the focus back.
  - Every key is logged in `run/nrui.log`.

## 0.2.203

- **Screens get their first focus without a key press, as on Android TV.** Android TV focuses a screen's first item
  as soon as the screen opens. ATL waited for the first key press, so apps that load a screen's content when an item
  gets the focus showed a spinner until a key was pressed. RB Live's home screen kept its spinner because its sport
  tabs load their matches on focus. Now:
  - When a screen opens or a dialog appears, the item the app asked for gets the focus, or else the first item.
  - A dialog keeps the focus over the screen under it.
  - Coming back to a screen, or closing a dialog over it, puts the focus back on the item that had it, not on the
    first item.

  `ATL_INITIAL_FOCUS=0` (an `ENV_` line in the app's settings) restores the first focus on the first key. Checked on the
  harness with 28 apps against 0.2.202: no new crashes, and the screen test has a case for it.

## 0.2.202

- **Leanback screens show their backgrounds.** VLC's TV home screen showed the light grey GTK window colour behind
  everything, in place of its dark blue background and its orange menu column. Two causes:
  - A `<selector>` drawable passed its size to the drawable it shows but did not keep it, so it reported 0x0.
    Leanback puts the app's background colour in place of the theme's selector, and the colour takes the old
    layer's size, so it was drawn at 0x0. Selectors keep their size now, as on Android. Layer lists also keep each
    layer's size when they are copied.
  - Leanback's grids draw their rows in an order of their own. On that path ATL drew the rows and skipped the
    grid's own background colour. It is drawn under the rows now.

  Android's drawable tests on the harness: 191 run, none worse, one more passes. A screen test that checks the
  pixels of leanback-style backgrounds is in `runtime-build/tests/uitest`.

## 0.2.201

- **Seeking in Mode B starts the picture cleanly.** A seek joined the new position onto the old timeline without
  telling the TV's video pipeline. The pipeline handled the frames between the key frame and the seek target as
  frames to show, so the picture caught up by dropping them or showed some from before the target. Now each start
  (the first Play, every seek, a new track) is a segment of its own:
  - The pipeline is flushed and told where decoding starts, as Kodi does. `ATLVDEC_SF_SEEK=seek` uses its Seek call
    instead; `=splice` keeps the old way.
  - The frames between the key frame and the target are fed at once, behind the segment's start, where the pipeline
    decodes them without showing them. H.264 frames that no other frame refers to are not fed at all.
  - The first frame the app shows and its sound start together, after the time the decoder needs for those frames.
    Silence fills the gap before the sound.
  - The app's clock waits at the seek position until the pipeline shows that first frame, as on Android.
  - The video is lined up with the app's due times once per segment, after a second of play. It used to be
    corrected frame by frame.
  - The helper learns, from each segment, whether the TV starts its clock at Play or waits for the first frame, and
    how fast its decoder runs. It keeps that for the app's next videos.

  Bench, seeking with 5 s of frames before the target and a decoder at 200 fps: flash and beep 0.0 ms apart
  (median), no frame from before a target shown and none late. 0.2.200 on the same test: 6.7 ms apart, 7 frames
  from before a target shown, 39 late.
- **Firebase Firestore connects.** Its gRPC transport looks up Play Services' TLS provider by class name and calls
  the NPN methods of the TLS socket. Neither existed, so every Firestore call failed (Red Bull TV loaded no
  settings). Both exist now.

## 0.2.200

- **Mode B keeps picture and sound together on reordered video.** NetMirror's streams come with deep B-frame
  pyramids (each anchor 17 frames ahead of the B-frames decoded after it). The helper still ran Mode A's timing
  patches in Mode B: per-frame corrections and a clock floor moved the timeline frame by frame in decode order, the
  pipeline read frame rates of 15 to 18000 fps, the picture fell 1-3 s behind the sound and jumped back every 10 s
  (the stutter). Mode B now places the video once, at the start and after a seek, on the sound's clock and leaves it
  there: the pipeline keeps the two together. An anchor is fed early enough for the B-frames that follow it (half of
  them reached the pipeline late). Bench: Mode B 0.0 ms between flash and beep, 0 corrections, 0 dropped.
- **Apps get the current video helper.** Each app runs its own copy of the hardware video helper, copied in when the
  app was installed, so manager updates never reached it: NetMirror, mpvEx and Instagram still ran a helper without
  Mode B, and their sound went to PulseAudio although Mode B was on. The manager now replaces out-of-date copies (and
  the web engine helper) when it starts.
- **OK clicks a button once.** A button the pointer had clicked (it then has GTK's focus) was clicked twice by every
  OK: by GTK on the press and by the D-pad code on the release (NetMirror's play/pause paused and played again). A
  held OK, or one whose release the TV never sent, clicked it again about every 0.3 s: NetMirror's play/pause toggled
  89 times in 30 s after one press. Now one click per OK, as on Android.

## 0.2.199

- **The manager's TV screen no longer lags.** Moving the pointer or the arrows over the app tiles took 5 to 10 s
  before the focus frame followed. The window is drawn on the CPU (cairo, as the GPU path closed it on webOS 10), and
  on the TV's Wayland GTK redraws all of it at every change: its radial background gradient alone cost 150 ms a frame
  on a fast core, so each move queued several slow frames. The background is a linear gradient now (10 ms a frame,
  the same look), and the status lights no longer restyle themselves every 2 s when nothing changed.
- **Media sessions work inside the app.** An app's MediaController (and the support library's MediaControllerCompat,
  leanback's playback controls, ExoPlayer's session connector) was cut off from its own session: no state, title or
  position, and its play, pause, seek and custom buttons did nothing. The controller now reads the session's state,
  metadata, queue and extras, hears of their changes, and its commands and media keys reach the session's callback.
  PlaybackState, its custom actions, MediaMetadata, MediaDescription and Rating keep what the app sets (their
  getters returned nothing).
- **AudioTrack.stop() as on Android**: a playing track plays the audio already written, then stops, and starts from 0
  when played again; a paused one drops it (it only changed the state). `write(ByteBuffer, size, mode, timestamp)`
  writes (it wrote nothing), and playback params answer: normal speed, other speeds refused as Android refuses
  them, so the player changes the speed itself (ExoPlayer read speed 0 or crashed).
- **MediaCodec.reset() and getInputFormat()** (a decoder reset after an error was configured a second time while
  running). **Display.getHdrCapabilities()/isHdr()** answer HDR10/HLG and Dolby Vision where the TV reports them, as
  the codecs do (it was null), and the screen's state is "on".
- **Remote navigation.** HorizontalScrollView scrolls (it was a plain frame: the row was squeezed to the screen and
  the focus could not reach items off screen). ScrollView and HorizontalScrollView bring a requested rect into view,
  and move or page with the arrows when the app hands them its keys. `View.requestRectangleOnScreen` asks the
  parents to scroll (it did nothing). A group's drawing order and Z are applied (leanback draws the focused, zoomed
  card on top of its neighbours this way; `setZ` did nothing). `removeViews`, `getMeasuredHeightAndState` and
  `postInvalidateOnAnimation(l, t, r, b)` work (they were no-ops or 0).

## 0.2.198

- **What works on this TV, on the manager's TV screen.** Top right, six small lights: Screen on GPU, Skia on GPU,
  HW video, App sound, A/V pipeline (new or old) and Dolby passthrough, with a summary line ("5 of 5 work · checked
  15:08 · PowerVR Rogue GE8300 · webOS 10.3.2") and a **Check again** button (remote or pointer). A light is green
  only when a real test passed on this TV: the screen light when the GPU drew a red test frame that was read back
  (the GPU check now does this, `pixel=` from `atlglprobe` with `ATL_GL_PROBE_PIXEL=1`), the others when an app's
  own run showed it (Skia's GPU start, a video frame the TV's decoder showed, sound an app played, the pipeline its
  sound went into, AC-3 / E-AC-3 that went to the TV as it is). Amber: works with a fallback (an app moved off the
  GPU, Skia on the CPU, the old A/V pipeline); red: the last try failed; grey: nothing has tried it yet. Never from
  what the TV claims to support. Check again runs the GPU test again and reads the apps' logs.
  - The remote still starts on the first app tile; Up reaches Check again.
- **The focus ring follows the pointer.** On the manager's TV screen, the app tile under the Magic Remote's pointer
  (or Check again) becomes the focused one, so the white ring moves with the pointer and the arrows go on from there.
  Before, hovering only lightened a tile while the ring stayed where the arrows had left it.

## 0.2.197

- **A/V pipeline setting per app.** In the manager's web page, an app with hardware video has a new row, "A/V
  pipeline": **Old** plays the app's sound through PulseAudio next to the TV's video pipeline, each on its own clock
  (as before); **New** sends the sound into the same pipeline as the video, so one clock times both (the switch that
  was only `ENV_ATL_AV_MODE=B` in the app's settings). It applies the next time the app starts, also for apps
  installed with older versions. Old stays the default.

## 0.2.196

- **Open apps from the manager.** On the manager's TV screen the app tiles can be used: the remote's arrows move a
  white focus ring over them and OK opens the app, or the pointer clicks one. webOS's application manager opens it,
  as its home screen icon does. Once webOS says the app is opening, the manager closes, so its runtime does not stay
  in memory next to the app's. If webOS refuses, the reason stays on the status line and the manager stays open.
  - Harness (Xvfb, a stand-in `luna-send-pub`): Right then OK asks for the second app; an accepted launch closes
    the window, a refusal ("Denied method call") is shown for 8 s.

## 0.2.195

- **MediaPlayer and VideoView play.** Apps that play video or sound through Android's own player (intro videos,
  simple video apps, sound effects and music through `MediaPlayer`, `VideoView` clips) now play. Before, `VideoView`
  failed every video on purpose and `MediaPlayer` had no backend: nothing played and `prepareAsync` never finished.
  It is now built as Android builds it: `MediaExtractor` demuxes (FFmpeg's libavformat), `MediaCodec` decodes (on a
  TV with hardware video, the TV's decoder through atlvdec), and an `AudioTrack` plays the sound and is the clock (in
  Mode B, inside the video's pipeline). Sources are paths, `file://` and `content://` URIs,
  http(s) URLs with the app's headers, and file descriptors with an offset (assets, raw resources). Android's states
  and listeners are kept: prepared, completion, errors, seek complete, video size, rendering start. A seek lands
  where it was asked for: frames and sound between the key frame and the target are decoded and dropped. When the
  sound ends before the picture, the video goes on with the wall clock.
- **MediaExtractor works.** It was a stub whose `setDataSource` always failed. It now gives Android's tracks
  and samples: H.264 and HEVC in Annex-B with their parameter sets in `csd-0`/`csd-1`, audio codec data in `csd-0`,
  sync flags, times in microseconds and seeking. `MediaMetadataRetriever` reads duration, video size, rotation and
  bit rate from it.
- **libavformat in the runtime.** It is a small build with only the demuxers and protocols players use: MP4/MOV,
  Matroska/WebM, MPEG-TS/PS, HLS, MP3, AAC, Ogg, FLAC, WAV, AC-3, DTS, AVI, FLV and subtitles, over file, http
  and https (the runtime's GnuTLS). It adds 0.8 MB (0.4 MB in the IPK). Debian's build was 2.4 MB plus about 20
  libraries.
  - Harness, avtest `AVTEST=videoview` / `mediaplayer` with the sync clip as an MP4 (H.264 + AAC): it plays,
    pauses, seeks to 20 s and completes in software, in Mode A and in Mode B (0 frames dropped). WebM (VP9 + Opus),
    MPEG-TS (H.264 + MP3) and an https MP4 play and seek exactly. With a clip whose sound stops at 10 s, the clock
    goes on to the end.

## 0.2.194

- **Mode B: AC-3 and E-AC-3 go to the TV as they are (passthrough).** With `ENV_ATL_AV_MODE=B`, on a webOS 5+ TV
  whose hardware video is used, ATL now tells apps that the output takes Dolby Digital and Dolby Digital Plus, the way
  an Android TV box connected to a TV does. It answers through `AudioTrack.isDirectPlaybackSupported` (Android 10+)
  and the sticky `HDMI_AUDIO_PLUG` broadcast (before 10), which are what ExoPlayer and Media3 read. An AC-3 or E-AC-3
  `AudioTrack` then sends its frames into the video's pipeline unchanged, as "AC3" or "AC3 PLUS". This is how
  Chromium's webOS launcher and Kodi's webOS player load them. LG's decoder plays them: 5.1 stays 5.1, and the TV
  passes them on to a sound bar as its sound settings say. Before, ATL decoded Dolby audio in software and mixed it
  down to stereo. The track's position counts the samples in the frames, as on Android. A track made before the
  video is held until the video opens. If no hardware video opens by `play()`, ATL decodes the track itself
  (MediaCodec, FFmpeg) and plays it as PCM. `ENV_ATL_AV_DOLBY=0` stops ATL telling apps about passthrough, and
  `ATLVDEC_SF_DOLBY=0` makes the helper refuse such tracks.
  - Harness, avtest with `AVTEST_ENC=5` / `6`, the same flash-and-beep clip with AC-3 / E-AC-3 beeps: Mode B loads
    with the app's audio, every flash is 0.0 ms from its beep, and no frame is late or dropped, also with the track
    made first. With no hardware video the track is decoded here: 0.0 ms, 0 underruns.
  - Bench: `avbtest.py` passes with `AVBTEST_ENC=5` and `6` (fake frames carry the markers).
  - The avtest probe prints `AVPROBE passthrough`: `ac3=true eac3=true hdmi_plug=[2, 5, 6]` only in Mode B with
    the TV's capabilities.
  - PCM in Mode A and Mode B is unchanged (0.0 ms).

## 0.2.193

- **Mode B: when the app's audio runs out, the picture waits with it.** On Android an AudioTrack's position stops
  when the app has written nothing more, and the app's video waits on that position. ATL's position did, but the
  TV's pipeline clock ran on, so the audio that came next was already behind it. On the TV (LG 43UR7500), SmartTube
  played 4.5 minutes in Mode B with picture and sound 4-17 ms apart. After a long seek, on a TV short of memory
  (Java GCs of 2 s, 224 MB in swap), it then fed its audio up to 2.3 s late: the sound was choppy and out of step.
  The helper now pauses the pipeline when its clock reaches the end of the audio it was given, and plays again
  once 200 ms of audio waits (`ATLVDEC_SF_UNDERRUN_MS`, 0 turns it off). A slow moment is then a short stop with
  picture and sound together. The Mode B bench test now includes 1.2 s without audio: the clock waits about
  220 ms and every marker is 0.0 ms from its picture. Without the change the clock jumps 125 ms and the sync is
  off by 30 ms.
- A view laid out narrower than its content is measured at that minimum size without a GTK warning. SmartTube's
  player wrote "Trying to measure WrapperWidget ... for width of 0, but it needs at least 1440" to its log some
  35-40 times a second while a video played. GTK already used the minimum size, so the layout is unchanged.

## 0.2.192

- **Mode B now takes the audio of players that make their AudioTrack before the video decoder, as ExoPlayer does.**
  On the TV, SmartTube's track came 0.2 s before the video opened, so it stayed on PulseAudio, the helper waited its
  2.5 s for a track and loaded the video without audio. In Mode B a media track made while no hardware video is open
  now holds what the app writes (up to its buffer, nothing of it played), and goes into the video's pipeline at its
  first write or `play()` once the video is open, with what it held. With no such video by `play()`, or when a blocking
  write finds it full, it goes to ALSA with what it held, as in Mode A. In the ATL harness avtest's new
  `AVTEST_TRACK_FIRST=1` (the track made and 200 ms written before the decoder, `play()` after it) plays in Mode B
  with the audio loaded with the video, every flash 0.0-0.1 ms from its beep, no frame late or dropped; without a
  hardware video the held audio plays on ALSA in sync.
- The IPK build compiles the helper with its decoder report (`caps.c`), and the Mode B patch applies on the full
  patch series.

## 0.2.191

- **ATL advertises what the TV's decoder reports, not a fixed list.** The hardware video helper now works out once
  per start what this TV decodes and writes it for ATL (`run/hwcaps.json`): the webOS release and SoC, which NDL API
  the TV has, each codec's largest size from LG's own decoder query, and the TV's HDR10, Dolby Vision, DTS and Atmos
  flags from `com.webos.service.config/getConfigs` (asked once per firmware, in the background). From it:
  - **AV1 and VP8 go to the hardware decoder** where the TV's decoder reports them. VP8 is told apart from the
    answer LG's query gives for a name no decoder has, so a full-HD-only VP8 decoder counts too. Before, AV1 was not
    listed at all and VP8 was always decoded by FFmpeg on the CPU.
  - **HDR10 profiles** (HEVC Main10 HDR10, VP9 Profile 2 HDR, AV1 Main10 HDR10) are listed only where the TV says it
    shows HDR and its pipeline takes HDR metadata, so players pick HDR tracks only where they can be shown.
  - **4K stays an opt-in per app** (`ENV_ATL_HWDEC_4K=1` in the app's `settings.conf`): a larger size changes the
    track every player picks, and on a 1.2 GB TV feeding 2160p was too much before. H.264 stays at 1080p on webOS 25
    and later, whose pipeline refuses H.264 declared as 4K. Taking the line out goes back to 1080p.
  - `ENV_ATL_HWCAPS=0` ignores the file: the list ATL advertised before (AVC, HEVC, VP9, 1080p).
- **No NDL calls where they would crash.** libNDL_directmedia has two interfaces under one name, and the one ATL
  speaks (v2) exists only from webOS 5; its calls on a webOS 4 TV have killed the calling process. The helper now
  uses NDL only on webOS 5 and later, with v2's entry points present.
- **No hardware video on a 2019 TV whose jail lacks `/dev/rtkmem`.** On k3lp/k5lp TVs the developer-mode jail can
  miss that device, and LG's media pipeline then hangs or crashes in its load. The helper refuses hardware video
  there (the app decodes in software instead); Homebrew Channel 0.8 or later repairs the jail.
- **The Widevine stand-in can be turned off per app.** ATL answers MediaDrm like a software-only (L3) Widevine device,
  because apps that check for DRM at start and then play clear content die without it. An app that instead picks a
  protected stream because of that answer, and then fails at the key request, can now get "no DRM" as Android gives
  on a device without one: `ENV_ATL_DRM_STUB=0` in its `settings.conf`. The default is unchanged.
- **Mode B, per app: the app's sound goes into the same LG pipeline as its picture** (`ENV_ATL_AV_MODE=B` in the app's
  `settings.conf`; try SmartTube first). Until now picture and sound ran on two clocks: the picture on LG's pipeline,
  the sound on PulseAudio, with the helper nudging the pipeline after the app's clock, which left them 30-65 ms apart
  at 1080p60 and up to 500 ms on a busy TV. In Mode B the app's media AudioTrack sends its PCM to the hardware video
  helper, which feeds it into the video's pipeline (as moonlight-tv does), and the track's position is read from that
  pipeline's clock, so the player times its frames on the clock that shows them. Details:
  - The helper waits up to 2.5 s for the audio track before it loads the pipeline; a video without one (a muted
    preview) then loads as before. One track at a time: a second media track while the first plays, and every track
    of an app without hardware video, stays on ALSA. After a seek ExoPlayer makes a new track, which takes over.
  - The position given to the app only goes forward and moves smoothly: LG reports presented frames about every
    200 ms, and steps between those reports are spread out instead of handed on (ExoPlayer resets its clock on a
    jump, "Spurious audio timestamp"). While the track's audio has not started, its position stays at 0.
  - A track whose helper goes away mid-stream moves to ALSA and plays on.
  - Bench (`native/atlvdec/avbtest.py`, the stub pipeline, ATL's own client code): start at 10 s from a key frame at
    9.6 s, pause, seek, with the pipeline's clock 0.3 % off: picture and sound within 0.1 ms at every second of content, no
    frame late, the position never backwards. In the ATL harness avtest plays 20 s in Mode B with no frame dropped,
    the helper's sync error 0.0 ms after the first second. Not yet measured on a TV: what LG's pipeline adds between
    audio and picture is what the phone recording (avtest) will show. Without the line nothing changes.
- **avtest** (`runtime-build/tests/avtest`): a test app that prints what ATL advertises to players, then plays a
  flash-and-beep clip (1080p60 H.264 through MediaCodec, PCM through an AudioTrack, frames released on the audio clock
  as ExoPlayer does). `tools/avsync_analyze.py` measures the offset between picture and sound from a phone recording
  of the TV playing it: what the eye and ear get, not what the runtime's own clock says. Checked against recordings
  with known offsets (sound 40 ms late and 65 ms early: read as 38 and 65 ms).

## 0.2.190

- **Apps draw through Skia on the GPU unless their settings say otherwise.** The **Drawing** row on an app's card
  still offers Standard (GTK) and Skia on the CPU, and `SKIA=0` in an app's `settings.conf` keeps GTK's own drawing;
  what changes is which one an app gets when nothing is set. GTK's renderer asks the driver for a fresh full-screen
  texture about every frame while an app redraws: scrolling NetMirrorTV's catalogue on a 43UR7500 it asked for
  88.4 MB/s of GPU memory (a 7.91 MB texture every 19 ms from `gsk_renderer_render`, and bursts of 22.5 MB buffers,
  five within 0.1 s) and the app was closed for low memory within 16-25 s; the same path under Skia asked for
  5.4 MB/s, one such texture and one such buffer in 115 s, and ran for over six minutes with video and sound. A TV
  whose GTK does not render with GL gets Skia on the CPU instead. Checked on the four apps installed on that TV
  (mpvEx, Instagram Airwave, SmartTube, NetMirrorTV): all four draw correctly, and the GTK warnings left in their
  logs are the theme-parser and measure warnings they already had. Only new installs take the new default; an app
  installed before this keeps the launcher it was installed with.
- **A PCM that opens but cannot be set up is no longer used.** ATL fell back to ALSA's "null" device when the audio
  device would not open, but not when it opened and then would not configure. On a 43UR7500 PulseAudio answers
  `pulse_prepare` with "Unable to create stream: Connection terminated": `snd_pcm_hw_params()` fails with -EIO, ATL
  printed that and played on with a handle that never leaves its bad state, so every `snd_pcm_writei()` returned
  -EBADFD. The app wrote "0 ms of audio" for as long as it ran, and NetMirrorTV played a few frames and then stopped,
  its player waiting for an audio sink that never drained. ATL now configures a device once before accepting it and
  moves to the next when that fails, so such a TV gets silent video rather than a stall. The same failure also
  printed per buffer - 6361 lines in one session, which rotated the 512 KB log twice and took the record of what the
  app had been doing with it - so it is now printed three times and then dropped.

Measured on a 43UR7500 and not a change to the code: for an app that keeps redrawing, `SKIA=gpu` costs far less GPU
memory than the standard renderer. Scrolling NetMirrorTV's catalogue and opening a title, the standard renderer asked
the driver for 88.4 MB/s - a fresh full-screen 7.91 MB texture about every 19 ms from `gsk_renderer_render`, plus
bursts of 22.5 MB buffers, five within 0.1 s - and the app was closed for low memory within 16-25 s. The same path
under Skia asked for 5.4 MB/s, one full-screen texture and one such buffer in 115 s, and ran over six minutes.
Comparisons that only load an app's first screen show none of this, because nothing redraws there.

## 0.2.189

- **The memory class apps are told matches the TV.** Android reports a "memory class", the heap size in MB a device
  was built for, and image libraries size their caches from it; ATL reported a placeholder 20. Fresco, which every
  React Native app uses, picks its smallest bitmap cache for anything under 32: 4 MB, which cannot hold even one
  full-screen picture, so big artwork was decoded again on every pass over it and never kept. Glide and Coil shrink a
  picture to its view before decoding, so apps using them never noticed. ATL
  now reports a sixteenth of the TV's RAM, between 32 and 96 MB (a 1.2 GB TV: 76 MB, so a 19 MB Fresco cache - room
  for a few 1080p pictures); `getLargeMemoryClass` is twice that, and `ATL_MEMORY_CLASS=<MB>` reports that instead.
  Decoded pictures live on the GPU here, so such a cache costs GPU memory rather than the Java heap. This was first
  written up as the cause of NetMirrorTV being closed for low memory on a 1.2 GB TV, and measurement then refuted
  that: with a test build that threw every decoded picture away, the app still grew to 145 MB and was still
  closed, and logging each decode showed 144 pictures totalling 42 MB, the largest 1280x720 and 118 of them 341x192 -
  React Native does resize to the view. So the smaller cache cost repeated decoding, not the app's life; what fills
  that app is its own memory, against about 140 MB free on such a TV. The change stands on the number being right.
- **GTK's drawing state is balanced when a view has drawn.** Android lets a view clip without a `save()` first (the
  clip then applies to the rest of that draw), and ATL left that push on GTK's state stack: every frame GTK warned
  "Too many gtk_snapshot_push() calls. N states remaining" and wrapped the frame in as many clip nodes as were left
  open. NetMirrorTV's catalogue left 194 of them and warned 54 times in one session. The pixels were right either way
  (the new `runtime-build/tests/cliptest` app draws shapes before and after each clip and they all survive), so this
  costs only the warning and a needlessly deep node tree for the renderer to walk at every frame.
- **One C heap on TVs under 2 GB instead of one per thread.** glibc gives a thread that finds every arena busy an
  arena of its own, and memory freed in one arena serves no other: NetMirrorTV's 50 threads spread its C heap over
  some 20 mappings of a few MB, most of them pushed to swap. Two arenas keep it in one heap that `malloc_trim` can
  hand back: about 7 MB more free memory on a 43UR7500 while the app ran. `ATL_MALLOC_ARENAS=<n>` sets another limit,
  `=0` leaves glibc's default.
- **`ATL_TIMING=1` prints what each part of the start costs** (main, before VM, VM created, JNI library, window, app
  libraries, Application, providers + Application.onCreate), so a slow start can be attributed instead of guessed.

## 0.2.188

- **Less memory for every app on TVs under 2 GB.** Measured on the 43UR7500 with mpvEx (Standard drawing):
  - ART keeps the Java heap closer to what the app uses (heap filled to 90% instead of 75%, and no extra room for
    the app in front). The app's private memory went from 74 to 68 MB. `ENV_ATL_HEAP_TIGHT=0` in an app's settings
    turns it off. The price is more frequent garbage collections, which run in the background.
  - When memory runs low (RUNNING_LOW and above) or the app's UI is hidden, a garbage collection and a heap trim
    run in the background (at most every 30 s), after the app's own `onTrimMemory`: `ATLMemory: memory low: Java
    heap 6 -> 3 MB in use, 7 MB held, trimmed in 118 ms`. ART is also told whether the app is in front, as Android
    does.
  - Before idle app memory is moved to swap, the C heap's free memory goes back to the system (`malloc_trim`).
- **The start splash no longer takes 100 MB of GPU memory, and leaves sooner.**
  - Until the app shows content, the splash checks the app's screen every 200 ms. It rendered the screen at 64x36,
    and GTK made a mipmapped copy of every large texture for that. With Skia drawing, the window is one new 1080p
    texture each frame, so each check cost 11-12 MB. NetMirrorTV (Skia GPU) climbed from 178 to over 300 MB of GPU
    memory in 10 s on the 43UR7500. Now the check renders at half size: NetMirrorTV settles at 211-219 MB, its own
    GPU memory at about 50 MB. With Standard drawing it reaches 255-277 MB, and on a busy TV ATL closed it for low
    memory.
  - A frame painted within 200 ms of the last check was never checked. An app whose first screen then stayed still
    kept the splash over it until it redrew, or for the full 20 s. That frame is now checked once the 200 ms are
    over.
- **Apps start about 0.4 s sooner.** At each start, the app's launcher checked the boot image's sizes with busybox
  `wc -c`, which reads the whole files (boot.oat is 19 MB): 0.39 s on a 43UR7500, even with the files already cached.
  It now uses `stat`. NetMirrorTV, from the launcher's start to ATL's start: 0.75-1.10 s before, 0.44-0.64 s after.
  New installs get the new launcher; the manager's start rewrites that line in apps already installed, where their
  files are writable.
- **Skia GPU: each window texture handed to GTK has its own fence**, deleted when GTK gives that texture back. Before,
  fences were kept until GTK held no texture of the buffer, which never happens with one buffer and an app that keeps
  drawing. The frame stats show them: `buffers 1 (GTK holds 2, fences 2)`.

## 0.2.187

- **Skia draws a window whole, into one surface, as Android does.** With Drawing: Skia or Skia GPU, each view that drew
  through Skia used to hand GTK a texture of its own, which GTK then put together: a Compose screen is some 30 views,
  and on the 43UR7500 mpvEx with Skia GPU took over 100 MB more GPU memory than without Skia. Now the outermost view of
  a window (an activity, a dialog, a popup) has its whole tree drawn by Skia: Skia views record what they draw instead
  of drawing pixels, and everything GTK draws itself (labels, images, buttons, backgrounds, borders, shadows) is drawn
  by Skia from GTK's render nodes, with the same font files and glyphs Pango chose. GTK gets one texture per window
  and frame; on the GPU that is at most three window-sized textures (some 8 MB each at 1080p) however many views
  there are. Video holes stay holes. On the 43UR7500 mpvEx with Skia GPU now settles at about 70 MB of GPU memory
  above the TV before launch (Standard drawing: about 40 MB; view-by-view Skia GPU: 170 MB and still rising), and on TVs
  under 2 GB Skia's GPU drawing uses no stencil or multisample buffers and a 2 MB glyph atlas.
- **Skia GPU starts faster after the first launch.** Skia's compiled GPU programs are kept in the app's data folder
  (`cache/atlskia-shaders`, at most 4 MB): mpvEx's first frame on the 43UR7500 went from 310 ms to 100 ms at the
  second launch. `ATL_SKIA_SHADER_CACHE=0` turns it off. `ATL_SKIA_ROOT=0` brings back the view-by-view drawing;
  `ATL_SKIA_ROOT_STATS=1` logs each frame (`atlskia: window ... drawn by Skia: N nodes, N view pictures, ... ms`).
- **Skia GPU takes less GPU memory.** On the TV's PowerVR, measured per process from the driver's own counters (mpvEx
  on the 43UR7500, half a minute after launch): Skia GPU went from 71 MB to 55 MB (Standard drawing: 20 MB, after a
  43 MB peak), and the app's RSS is 100–107 MB against Standard's 124 MB.
  - Skia draws in GTK's own GL context instead of one of its own; GL then runs Skia's drawing and GTK's in order.
    `ENV_ATL_SKIA_GPU_OWN_CONTEXT=1` in an app's settings brings back a context of Skia's own.
  - So a window keeps one buffer instead of two: GTK has finished with a frame before the next is drawn into it. A
    second 1080p buffer cost 17 MB: 8 MB of texture and as much again in the driver. `ENV_ATL_SKIA_ROOT_BUFFERS=2`
    brings back two.
  - Two seconds after a window's last frame, Skia's GPU cache (glyph and path atlases, layer textures, images, some
    6 MB in mpvEx) is freed; the next frame builds what it needs again. `ENV_ATL_SKIA_IDLE_FREE=0` keeps it.
  - A window whose content covers it opaquely goes to GTK as an opaque texture.
  - With `ATL_SKIA_ROOT_STATS=1`, Skia logs the GPU memory each frame takes and what its own GPU memory holds.

## 0.2.186

- **Settings that an app watches apply at once.** ATL's SharedPreferences never told an app's change listeners
  (that code was commented out), so anything an app updates when a setting changes stayed as it was until the app
  was restarted: mpvEx's theme (Settings > Appearance), and the same for other apps that react to their settings.
- **Transparent backgrounds no longer draw black.** A `<color android:color="@android:color/transparent"/>` (the normal
  state of many list and grid item selectors) drew as an opaque black box. CX File Explorer's home tiles were black
  squares that hid their labels; other apps with such selectors are fixed the same way, with any drawing setting.
- **Drawing: Skia / Skia GPU now also cover Jetpack Compose.** Compose's layers (render nodes) record and draw with
  Skia instead of GTK: rounded clips are really rounded, elevation gives a shadow, and a layer that only moves, scales
  or fades is redrawn without recording its parent again (as on Android). Twine draws its whole interface this way.
  Without a Skia setting nothing changes.
- **Skia draws text in the same font as GTK.** Skia used fontconfig's "sans-serif" (DejaVu Sans) while ATL measures
  text with GTK's font (Pango), which on LG TVs is LG's narrower font. With Skia on, Compose text came out wider than
  the space measured for it and was cut off (mpvEx showed "mpvl", "Hom", "Recer"). Skia now loads the very font file
  Pango picks for GTK's font setting; the app log names it (`atlskia: text in GTK's font ...`).
- **Skia uses less memory on TVs, and gives it back when memory runs low.** mpvEx with Skia GPU pushed the 43UR7500
  (1.2 GB) into swap thrashing until the TV restarted, twice. Below 2 GB of RAM Skia now keeps at most 12 MB of spare
  drawing buffers (was 40 MB) and 12 MB of images (was 24 MB), and its GPU cache starts at 16 MB when under 400 MB is
  available. When webOS runs low (ATL's onTrimMemory) Skia first drops its spare buffers, images, font and GPU caches
  and keeps an 8 MB GPU cache from then on; the app log says how much went (`atlskia: memory low ...`).
- **Skia GPU no longer floods the GPU memory with Compose apps.** A view that GTK draws between (children, and
  Compose's layers are child views) hands its drawing over many times per frame; each hand-over was a full-screen
  GPU texture (8 MB), about 30 per frame in mpvEx: the TV's GPU memory rose from 103 to 346 MB in 4 s and the TV
  restarted. Now only the drawn part is handed over, in a texture of its own size, and the view's texture is reused.

## 0.2.185

- **Drawing: Skia GPU (beta).** A third choice on the app card's **Drawing** row: Skia draws the app's own views with
  the TV's GPU (Skia's Ganesh backend on GLES) and hands GTK the GPU texture, no pixels through the CPU. Only when GTK
  itself draws on the GPU; otherwise those views draw with Skia on the CPU, as with **Skia**. On a 43UR7500 (PowerVR
  BXE-4-32) a full-screen custom view ran at 82-85 fps, against 60 with **Standard** and 11 with **Skia**, for about
  25 MB more TV memory; plain views are as fast as before. Not tested yet on Mali TVs or with many apps.
- Skia drawing is faster on the CPU path: a flush hands GTK its pixels in a reused buffer instead of a new 8 MB one
  per frame, and when GTK draws on the CPU (its cairo renderer, which copies every texture into a new surface) glibc
  keeps blocks up to 16 MB in the heap (`mallopt`, Skia apps only; `ATL_SKIA_MALLOC=0` turns it off). A full-screen
  Skia view on the harness: 37 to 47.5 fps, for 17 MB more (the page faults of those buffers were 27% of a frame).
- **IPKs in plain USTAR tar.** The manager IPK and the app IPKs the manager builds no longer use PAX headers (198 of
  them, for every path over 100 characters, such as the manager's Python modules). webOS 3's installer drops those
  files (issue 19); USTAR stores such paths as prefix + name.
- **Extra logging catches an app that hangs at start.** 20 s after the start, `nr.log` gets the app's state, the
  kernel call each of its threads waits in, its sandbox flags and the size of `app.log` so far; the "ATL pid" line names
  the kernel. For apps that start but never show a window or write a line (webOS 3.9, issue 19).

## 0.2.184

- **Skia drawing (beta, off by default).** A new **Drawing** row on each app's card in the manager: **Standard** (GTK,
  as before) or **Skia**. With Skia, what an app draws on its own `Canvas` is drawn by Android's drawing engine (Skia,
  on the CPU) and not translated into GTK nodes, so these come out as on Android: blend modes (`Xfermode`/`BlendMode`;
  a `drawRect` with one drew nothing), colour matrix and lighting filters (they did nothing), `saveLayer` and
  `saveLayerAlpha` (they did not isolate or fade), sweep and bitmap-shader (tiling, mirror) fills, `drawColor` with a
  mode, `drawPoints`, `drawArc` with its centre, real `getClipBounds` and `setMatrix`. GTK still draws what it drew
  before inside the same views (backgrounds, drawables, text layouts, child views) and the order of drawing is kept.
  Text goes through Skia too, with fontconfig fallback fonts for the characters the main font lacks; scripts that need
  shaping (Hebrew, Arabic, Indic, Thai, combining marks) still go through Pango.
  Not yet drawn by Skia: Jetpack Compose and hardware layers (render nodes), the `Canvas` of a `Bitmap`.
  The setting is `SKIA=1` in the app's `settings.conf` (`ATL_SKIA=1` in ATL's environment). If `libatlskia.so` is
  missing or does not load, the app draws through GTK as before.
- `Paint` copies (`new Paint(paint)`, `set`) keep the shader, blend mode, colour filter and text alignment, and a new
  or reset `Paint` has left-aligned text as in Android (the Java side said centred while the native paint was left).
- Skia drawing, after an audit: lines and points drawn with a FILL paint (Android's default) or square caps were cut to
  a thin strip and left pixels in the shared buffer that could show up in another view; a view now takes a pixel
  buffer only when it draws through Skia (views that only move the matrix or clip and leave the drawing to GTK, such
  as most layouts, take none); a view larger than two screens (the content of a scroll view) draws with GTK instead
  of drawing nothing; the app log says when Skia drawing is on (`SkiaCanvas: ATL_SKIA=1 ...`).
- `Picture` works: it was a stub (`beginRecording` drew into a throwaway bitmap, `Canvas.drawPicture` drew nothing), so what
  apps and libraries recorded was lost. It records into a render node, or with Skia on into an `SkPicture` that Skia
  replays exactly (blend modes, layers). Also `PictureDrawable`, `Bitmap.createBitmap(Picture)`.
- `Canvas` checks its arguments as Android does (bad offsets, strides or counts in `drawBitmap(int[]...)`, meshes, vertices,
  `drawPosText`, `drawTextRun`, recycled bitmaps) and `drawBitmap(int[]...)` draws; a `drawRect` with the SRC or SRC_OVER
  blend mode draws as a plain fill (it drew nothing, so a bitmap filled with SRC rects stayed empty).
- Android CTS `CtsUiRenderingTestCases` (419 tests, 392 ran to a result before the run was stopped, the rest hang): 62 passed
  before these changes, **224 with Skia drawing on** (BlendModeTest 29 of 29, XfermodeTest 28 of 28, ColorFilterAlphaTest
  23 of 24, CanvasTests 63 of 71, ExactCanvasTests 15 of 19). With Skia off the same build passes fewer: XfermodeTest 2 of 28, ColorFilterAlphaTest 4 of 24 (they test blend modes
  and color filters).
- The runtime build makes `libatlskia.so` (6-8 minutes, cached): Skia (pinned in `atlskia/skia.env`, branch m160) built
  for armv7 softfp with clang, linked statically; it needs only FreeType, fontconfig and zlib from the image.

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
