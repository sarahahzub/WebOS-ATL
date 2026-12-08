# Reporting a problem

A good report lets us fix an app without guessing. The manager collects everything for you; it takes about a
minute.

## 1. Make the problem happen with extra logging

1. On your phone or PC, open the manager page (the address and PIN are on the TV in **ATL WebOS**).
2. Under **Installed apps**, open the app's card and set **Extra logging** to **On**. It stays on for every start of
   the app, also after the TV restarts, until you set it to **Off**. Apps installed before 0.2.180 log only their next
   start until you tap **Reinstall** once.
3. Start the app on the TV and do what goes wrong (open the screen, play the video, press the key).
4. Close the app, or wait until it crashes or freezes.

## 2. Get the report

On the same app card:

- **Get report** downloads a zip: a summary plus the logs of the app's last 3 runs. **Attach this zip.**
- **Copy summary** copies a short text version (versions, TV, app, how the last runs ended, likely causes). Paste it
  into the issue when you can't attach a file.

If the manager itself or several apps misbehave, use **Report for all apps** at the bottom of the list.

Passwords, tokens, cookies, e-mail addresses, IP and MAC addresses, URL query strings and device IDs are blanked
in every file before you download it.

## 3. Open an issue

Open a new issue and pick **App report** (one app) or **TV report** (the manager or the TV). Include:

- **App:** its name and where the APK came from (the store, the site or the repository, and the file name)
- **What you did and what you saw:** blank screen, crash, frozen, no sound, keys do nothing, ...
- **What you expected** to happen
- **The report zip** (or the pasted summary)

One problem per issue. If an app has several problems, open several issues.

## Before you report

- Check [Known issues](README.md#known-issues): most games, many Flutter apps, apps with integrity checks (PairIP,
  Play Integrity), apps that need Google Play services and 64-bit-only apps don't work yet.
- Use the **armeabi-v7a** (32-bit ARM) or universal APK. The manager refuses an APK that has only x86 or 64-bit code.
- After a manager update, open the manager once and let it finish "preparing" your apps, then try again.
