#!/usr/bin/env python3
"""Bench test for a quality switch: the app closes its codec and opens one of another size while its audio track plays on
(ExoPlayer, when the codec was configured for one quality), against the stub pipeline (no TV needed).

  python3 native/atlvdec/resizetest.py [<atlvdec-sfstub>]     (Linux; builds the helper with the host gcc)

The pipeline must go on with the sound in it: no second Load, the picture's place changes with the first frame of the
new size, picture and sound within 20 ms, no long gap. A pipeline that shows nothing of the new size, or reports an
error, is replaced by a fresh one which shows it, and is not asked again. Streams it cannot take get a fresh one as before."""
import os
import statistics
import struct
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

import avbtest as T

S360, S576, S1080 = (640, 360), (1024, 576), (1920, 1080)


class Player(T.Player):
    """avbtest's, with a picture size; sound=False: the clock is the system's, as with the sound on ALSA (Mode A)"""
    size = S576
    sound = True

    def feed_video(self):
        while self.fed < len(self.order) and self.order[self.fed] <= self.rel + 24:
            i = self.order[self.fed]
            pts = self.frames[i]
            nal = 0x65 if i % 4 == 0 else 0x41 if i % 4 == 3 else 0x01
            T.send(self.vs, T.AVD_FEED, T.au(pts, nal, self.size), int(pts))
            self.fed += 1

    def media_now_us(self):
        if self.sound:
            return super().media_now_us()
        return self.media_start_us + ((time.monotonic_ns() - self.t0) / 1000 if self.playing else 0)

    def write_audio(self):
        if self.sound:
            super().write_audio()

    def step(self):
        self.feed_video()
        self.write_audio()
        self.release_video()
        if not self.playing and self.first_shown and time.monotonic() >= getattr(self, "play_from", 0):
            if self.sound:
                self.t.cmd("P")
            else:
                self.t0 = time.monotonic_ns()
            self.playing = True

    def pause(self):
        if self.sound:
            self.t.cmd("S")
        else:
            self.media_start_us = self.media_now_us()
        self.playing = False

    def video_from(self, key_us):
        """the same position, frames from key_us on in a new codec"""
        n0 = int(round(key_us / T.FRAME_US))
        self.frames = [i * T.FRAME_US for i in range(n0, n0 + 2000)]
        self.fed = self.rel = 0
        self.first_shown = False
        self.target_us = 0


runs = []


class Run:
    def __init__(self, exe, cli, sound=True, codec=1, size=S576, fps=T.FPS_MILLI, env=None):
        self.tmp = tempfile.mkdtemp(prefix="resizetest-")
        self.sock, self.logf = self.tmp + "/v", self.tmp + "/p.log"
        open(self.tmp + "/winid", "w").write("stub_window_1\n")
        self.env = dict(os.environ, APPID="io.github.sarahahzub.webosatl.app.test", ATLVDEC_WINID_FILE=self.tmp + "/winid", ATLVDEC_SDL="0",
                        ATLVDEC_EARLY="0", ATLVDEC_SF_DEBUG="1", SFSTUB_RATE="1.001", SFSTUB_DEC_FPS="200", **(env or {}))
        self.n = 0
        self.sound = sound
        self.start(exe)
        self.vs = self.open(size, codec, fps)
        self.t = T.Track(cli)
        self.t.cmd("V " + self.sock)
        self.pl = Player(self.vs, self.t, self.sock)
        self.pl.size, self.pl.sound = size, sound
        self.pl.begin(10.0, 10.0)
        if sound:
            assert self.t.cmd("O 48000 2 12000 1") == "ok"
        self.t_switch = []

    def start(self, exe):
        """each process of the helper logs its frames to a file of its own (a fresh one starts the stub's log again)"""
        wrap = self.tmp + "/run.sh"
        open(wrap, "w").write("#!/bin/sh\nexec %s %s\n" % (exe, self.sock))
        self.fifo = self.tmp + "/all.log"
        self.env["SFSTUB_LOG"] = self.logf
        self.p = subprocess.Popen([exe, self.sock], env=self.env, stderr=open(self.tmp + "/err", "w"))
        runs.append(self)

    def open(self, size, codec=1, fps=T.FPS_MILLI):
        s = T.connect(self.sock)
        o = struct.pack("<IIIII8B", codec, size[0], size[1], 3 if self.sound else 1, fps, 1, 1, 1, 0, 0, 0, 0, 0)
        T.send(s, T.AVD_OPEN, o + b"\0" * (56 - len(o)))
        st, msg = T.result(s, 20)
        assert st == 0, msg
        T.send(s, T.AVD_AREA, struct.pack("<4i", 0, 0, 1920, 1080))
        return s

    def switch(self, size, how="next", codec=1, fps=T.FPS_MILLI):
        """next: the new stream starts where the old one ended, the app rebuffers for a moment (PlayZ, 13:15 and 13:18);
        on: the same without a pause; behind: FLUSH, no CLOSE, the new stream starts 1.7 s behind the sound (13:22)"""
        pl, self.t_sw = self.pl, time.monotonic_ns()
        self.t_switch.append(self.t_sw)
        at = pl.frames[pl.rel]
        if how == "again":
            T.send(self.vs, T.AVD_FLUSH)
            pl.video_from(pl.media_now_us() - 0.6e6)
            return
        if how == "behind":
            T.send(self.vs, T.AVD_FLUSH)
            at = pl.media_now_us() - 1.7e6
            old = self.vs
            self.vs = self.open(size, codec, fps)
            old.close()
        else:
            T.send(self.vs, T.AVD_CLOSE)
            self.vs.close()
            self.vs = self.open(size, codec, fps)
        pl.vs, pl.size = self.vs, size
        pl.video_from(at)
        if how == "next":
            pl.pause()
            pl.play_from = time.monotonic() + 0.08
        self.opened = (time.monotonic_ns() - self.t_sw) / 1e6

    def lines(self):
        return [l.split() for l in open(self.logf)] if os.path.exists(self.logf) else []

    def log(self):
        return open(self.tmp + "/err").read()

    def region(self):
        return open(self.tmp + "/winid.region").read().split()[2:4]

    def gap(self, frm, to=None):
        at = sorted(int(l[2]) for l in self.lines() if l[0] == "P")
        return max([b - a for a, b in zip(at, at[1:]) if b > frm and (to is None or a < to)] or [10**12]) / 1e6

    def end(self):
        self.p.terminate()
        self.p.wait(5)


