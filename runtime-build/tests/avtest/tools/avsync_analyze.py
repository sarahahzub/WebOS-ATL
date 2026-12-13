#!/usr/bin/env python3
"""Measure A/V sync from a recording of the TV playing avtest's flash-and-beep clip (a phone filming the screen
with its microphone on: what the eye and ear get, not what the runtime thinks).

  python3 avsync_analyze.py <recording> [--every 2.0] [--beep-hz 1000] [--csv out.csv]

Needs ffmpeg. Flashes: frames whose mean brightness jumps well above the running level (the whole screen goes white
for one frame every 2 s). Beeps: 1 kHz energy (band-pass, 5 ms windows) rising above the noise floor. Each flash is
paired with the beep nearest to it (within half the period); offset = flash - beep, positive when the picture comes
after the sound. A phone at 30 fps sees a 1-frame flash with up to 33 ms of uncertainty (at 60/120/240 fps 17/8/4 ms):
film at the highest frame rate the phone has. Prints each pair and the median, mean, spread and drift."""
import argparse
import statistics
import struct
import subprocess
import sys


def video_flashes(path):
    """(time, brightness) of frames that jump above the running level"""
    p = subprocess.run(["ffmpeg", "-hide_banner", "-nostats", "-i", path, "-an", "-vf",
                        "scale=160:-1,signalstats,metadata=print:key=lavfi.signalstats.YAVG", "-f", "null", "-"],
                       capture_output=True, text=True)
    t, ys = None, []
    for line in p.stderr.splitlines():
        if "pts_time:" in line:
            t = float(line.split("pts_time:")[1].split()[0])
        elif "YAVG=" in line and t is not None:
            ys.append((t, float(line.split("=")[1])))
            t = None
    if not ys:
        sys.exit("no video frames read from %s" % path)
    flashes, base = [], ys[0][1]
    for i, (t, y) in enumerate(ys):
        if y > base + max(25.0, base * 0.5) and (not flashes or t - flashes[-1] > 0.5):
            # the rising edge: the first frame clearly brighter; split the frame interval if the previous one was half way
            prev = ys[i - 1][1] if i else base
            frac = 0.0 if prev < base + 5 else 0.5
            dt = ys[i][0] - ys[i - 1][0] if i else 0
            flashes.append(t - frac * dt)
        base = base * 0.9 + y * 0.1 if y < base + 25 else base
    return flashes, len(ys) / (ys[-1][0] - ys[0][0] + 1e-9)


def start_time(path, kind):
    p = subprocess.run(["ffprobe", "-v", "error", "-select_streams", kind + ":0", "-show_entries", "stream=start_time",
                        "-of", "csv=p=0", path], capture_output=True, text=True)
    try:
        return float(p.stdout.strip().splitlines()[0])
    except (ValueError, IndexError):
        return 0.0


def audio_beeps(path, hz):
    """onsets of the beeps, on the file's timeline (decoded audio starts at 0: add the stream's start time)"""
    rate = 8000
    t0 = start_time(path, "a")
    p = subprocess.run(["ffmpeg", "-hide_banner", "-nostats", "-i", path, "-vn", "-ac", "1", "-ar", str(rate), "-af",
                        "bandpass=f=%d:width_type=q:w=8" % hz, "-f", "s16le", "-"], capture_output=True)
    pcm = p.stdout
    n = len(pcm) // 2
    if not n:
        sys.exit("no audio read from %s" % path)
    s = struct.unpack("<%dh" % n, pcm[:2 * n])
    win = rate // 200  # 5 ms
    e = [sum(abs(v) for v in s[i:i + win]) / win for i in range(0, n - win, win)]
    floor = statistics.median(e) + 1
    peak = sorted(e)[int(len(e) * 0.995)]
    thr = floor + (peak - floor) * 0.3
    beeps = []
    for i, v in enumerate(e):
        if v > thr and (i == 0 or e[i - 1] <= thr):
            t = i * win / rate
            if not beeps or t - beeps[-1] > 0.5:
                # back to where it started rising (above 10 % of the way)
                j = i
                while j > 0 and e[j - 1] > floor + (peak - floor) * 0.1:
                    j -= 1
                beeps.append(t0 + j * win / rate)
    return beeps


def main():
    a = argparse.ArgumentParser()
    a.add_argument("recording")
    a.add_argument("--every", type=float, default=2.0)
    a.add_argument("--beep-hz", type=int, default=1000)
    a.add_argument("--csv")
    o = a.parse_args()
    fl, fps = video_flashes(o.recording)
    bp = audio_beeps(o.recording, o.beep_hz)
    pairs = []
    for f in fl:
        b = min(bp, key=lambda x: abs(x - f), default=None)
        if b is not None and abs(f - b) < o.every / 2:
            pairs.append((f, b, (f - b) * 1000))
    print("recording %.1f fps: %d flashes, %d beeps, %d pairs (a frame is %.1f ms: that is the resolution)" %
          (fps, len(fl), len(bp), len(pairs), 1000 / fps))
    for f, b, d in pairs:
        print("  flash %8.3f s  beep %8.3f s  offset %+7.1f ms" % (f, b, d))
    if len(pairs) >= 2:
        ds = [d for _, _, d in pairs]
        drift = (pairs[-1][2] - pairs[0][2]) / max(pairs[-1][0] - pairs[0][0], 1e-9)
        print("offset median %+.1f ms, mean %+.1f ms, spread (p10..p90) %+.1f..%+.1f ms, drift %+.2f ms/min "
              "(positive: picture after sound)" % (statistics.median(ds), statistics.mean(ds),
                                                   sorted(ds)[len(ds) // 10], sorted(ds)[(len(ds) * 9) // 10], drift * 60))
    if o.csv:
        with open(o.csv, "w") as c:
            c.write("flash_s,beep_s,offset_ms\n")
            for f, b, d in pairs:
                c.write("%.4f,%.4f,%.2f\n" % (f, b, d))
    return 0 if pairs else 1


if __name__ == "__main__":
    sys.exit(main())
