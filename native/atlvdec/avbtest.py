#!/usr/bin/env python3
"""Bench test for Mode B (proto.h): the app's audio in the video's Starfish pipeline, against the stub pipeline
(sf_stub.c), no TV needed.

  python3 native/atlvdec/avbtest.py [--keep]          (builds atlvdec-sfstub and avbclient with the host gcc)
  env AVBTEST_RATE (the pipeline's clock against CLOCK_MONOTONIC, 1.003), AVBTEST_FPS_MILLI (29970),
  AVBTEST_ENC (1 PCM; 5 AC-3 or 6 E-AC-3, as passthrough tracks send them), AVBTEST_BACKLOG_S (0.4: the key frame is
  this far before each start; long-GOP streams: up to 8), AVBTEST_SEEK_BACKLOG_S (the same for the seek to 40 s
  only; long-GOP seeks: up to ~14), AVBTEST_SKIP_FPS (the app releases decode-only frames at most this fast; 0 = at
  once; a React Native player on the TV: ~90), AVBTEST_SKIP_STALL_S (the app stops that long halfway through the skipping: the
  helper guesses the start and the picture catches up), AVBTEST_EXO_POLL=1 (the app's clock as ExoPlayer keeps it: one
  timestamp when the position moves, extrapolated, a new one every 10 s), AVBTEST_EXO_BIAS_MS (with it: that first
  timestamp so far behind; the picture follows the wrong clock until the helper's check 11 s in, so the run fails on
  those seconds: read the offsets per second after them), and the stub's SFSTUB_DEC_FPS (the decoder's speed, 0 =
  at once; the TV's: ~200), SFSTUB_PREROLL, SFSTUB_TTD, SFSTUB_SEEK, SFSTUB_PLAY_JUMP_MS, SFSTUB_CB_LATE_MS (the first
  frame reports of each start come late: with AVBTEST_EXO_POLL=1 the case a React Native player showed in 0.2.205) (sf_stub.c)

Plays ExoPlayer: OPEN with AVD_OPEN_AUDIO, the audio track through ATL's own Mode B code (atl_avb.c in avbclient),
video frames released on the audio position that code gives, AAC-sized PCM writes kept ~1 s ahead. Starts at 10 s
of content (decoded from a key frame BACKLOG before it, as a resumed video), pauses 1.5 s, seeks to 40 s (ExoPlayer pauses,
flushes and releases its track and makes a new one), plays on. PCM has a marker sample at the start of every second
of content; the app then writes no audio for 1.2 s (the clock must wait for it), and seeks once more, to 70 s. The stub logs when each one plays and when each video frame is shown. The offset between a marker and
the picture of the same instant is what a viewer gets.

Pass: the clock held while the audio ran out and played on after; |offset| median within 5 ms and max within 20 ms, outside the first 0.5 s after each start; no frame or audio
piece late in the pipeline; the position never goes back and moves within 5 ms of the clock between reads while
playing; a second track while one plays is refused; a video with no audio track loads video only after the wait, or as soon as
its frames are shown in a row."""
import os
import shutil
import socket
import statistics
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
AVD_OPEN, AVD_FEED, AVD_AREA, AVD_FLUSH, AVD_CLOSE, AVD_DUE, AVD_AOPEN, AVD_RESULT = 1, 2, 3, 4, 5, 6, 9, 16
RATE = 48000
FPS_MILLI = int(os.environ.get("AVBTEST_FPS_MILLI", "29970"))
ENC = int(os.environ.get("AVBTEST_ENC", "1"))  # 5 AC-3, 6 E-AC-3: fake sync frames carry the markers
BACKLOG_S = float(os.environ.get("AVBTEST_BACKLOG_S", "0.4"))
# the first seek's key frame this far before its target (a long GOP: long-GOP streams need up to ~14 s), with the
# decode-only frames released at most SKIP_FPS a second (as fast as the app's decoder gets through them; 0: at once)
SEEK_BACKLOG_S = float(os.environ.get("AVBTEST_SEEK_BACKLOG_S", str(BACKLOG_S)))
SKIP_FPS = float(os.environ.get("AVBTEST_SKIP_FPS", "0"))
# halfway through the seek's skipping the app stalls this long (past the helper's patience: it guesses the start, then
# the picture must catch up with the sound)
SKIP_STALL_S = float(os.environ.get("AVBTEST_SKIP_STALL_S", "0"))
# 1: the app's clock is ExoPlayer's (AudioTimestampPoller): one AudioTimestamp once the position moves, then the
# system clock from there, a new timestamp every 10 s. 0: the track's position at every read
EXO_POLL = os.environ.get("AVBTEST_EXO_POLL", "0") == "1"
EXO_BIAS_US = float(os.environ.get("AVBTEST_EXO_BIAS_MS", "0")) * 1000  # its first timestamp of a start that far behind
FRAME_US = 1000000000 / FPS_MILLI


