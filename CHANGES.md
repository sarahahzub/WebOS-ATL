# Changes

Release notes: the section of a version is the text of its GitHub release.

## 0.2.126

Faster app starts, closer to Android.

- App classes load in ART's native path, as on Android (each class used to go through Java and a slow
  "class not found" message)
- The TLS certificate store is read once and buffered: React Native apps such as NetMirror no longer stay on
  a white screen
- Debug logging is off unless asked for, as on Android; APK resources open without a second signature check
- LG's USB files are downloaded from LG by the manager instead of being shipped
- When the manager can't open, a toast on the TV names the main error (also in the report)

## 0.2.125

First release without root. Runs in Developer Mode; each Android app becomes its own webOS app.

- Android TV style D-pad focus, or the Magic Remote pointer; BACK works in every app
- Hardware video through LG's decoder, GPU drawing, WebViews on the TV's own web engine
- Apps added from your phone (.apk, .apks, .xapk, .apkm); app data can move to USB
- Faster starts: the web engine starts only when an app shows a page, and the manager prepares apps again after
  an update
- Clean uninstall: removing the manager removes its Android apps
- One-tap problem reports (see REPORTING.md)