failed = []


def check(name, ok, detail=""):
    print("ok  " if ok else "FAIL", name, detail, flush=True)
    if not ok:
        failed.append(name)


def in_step(r, name, after=1.0, lim=20):
    """sound against picture after the switches"""
    offs, late, shown, _ = T.analyse(r.logf, [(t, int(after * 1e9)) for t in r.t_switch] + [(r.t_switch[0] - 10**11, 10**11 - 10**7)])
    v = [o for o, _ in offs]
    check(name + ": picture and sound", len(v) >= 3 and max(map(abs, v)) <= lim,
          "%d seconds, median %+.1f, worst %.1f ms" % (len(v), statistics.median(v) if v else 0, max(map(abs, v)) if v else 0))


def kept(exe, cli, how, limit, sizes=(S1080,), env=None):
    r = Run(exe, cli, env=env)
    r.pl.run_for(4.3)
    for s in sizes:
        r.switch(s, how)
        r.pl.run_for(5.5 if s == sizes[-1] else 2.2)
    n = "switch (%s%s%s)" % (how, ", %d sizes" % len(sizes) if len(sizes) > 1 else "", ", " + " ".join(env) if env else "")
    log = r.log()
    check(n + ": one pipeline", log.count("starfish: Load {") == 1 and "fresh process" not in log)
    check(n + ": the sound stays in it", r.t.cmd("W 1 0") != "-1")
    in_step(r, n)
    check(n + ": no long gap", r.gap(r.t_switch[0]) <= limit, "%.0f ms" % r.gap(r.t_switch[0]))
    sh = [l for l in r.lines() if l[0] == "S"]
    check(n + ": size", len(sh) == 1 + len(sizes) and r.region() == [str(x) for x in sizes[-1]], "%s, place %s" % (sh[-1][1:3], r.region()))
    late = [l for l in r.lines() if l[0] == "D" and int(l[2]) > r.t_switch[-1] + 1_000_000_000]
    check(n + ": none dropped after a second", not late, str(len(late)))
    f = r.sock + ".clock.sf"
    check(n + ": learnt", os.path.exists(f) and "resize 1" in open(f).read())
    r.end()