def build(tmp):
    exe, cli = os.path.join(tmp, "atlvdec-sfstub"), os.path.join(tmp, "avbclient")
    w = ["-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Werror", "-Wno-format-truncation"]
    subprocess.check_call(["gcc"] + w + ["-DNDL_STUB", "-DSF_STUB", "-rdynamic", "-o", exe] +
                          [os.path.join(HERE, f) for f in ("atlvdec.c", "sf.c", "acb.c", "caps.c", "ssguard.c", "tg_vm.c", "ndl_stub.c", "sf_stub.c")] +
                          ["-ldl", "-lpthread"])
    subprocess.check_call(["gcc"] + w + ["-o", cli, os.path.join(HERE, "avbclient.c"), os.path.join(HERE, "atl_avb.c"), "-lpthread"])
    return exe, cli


def send(s, typ, payload=b"", pts=0):
    s.sendall(struct.pack("<IIq", typ, len(payload), pts) + payload)


def result(s, timeout=5):
    s.settimeout(timeout)
    d = b""
    while len(d) < 80:
        c = s.recv(80 - len(d))
        if not c:
            raise RuntimeError("helper closed the connection")
        d += c
    return struct.unpack("<i", d[16:20])[0], d[20:80].split(b"\0")[0].decode()


def open_msg(flags, fps_milli=FPS_MILLI):
    o = struct.pack("<IIIII", 1, 1920, 1080, flags, fps_milli) + struct.pack("<8B", 1, 1, 1, 0, 0, 0, 0, 0)
    return o + b"\0" * (56 - len(o))


def au(pts_us, nal=0x65, size=None):
    """an AU whose NAL header is `nal` (0x65 IDR, 0x41 a reference P slice, 0x01 a B slice no frame refers to); the
    stub reads the content pts from bytes 5..12, and the picture's size if there is one"""
    s = b"SIZE" + struct.pack("<HH", *size) if size else b""
    return b"\x00\x00\x00\x01" + bytes([nal]) + int(pts_us).to_bytes(8, "little", signed=True) + s + b"\x00" * 200


def connect(path):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    for _ in range(100):
        try:
            s.connect(path)
            return s
        except OSError:
            time.sleep(0.05)
    raise RuntimeError("helper did not listen on " + path)


class Track:
    """ATL's AudioTrack side (atl_avb.c) in avbclient"""

    def __init__(self, cli):
        self.p = subprocess.Popen([cli], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def cmd(self, c):
        self.p.stdin.write(c + "\n")
        self.p.stdin.flush()
        return self.p.stdout.readline().strip()

    def position(self):
        w, d = map(int, self.cmd("D").split())
        return w - d, w

    def close(self):
        self.cmd("C")
        self.p.stdin.close()
        self.p.wait(5)


class Player:
    """ExoPlayer's renderers: video released on the audio clock, audio kept ~1 s ahead"""

    def __init__(self, vs, track, sock):
        self.vs, self.t, self.sock = vs, track, sock
        self.clock = []  # (ns, position us) while playing
        self.starts = []  # content seconds at which playback (re)started
        self.windows = []  # (key us, target us): decoded, never shown

    def begin(self, target_s, key_s):
        """a new position: video from the key frame before it, audio from it"""
        self.target_us = target_s * 1e6
        self.media_start_us = target_s * 1e6
        n0 = int(round(key_s * 1e6 / FRAME_US))
        self.frames = [i * FRAME_US for i in range(n0, n0 + 2000)]  # presentation order
        self.order = []  # decode order: I P B B
        for g in range(0, len(self.frames) - 4, 4):
            self.order += [g, g + 3, g + 1, g + 2]
        self.fed = 0
        self.rel = 0
        self.audio_frame = int(round(target_s * RATE))  # content frame of the next write
        self.first_shown = False
        self.playing = False
        self.starts.append(target_s)
        self.windows.append((self.frames[0], target_s * 1e6))  # from the key frame (the frame nearest key_s)

    def feed_video(self):
        while self.fed < len(self.order) and self.order[self.fed] <= self.rel + 24:
            i = self.order[self.fed]
            pts = self.frames[i]
            nal = 0x65 if i % 4 == 0 else 0x41 if i % 4 == 3 else 0x01  # I P B B
            send(self.vs, AVD_FEED, au(pts, nal), int(pts))
            self.fed += 1

    def write_audio(self):
        if time.monotonic() < getattr(self, "starve_until", 0):
            return  # the app's audio decoder is starved: nothing written
        while True:
            n = int(self.t.cmd("W 1024 %d" % self.audio_frame))
            if n <= 0:
                return
            self.audio_frame += n
            if n < 1024:
                return

    def media_now_us(self):
        before = time.monotonic_ns()
        pos_frames, _ = self.t.position()
        pos_us = pos_frames * 1e6 / RATE
        if self.playing:
            self.clock.append(((before, time.monotonic_ns()), pos_us))  # the track's own position (checked: smooth, forward)
        if EXO_POLL:
            now = time.monotonic_ns()
            ts = getattr(self, "ts", None)
            if ts is None or ts[2] is not self.t or not self.playing:
                ts = None if pos_us <= 0 or not self.playing else (pos_us - EXO_BIAS_US, now, self.t)
                self.ts = ts
            elif now - ts[1] >= 10_000_000_000:
                self.ts = ts = (pos_us, now, self.t)
            if ts is not None:
                pos_us = ts[0] + (now - ts[1]) / 1000
        return self.media_start_us + pos_us

    def release_video(self):
        while self.rel < len(self.frames):
            pts = self.frames[self.rel]
            if pts < self.target_us - 1:  # before the target: decoded, not shown
                if SKIP_STALL_S > 0 and self.target_us == 40e6:
                    half = (self.target_us - self.frames[0]) / 2 + self.frames[0]
                    if pts >= half and not getattr(self, "stalled", False):
                        self.stalled, self.stall_until = True, time.monotonic() + SKIP_STALL_S
                    if time.monotonic() < getattr(self, "stall_until", 0):
                        return
                if SKIP_FPS > 0:
                    t = time.monotonic()
                    if t - getattr(self, "skip_t", 0) < 1 / SKIP_FPS:
                        return
                    self.skip_t = t
                send(self.vs, AVD_DUE, struct.pack("<q", 0), int(pts))
                self.rel += 1
                continue
            now = time.monotonic_ns()
            if not self.playing:
                if self.first_shown:
                    return
                send(self.vs, AVD_DUE, struct.pack("<q", now), int(pts))  # the first frame, at once
                self.first_shown = True
                self.rel += 1
                return
            early = pts - self.media_now_us()
            if early < -30000:  # late: dropped by the app
                send(self.vs, AVD_DUE, struct.pack("<q", 0), int(pts))
                self.dropped_app = getattr(self, "dropped_app", 0) + 1
                self.rel += 1
                continue
            if early > 50000:
                return
            send(self.vs, AVD_DUE, struct.pack("<q", now + int(early * 1000)), int(pts))
            self.rel += 1

    def step(self):
        self.feed_video()
        self.write_audio()
        self.release_video()
        if not self.playing and self.first_shown and (self.audio_frame / RATE - self.media_start_us / 1e6) >= 0.25:
            self.t.cmd("P")
            self.playing = True

    def run_for(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.step()
            time.sleep(0.002)


def analyse(logf, starts_ns, stops_ns=(), windows=()):
    # a start is its monotonic ns (the 0.5 s after it are left out) or (ns, how long to leave out)
    spans = [s if isinstance(s, tuple) else (s, 500_000_000) for s in starts_ns]
    vids, marks, late, shown_early = [], [], 0, 0
    for line in open(logf):
        f = line.split()
        if f[0] == "P":
            vids.append((int(f[1]), int(f[2])))
            if any(k - 1 <= int(f[1]) < t - 1 for k, t in windows):
                shown_early += 1  # a frame from before a start was shown
        elif f[0] == "D":
            c = int(f[1])
            if not any(k - 1 <= c < t - 1 for k, t in windows):  # before a start: decoded, never shown
                late += 1
        elif f[0] == "M":
            marks.append(int(f[1]))
        elif f[0] == "L":
            late += 1
            marks.append(int(f[1]))
    vids.sort(key=lambda v: v[1])
    offs = []
    for m in marks:
        # the content second this marker starts: the frames shown around the time it played
        near = [v for v in vids if abs(v[1] - m) < 400_000_000]
        if len(near) < 4:
            continue
        sec = round(sum(c for c, _ in near) / len(near) / 1e6)
        span = sorted(near)
        for (c0, t0), (c1, t1) in zip(span, span[1:]):
            if c0 <= sec * 1e6 <= c1 and c1 > c0 and 0 < c1 - c0 < 3 * FRAME_US:
                tv = t0 + (sec * 1e6 - c0) * (t1 - t0) / (c1 - c0)
                if any(s <= m < s + d for s, d in spans):
                    break
                # a stop cuts the piece the marker is in (the stub places markers from the piece's start; AC-3 frames)
                if any(abs(m - s) < 300_000_000 for s in stops_ns):
                    break
                offs.append(((m - tv) / 1e6, sec))
                break
    return offs, late, len(vids), shown_early


def clock_check(samples):
    """(reads that went backwards, worst step off the clock in ms, times the position stood still for over 10 ms)"""
    back, worst, stood, since = 0, 0.0, 0, None
    pairs = list(zip(samples, samples[1:]))
    still = [p1 == p0 > 0 for (_, p0), (_, p1) in pairs]
    for k, (((_, a0), _), ((b1, _), _)) in enumerate(pairs):
        since = (since or a0) if still[k] else None
        if since and b1 - since > 10_000_000 and not (still[k - 1] and pairs[k - 1][1][0][0] - since > 10_000_000):
            stood += 1
    # a read takes until the client answers, longer on a busy machine: the position is from some time between its two
    # times, and only what no time in between explains is the clock's
    for k, (((b0, a0), p0), ((b1, a1), p1)) in enumerate(pairs):
        if p1 < p0:
            back += 1
        if any(still[max(0, k - 1):k + 2]):
            continue  # the sound ran out: it stops and goes on somewhere in these reads
        if a1 - b0 < 50_000_000 and p0 > 0:  # consecutive reads while playing
            step = (p1 - p0) * 1000
            worst = max(worst, (step - (a1 - b0)) / 1e6, (b1 - a0 - step) / 1e6)
    return back, worst, stood


def main():
    keep = "--keep" in sys.argv
    tmp = tempfile.mkdtemp(prefix="avbtest-")
    exe, cli = build(tmp)
    sock, logf, winf = os.path.join(tmp, "vdec.sock"), os.path.join(tmp, "present.log"), os.path.join(tmp, "winid")
    open(winf, "w").write("stub_window_1\n")
    env = dict(os.environ, APPID="io.github.sarahahzub.webosatl.app.test", ATLVDEC_WINID_FILE=winf, ATLVDEC_SDL="0",
               ATLVDEC_EARLY="0", SFSTUB_LOG=logf, ATLVDEC_LINGER="0", ATLVDEC_SF_SAMEPROC="1",
               ATLVDEC_SF_PAIR_MS="700", SFSTUB_RATE=os.environ.get("AVBTEST_RATE", "1.003"))
    err = open(os.path.join(tmp, "atlvdec.log"), "w")
    p = subprocess.Popen([exe, sock], env=env, stderr=err)
    ok = True
    restarts, stops = [], []
    try:
        vs = connect(sock)
        send(vs, AVD_OPEN, open_msg(3))
        st, msg = result(vs)
        print("OPEN (ahead + audio) ->", st, msg)
        ok &= st == 0 and msg.endswith("audio")
        t = Track(cli)
        t.cmd("V " + sock)
        pl = Player(vs, t, sock)
        pl.begin(10.0, 10.0 - BACKLOG_S)
        for _ in range(20):  # the video codec starts first: AUs and the first frame before the track exists
            pl.feed_video()
            pl.release_video()
            time.sleep(0.01)
        r = t.cmd("O %d 2 %d %d" % (RATE, RATE // 4, ENC))
        print("audio track ->", r)
        ok &= r == "ok"
        restarts.append(time.monotonic_ns())
        pl.run_for(6)
        # a second media track while this one plays (a UI sound on the music stream): stays on ALSA
        t2 = Track(cli)
        t2.cmd("V " + sock)
        r2 = t2.cmd("O %d 2 %d %d" % (RATE, RATE // 4, ENC))
        print("second track while the first plays ->", r2)
        ok &= r2 == "no"
        t2.close()
        # pause 1.5 s
        stops.append(time.monotonic_ns())
        t.cmd("S")
        pl.playing = False
        time.sleep(1.5)
        t.cmd("P")
        pl.playing = True
        restarts.append(time.monotonic_ns())
        pl.run_for(5)
        # seek to 40 s: ExoPlayer pauses, flushes and releases its track, flushes the codec, makes a new track
        stops.append(time.monotonic_ns())
        t.cmd("S")
        t.cmd("F")
        t.close()
        send(vs, AVD_FLUSH)
        t = Track(cli)
        t.cmd("V " + sock)
        pl.t = t
        pl.clock.append((time.monotonic_ns(), -1))  # a new track: its position starts again
        pl.begin(40.0, 40.0 - SEEK_BACKLOG_S)
        time.sleep(0.2)  # rebuffering
        r = t.cmd("O %d 2 %d %d" % (RATE, RATE // 4, ENC))
        print("track after the seek ->", r)
        ok &= r == "ok"
        restarts.append(time.monotonic_ns())
        if SKIP_STALL_S > 0:
            # the helper guesses where the seek starts, the picture is off by half the backlog and catches up at 2x:
            # judged once it is there
            restarts[-1] = (restarts[-1], int((3.5 + SKIP_STALL_S + SEEK_BACKLOG_S) * 1e9))
        pl.run_for(8 + SEEK_BACKLOG_S * FPS_MILLI / 1000 / SKIP_FPS if SKIP_FPS > 0 else 8)
        if SKIP_STALL_S > 0:
            pl.run_for(SKIP_STALL_S + 4)
        # the app writes no audio for 1.2 s (a GC, a TV short of memory): the clock waits for it, as on Android
        pl.starve_until = time.monotonic() + 1.2
        pl.run_for(1.2)
        restarts.append(time.monotonic_ns())
        pl.run_for(4)
        # a second seek, to 70 s (the helper has learnt from the first)
        stops.append(time.monotonic_ns())
        t.cmd("S")
        t.cmd("F")
        t.close()
        send(vs, AVD_FLUSH)
        t = Track(cli)
        t.cmd("V " + sock)
        pl.t = t
        pl.clock.append((time.monotonic_ns(), -1))
        pl.begin(70.0, 70.0 - BACKLOG_S)
        time.sleep(0.2)
        r = t.cmd("O %d 2 %d %d" % (RATE, RATE // 4, ENC))
        ok &= r == "ok"
        restarts.append(time.monotonic_ns())
        pl.run_for(4)
        t.cmd("S")
        t.close()
        send(vs, AVD_CLOSE)
        vs.close()
        time.sleep(0.3)
        # a Mode B video with no audio track: video only after the wait, and a late track stays on ALSA
        vs = connect(sock)
        send(vs, AVD_OPEN, open_msg(3))
        st, msg = result(vs)
        time.sleep(0.9)
        t = Track(cli)
        t.cmd("V " + sock)
        r = t.cmd("O %d 2 %d %d" % (RATE, RATE // 4, ENC))
        print("a track after the wait ->", r)
        ok &= r == "no"
        t.close()
        send(vs, AVD_CLOSE)
        vs.close()
        time.sleep(0.3)
        # frames shown in a row without a track: no sound will come, the Load does not wait to the end. One shown frame
        # alone is what a player with sound does before its track is there
        for frames, want in ((14, "no"), (1, "ok")):
            vs = connect(sock)
            send(vs, AVD_OPEN, open_msg(3))
            result(vs)
            t0 = time.monotonic_ns()
            for i in range(14):
                send(vs, AVD_FEED, au(int(i * FRAME_US)), int(i * FRAME_US))
                if i < frames:
                    send(vs, AVD_DUE, struct.pack("<q", t0 + int(i * FRAME_US * 1000) + 30000000), int(i * FRAME_US))
                time.sleep(FRAME_US / 1e6)
            t = Track(cli)
            t.cmd("V " + sock)
            r = t.cmd("O %d 2 %d %d" % (RATE, RATE // 4, ENC))
            print("a track %.2f s after the OPEN, %d frames shown -> %s" % ((time.monotonic_ns() - t0) / 1e9, frames, r))
            ok &= r == want
            t.close()
            send(vs, AVD_CLOSE)
            vs.close()
            time.sleep(0.3)
    finally:
        p.terminate()
        p.wait(5)
        err.close()
    offs, late, shown, early = analyse(logf, restarts, stops, pl.windows)
    vals = [o for o, _ in offs]
    clk = [(t, q) for t, q in pl.clock]
    segs, cur = [], []
    for t_, q in clk:
        if q < 0:
            segs.append(cur)
            cur = []
        else:
            cur.append((t_, q))
    segs.append(cur)
    back, worst, stood = 0, 0.0, 0
    for sgm in segs:
        b, w, s = clock_check(sgm)
        back, worst, stood = back + b, max(worst, w), stood + s
    med = statistics.median(abs(v) for v in vals) if vals else 99
    mx = max(abs(v) for v in vals) if vals else 99
    print("A/V offset over %d markers (sound later = +): median |%.1f| ms, mean %+.1f ms, max |%.1f| ms; %d frames shown, "
          "%d late in the pipeline, %d from before a start shown, %d dropped by the app" % (
              len(vals), med, statistics.mean(vals) if vals else 0, mx, shown, late, early, getattr(pl, "dropped_app", 0)))
    print("  per second of content:", " ".join("%d:%+.1f" % (s, o) for o, s in offs))
    print("position: %d reads, %d backwards, worst step off the clock %.2f ms, stood still %d times" % (sum(len(s) for s in segs), back, worst, stood))
    log = [l.strip() for l in open(os.path.join(tmp, "atlvdec.log")) if "Mode B" in l or "audio:" in l or "AOPEN" in l]
    for l in log[:24]:
        print("   ", l[:220])
    has_wait = any("no audio track came" in l for l in log)
    ran_out = [l for l in open(os.path.join(tmp, "atlvdec.log")) if "audio ran out" in l or "audio came again" in l]
    for l in ran_out[:4]:
        print("   ", l.strip()[:200])
    ok &= stood <= sum("audio ran out" in l for l in ran_out)
    ok &= len(ran_out) >= 2 or os.environ.get("ATLVDEC_SF_UNDERRUN_MS") == "0"
    # with a stall the frames between the guessed start and the real one are shown (a guess cannot know them)
    # SFSTUB_PLAY_JUMP_MS: the stub's clock jumps past the first frames of each start, which come late (2 starts)
    jump_late = 2 * (int(os.environ.get("SFSTUB_PLAY_JUMP_MS", "0")) * 1000 // FRAME_US + 2)
    # SFSTUB_CB_LATE_MS: the first check finds the app's timestamp old and moves nothing (that is the point: 0.2.205
    # moved the picture 150 ms onto it), so the stub's start offset, up to 10 ms, stays until the app's clock is new
    med_max = 10 if int(os.environ.get("SFSTUB_CB_LATE_MS", "0")) else 5
    ok &= has_wait and len(vals) >= 12 and med <= med_max and mx <= 20 and late <= jump_late and \
        (early == 0 or SKIP_STALL_S > 0) and \
        back == 0 and worst <= 5
    print("PASS" if ok else "FAIL", "(logs in %s)" % tmp if keep or not ok else "")
    if ok and not keep:
        shutil.rmtree(tmp)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