def refuses(exe, cli, kind):
    """a TV that does not take another size: a fresh pipeline shows it; the next switch does not try again"""
    r = Run(exe, cli, env={"SFSTUB_RESIZE": kind})
    r.pl.run_for(3.3)
    r.switch(S1080, "on")
    end = time.monotonic() + 9
    while time.monotonic() < end:
        r.pl.step()
        if r.pl.sound and int(r.t.cmd("W 0 0")) < 0:  # the fresh pipeline has no sound: the track goes on through ALSA
            r.pl.media_start_us, r.pl.t0 = r.last_us, time.monotonic_ns()
            r.pl.sound = False
        elif r.pl.sound:
            r.last_us = r.pl.media_now_us()
        time.sleep(.002)
    log = r.log()
    n = "switch refused (%s)" % kind
    check(n + ": a fresh pipeline", log.count("starfish: Load {") == 2 and "AUs handed over" in log)
    v = [l for l in r.lines() if l[0] == "P"]
    first = (int(v[0][2]) - r.t_sw) / 1e9 if v else 99
    check(n + ": shown there", len(v) > 60 and first < 5, "%d frames, after %.1f s" % (len(v), first))
    off = [(int(l[2]) - r.pl.t0) / 1e6 - (int(l[1]) - r.pl.media_start_us) / 1e3 for l in v[-60:]]
    check(n + ": in step again", off and max(map(abs, off)) < 60, "%.0f ms off at most" % max(map(abs, off or [999])))
    check(n + ": place", r.region() == ["1920", "1080"])
    r.switch(S576, "on")
    r.pl.run_for(1.5)
    check(n + ": not tried again", r.log().count("new size on the loaded pipeline") == 1 and r.log().count("starfish: Load {") == 3)
    r.end()


def same_size(exe, cli):
    """the app chooses its tracks again and ends at the same size: a flush, the sound goes on"""
    r = Run(exe, cli)
    r.pl.run_for(4.3)
    r.switch(S576, "again")
    r.pl.run_for(5.5)
    n = "the same size again"
    check(n + ": one pipeline", r.log().count("starfish: Load {") == 1)
    check(n + ": the sound stays in it", r.t.cmd("W 1 0") != "-1")
    in_step(r, n)
    r.end()


def video_only(exe, cli, how):
    r = Run(exe, cli, sound=False)
    r.pl.run_for(4)
    r.switch(S1080, how)
    r.pl.run_for(6)
    n = "video only (%s)" % how
    check(n + ": one pipeline", r.log().count("starfish: Load {") == 1)
    v = [l for l in r.lines() if l[0] == "P"][-60:]
    off = [(int(l[2]) - r.pl.t0) / 1e6 - (int(l[1]) - r.pl.media_start_us) / 1e3 for l in v]
    check(n + ": in step", max(map(abs, off)) < 30, "%.0f ms off at most, gap %.0f ms" % (max(map(abs, off)), r.gap(r.t_sw)))
    check(n + ": place", r.region() == ["1920", "1080"])
    r.end()


def others(exe, cli, name, **kw):
    """what the loaded pipeline does not take gets a fresh one, as before"""
    first = {k[2:]: v for k, v in kw.items() if k.startswith("a_")}
    then = {k[2:]: v for k, v in kw.items() if k.startswith("b_")}
    r = Run(exe, cli, **first)
    r.pl.run_for(1.5)
    r.switch(then.pop("size", S1080), "on", **then)
    time.sleep(.6)
    check(name + ": a fresh pipeline", "fresh process" in r.log() and "new size on" not in r.log())
    r.end()


def main():
    with tempfile.TemporaryDirectory() as out:
        exe, cli = T.build(out)
        if len(sys.argv) > 1:
            exe = sys.argv[1]
        jobs = [(kept, "next", 330), (kept, "on", 330), (kept, "behind", 700), (kept, "next", 330, (S1080, S360, S576, S1080)),
                (kept, "on", 330, (S360,)), (kept, "next", 700, (S1080,), {"SFSTUB_PREROLL": "0"}),
                (kept, "next", 700, (S1080,), {"SFSTUB_CB_LATE_MS": "120"}),
                (same_size,), (refuses, "0"), (refuses, "error"), (video_only, "next"), (video_only, "behind"),
                (others, "another codec"), (others, "50 after 25 fps"), (others, "4K after full HD"), (others, "turned off")]
        kw = {"another codec": dict(b_codec=2), "50 after 25 fps": dict(a_fps=25000, b_fps=50000),
              "4K after full HD": dict(b_size=(3840, 2160)), "turned off": dict(a_env={"ATLVDEC_SF_RESIZE": "0"})}
        with ThreadPoolExecutor(3) as pool:  # they mostly wait
            for f in [pool.submit(j[0], exe, cli, *j[1:], **(kw[j[1]] if j[0] is others else {})) for j in jobs]:
                try:
                    f.result()
                except Exception as e:  # its helper would keep the caller's pipes open
                    check("a case broke off", False, repr(e))
        for r in runs:
            if r.p.poll() is None:
                r.p.kill()
    print("PASS" if not failed else "FAIL: " + ", ".join(failed))
    sys.exit(bool(failed))


if __name__ == "__main__":
    main()
