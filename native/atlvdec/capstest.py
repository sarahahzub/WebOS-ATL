#!/usr/bin/env python3
"""Bench test for atlvdec's capability probe (caps.c) and its guards, no TV needed.

  python3 native/atlvdec/capstest.py [--keep]      (builds atlvdec-stub with the host gcc)

Runs the stub helper (NDL and Starfish stand-ins) against a fake TV filesystem (ATLVDEC_SYSROOT) and a fake
getConfigs (ATLVDEC_LUNA), then checks the JSON it writes for ATL (ATLVDEC_CAPS), the HELLO reply and OPEN:
  1. webOS 10.3.2: per-codec limits from the decoder probe (VP8 full HD only, told apart from the answer for no
     codec), the TV's flags from getConfigs, backend starfish;
  2. a second start on the same firmware reuses the TV's flags without asking again; a new firmware asks;
  3. a k5lp TV whose jail lacks /dev/rtkmem: no hardware video (HELLO "none", OPEN refused), and with it: works;
  4. webOS 4.4: NDL v2 is never called (OPEN in release-time mode refused), Starfish uses ACB without a window ID;
  5. webOS 3.4: the first video on LG's player is a trial; two failures turn hardware video off;
  6. a small picture is placed in the TV's menu layer;
  7. Dolby Vision: declared in the Load on a TV that has it, left out elsewhere, HDR10 when the TV refuses it."""
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import sftest

HERE = os.path.dirname(os.path.abspath(__file__))
AVD_OPEN, AVD_HELLO, AVD_RESULT = 1, 8, 16


def build(out):
    subprocess.check_call(["gcc", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Werror", "-Wno-format-truncation",
                           "-DNDL_STUB", "-DSF_STUB", "-rdynamic", "-o", out] +
                          [os.path.join(HERE, f) for f in ("atlvdec.c", "sf.c", "acb.c", "caps.c", "ssguard.c", "tg_vm.c", "ndl_stub.c", "sf_stub.c")] +
                          ["-ldl", "-lpthread"])


def build_plane(directory, *flags):
    subprocess.check_call(["gcc", "-shared", "-fPIC", "-Wall", "-Werror", *flags, "-o",
                           os.path.join(directory, "libAcbAPI.so.1"), os.path.join(HERE, "acb_stub.c")])


def msg(s, typ, payload=b""):
    s.sendall(struct.pack("<IIq", typ, len(payload), 0) + payload)
    s.settimeout(5)
    d = b""
    while len(d) < 80:
        c = s.recv(80 - len(d))
        if not c:
            raise RuntimeError("helper closed the connection")
        d += c
    st = struct.unpack("<i", d[16:20])[0]
    return st, d[20:80].split(b"\0")[0].decode()


def open_msg(codec, ahead):
    return struct.pack("<IIIII", codec, 1920, 1080, 1 if ahead else 0, 23976) + bytes(36)


class Helper:
    def __init__(self, exe, root, caps, env):
        self.sock = os.path.join(root, "s")
        self.log = open(os.path.join(root, "helper.log"), "a")
        e = dict(os.environ, ATLVDEC_SYSROOT=root + "/fs", ATLVDEC_CAPS=caps, APPID="test.app", ATLVDEC_SDL="0", ATLVDEC_NOSS="1",
                 ATLVDEC_WINID_FILE=os.path.join(root, "vwin"), LD_LIBRARY_PATH=root)
        e.update(env)
        self.p = subprocess.Popen([exe, self.sock], env=e, stderr=self.log, stdout=self.log)
        for _ in range(100):
            if os.path.exists(self.sock):
                break
            time.sleep(0.05)

    def ask(self, typ, payload=b""):
        s = socket.socket(socket.AF_UNIX)
        s.connect(self.sock)
        r = msg(s, typ, payload)
        s.close()
        return r

    def stop(self):
        self.p.terminate()
        self.p.wait(10)
        self.log.close()


def fs(root, release, machine, rtkmem):
    f = os.path.join(root, "fs")
    shutil.rmtree(f, ignore_errors=True)
    for d in ("var/run/nyx", "etc/prefs/properties", "dev"):
        os.makedirs(os.path.join(f, d))
    json.dump({"webos_release": release}, open(os.path.join(f, "var/run/nyx/os_info.json"), "w"))
    open(os.path.join(f, "etc/prefs/properties/machineName"), "w").write(machine + "\n")
    if rtkmem:
        open(os.path.join(f, "dev/rtkmem"), "w").close()


def wait_caps(caps, cond, t=5):
    end = time.time() + t
    while time.time() < end:
        try:
            j = json.load(open(caps))
            if cond(j):
                return j
        except (OSError, ValueError):
            pass
        time.sleep(0.05)
    return json.load(open(caps))


def check_plane(exe, root, caps, env, check):
    fs(root, "4.4.3", "o18", True)
    # The launcher sets the path, but 4.4's compositor never creates the file.
    config = dict(env, ATLVDEC_LUNA="0", ATLVDEC_LINGER="0", SFSTUB_WEBOS4="1",
                  ATLVDEC_WINID_FILE=os.path.join(root, "missing"))
    log = Path(root, "helper.log")
    h = Helper(exe, root, caps, config)
    try:
        with sftest.connect(h.sock) as sock:
            started = time.monotonic()
            st, reply = msg(sock, AVD_OPEN, sftest.open_v2(w=1280, h=720, fps_milli=50000))
            elapsed = time.monotonic() - started
            check("4.4 H.264 without a window ID (%.1f ms)" % (elapsed * 1000),
                  st == 0 and "starfish" in reply and elapsed < 2, reply)
            if not st:
                sftest.send(sock, sftest.AVD_AREA, struct.pack("<4i", 160, 90, 1600, 900))
                for i in range(20):
                    sftest.send(sock, sftest.AVD_FEED, sftest.au(i * 20000), i * 20000)
                start = time.monotonic_ns() + 30000000
                for i in range(20):
                    sftest.send(sock, sftest.AVD_DUE, struct.pack("<q", start + i * 20000000), i * 20000)
                    time.sleep(.02)
    finally:
        h.stop()
    trace = log.read_text().rsplit("acb-stub create", 1)[-1]
    check("4.4 Load holds the first picture without a window ID", '"windowId"' not in trace and
          '"pauseAtDecodeTime":true' in trace)
    check("4.4 ACB receives both formats", 'video {"width":1280}' in trace and 'audio {"channels":2}' in trace)
    check("4.4 ACB accepts a subrectangle", "window 160 90 1600 900 0" in trace)
    check("4.4 stub presented frames", "first frame presented" in trace)
    steps = ["initialize 42 10 test.app", "bind stub-media", "[sf-stub] Load ", "window 0 0 1920 1080 1",
             "LOADCOMPLETED", "sink 0", "state 1 1", "Play requested", "state 1 2", "state 1 0", "finalize", "destroy"]
    indices = [trace.find(step) for step in steps]
    check("4.4 ACB binding, sink and teardown in order", min(indices) >= 0 and indices == sorted(indices), str(indices))

    for flag, expected in [("ACBSTUB_NO_INIT", "initialize"), ("ACBSTUB_NO_BIND", "bind"), ("SFSTUB_NO_LOAD", "Load refused")]:
        h = Helper(exe, root, caps, dict(config, **{flag: "1"}))
        st, reply = h.ask(AVD_OPEN, open_msg(1, True))
        h.stop()
        trace = log.read_text().rsplit("acb-stub create", 1)[-1]
        check("4.4 clean failure on " + flag, st != 0 and expected in trace and trace.count("acb-stub destroy") == 1
              and trace.count("acb-stub finalize") == int(flag != "ACBSTUB_NO_INIT"), reply)

    h = Helper(exe, root, caps, dict(config, ATLVDEC_SF_PAIR_MS="5000"))
    st, reply = h.ask(AVD_OPEN, struct.pack("<IIIII", 1, 1280, 720, 3, 50000) + bytes(36))
    h.stop()
    trace = log.read_text().rsplit("acb-stub create", 1)[-1]
    check("4.4 closing before audio arrives frees ACB", st == 0 and "audio" in reply and
          "acb-stub finalize" in trace and "acb-stub destroy" in trace and "[sf-stub] Load " not in trace)

    build_plane(root, "-DACBSTUB_INCOMPLETE")
    h = Helper(exe, root, caps, config)
    _, hello = h.ask(AVD_HELLO)
    st, _ = h.ask(AVD_OPEN, open_msg(1, True))
    h.stop()
    check("4.4 incomplete ACB disables hardware", hello == "atlvdec 2 none" and st != 0
          and json.loads(Path(caps).read_text())["backend"] == "none", hello)
    fs(root, "5.5.0", "m16p", True)
    h = Helper(exe, root, caps, env)
    st, reply = h.ask(AVD_OPEN, open_msg(1, True))
    h.stop()
    check("5.5 uses the exported window without ACB", st == 0 and "starfish" in reply and
          '"windowId":"win1"' in log.read_text().rsplit("[sf-stub] Load ", 1)[-1], reply)


def check_trial(exe, root, caps, env, check):
    """webOS 3: the first video on LG's player is a trial, kept beside the capabilities file"""
    build_plane(root)
    fs(root, "3.4.3", "k2l", True)
    kept = Path(caps + ".player")
    config = dict(env, ATLVDEC_LUNA="0", ATLVDEC_LINGER="0", SFSTUB_WEBOS4="1", ATLVDEC_TRIAL_MS="500",
                  ATLVDEC_WINID_FILE=os.path.join(root, "missing"))

    def video(frames=130, kill=False, **extra):
        """one start of the helper with one video of `frames` frames: accepted, what is kept while it plays, and after it"""
        h = Helper(exe, root, caps, dict(config, **extra))
        with sftest.connect(h.sock) as sock:
            st, _ = msg(sock, AVD_OPEN, sftest.open_v2(w=1280, h=720, fps_milli=100000))
            start = time.monotonic_ns() + 100000000
            during = kept.read_text().split()[0] if kept.exists() else ""
            for i in range(frames if not st else 0):
                try:
                    sftest.send(sock, sftest.AVD_FEED, sftest.au(i * 10000), i * 10000)
                    sftest.send(sock, sftest.AVD_DUE, struct.pack("<q", start + i * 10000000), i * 10000)
                except OSError:
                    break
                time.sleep(.01)
            try:
                again = msg(sock, AVD_HELLO)[1]
            except OSError:
                again = sock.recv(80)[20:].split(b"\0")[0].decode()  # what it said before it hung up
            if kill:
                h.p.kill()
        h.stop()
        return st == 0, during, kept.read_text().split()[0] if kept.exists() else "", again

    ready, none, failed = "atlvdec 2 starfish", "atlvdec 2 none", "the TV's player failed"  # then the helper hangs up
    a = video(20)
    check("3.4 a video closed early proves nothing", a[:3] == (True, "1", "") and a[3].startswith(ready), str(a))
    a = video()
    check("3.4 a video that plays ends the trial", a[:3] == (True, "1", "-1"), str(a))
    a = video(5, kill=True)
    check("3.4 no trial after that", a[:3] == (True, "-1", "-1"), str(a))
    fs(root, "3.4.4", "k2l", True)
    a = video(5, kill=True)
    check("3.4 other firmware: a new trial, a hang counts", a[:3] == (True, "1", "1"), str(a))
    a = video(SFSTUB_NEVER_LOADED="1")
    check("3.4 a player that never loads is given up", a == (True, "2", "2", failed), str(a))
    a = video()
    check("3.4 after two failures: software at once", a == (False, "2", "2", none)
          and json.loads(Path(caps).read_text())["backend"] == "none", str(a))
    a = video(5, ATLVDEC_LEGACY_ACB="1")
    check("3.4 forced on", a[0] and a[3].startswith(ready), str(a))
    kept.unlink(missing_ok=True)
    a = video(SFSTUB_ERROR="1")
    check("3.4 an error ends hardware video for this start", a == (True, "1", "1", failed), str(a))
    a = video(SFSTUB_NO_LOAD="1")
    check("3.4 a refused Load too", a[0] is False and a[2:] == ("2", none), str(a))
    kept.unlink(missing_ok=True)
    a = video(5, kill=True)
    b = video()
    check("3.4 it plays after one hang", a[2] == "1" and b[:3] == (True, "2", "-1"), "%s %s" % (a, b))
    kept.unlink(missing_ok=True)
    fs(root, "4.4.3", "o18", True)
    a = video(5)
    check("4.4 has no trial", a[:3] == (True, "", ""), str(a))


def check_secure_caps(exe, root, caps, env, check):
    """Only the TV/platform combination verified with a secure provider advertises DRM support."""
    cases = [
        ("4.10.2", "m16p3", True),
        ("4.10.2", "m16p", False),
        ("4.10.3", "m16p3", False),
        ("4.4.3", "m16p3", False),
        ("3.9.3", "m16p3", False),
        ("5.5.0", "m16p3", False),
    ]
    for fw, machine, wanted in cases:
        fs(root, fw, machine, True)
        if os.path.exists(caps):
            os.unlink(caps)
        if int(fw.split(".")[0]) < 5:
            config = dict(env, ATLVDEC_LUNA="0", ATLVDEC_WINID_FILE=os.path.join(root, "missing"), SFSTUB_WEBOS4="1")
        else:
            config = dict(env, ATLVDEC_LUNA="0")
        h = Helper(exe, root, caps, config)
        try:
            st, reply = h.ask(AVD_OPEN, open_msg(1, True))
        finally:
            h.stop()
        j = json.load(open(caps))
        got = j.get("drm")
        want = {"securePipeline": True, "types": ["WIDEVINE_MODULAR", "PLAYREADY"], "svpVersion": 30} if wanted else None
        check("secure DRM caps for %s/%s" % (fw, machine),
              st == 0 and j.get("backend") == "starfish" and got == want, "%s %s %s" % (st, reply, j))


def check_places(exe, root, caps, env, check):
    """a picture smaller than the screen on models with a smaller menu layer (tv.model.osdResolution, width << 12 | height)"""
    log = Path(root, "helper.log")
    for width, height, placed in [(1920, 1080, "window 160 90 1600 900 0"), (1366, 768, "window 106 60 1066 600 0"), (0, 0, "window 160 90 1600 900 0")]:
        if os.path.exists(caps):
            os.unlink(caps)
        reply = json.dumps({"returnValue": True, "configs": {"tv.model.supportHDR": True, "tv.model.osdResolution": width << 12 | height}})
        config = dict(env, ATLVDEC_LUNA="echo '%s'" % reply, ATLVDEC_LINGER="0", SFSTUB_WEBOS4="1", ATLVDEC_WINID_FILE=os.path.join(root, "missing"))
        for start in ("asked", "kept"):
            if start == "kept":
                config["ATLVDEC_LUNA"] = "0"
            h = Helper(exe, root, caps, config)
            wait_caps(caps, lambda j: j["tv"]["known"])
            with sftest.connect(h.sock) as sock:
                msg(sock, AVD_OPEN, sftest.open_v2(w=1280, h=720))
                sftest.send(sock, sftest.AVD_AREA, struct.pack("<4i", 160, 90, 1600, 900))
                time.sleep(.1)
            h.stop()
            trace = log.read_text().rsplit("acb-stub create", 1)[-1]
            check("4.4 menu layer %d (%s)" % (width, start), placed in trace and "window 0 0 1920 1080 1" in trace)


def check_dolby(exe, root, caps, env, check):
    log = Path(root, "helper.log")

    def load(profile, luna=None, codec=2, **extra):
        """OPEN on a fresh helper: status, the payloads of its Loads (the last one is what plays)"""
        if os.path.exists(caps):
            os.unlink(caps)
        h = Helper(exe, root, caps, dict(env, ATLVDEC_LUNA=luna or env["ATLVDEC_LUNA"], **extra))
        wait_caps(caps, lambda j: j["tv"]["known"])
        n = len(log.read_text())
        o = bytearray(sftest.open_v2(codec=codec, w=3840, h=2160, transfer=16, hdr=True))
        o[26] = profile
        st, _ = h.ask(AVD_OPEN, bytes(o))
        h.stop()
        text = log.read_text()[n:]
        return st, [l.split("Load ", 1)[1] for l in text.splitlines() if "[sf-stub] Load " in l], text

    fs(root, "6.5.3", "lm21u", True)
    tv = env["ATLVDEC_LUNA"].replace("supportDolbyHDRContents\\\":false", "supportDolbyHDRContents\\\":true")
    for p in (5, 8):
        st, loads, _ = load(p, tv)
        option = json.loads(loads[-1])["args"][0]["option"] if loads else {}
        got = option.get("externalStreamingInfo", {}).get("contents", {}).get("DolbyHdrInfo")
        check("Dolby Vision profile %d in the Load" % p, st == 0 and len(loads) == 1 and
              got == {"encryptionType": "clear", "profileId": p, "trackType": "single"}, "%d %s" % (st, got))
    for name, args in (("HEVC without it", (0, tv)), ("H.264", (5, tv, 1)), ("a TV without it", (8, None))):
        st, loads, _ = load(*args)
        check("no Dolby Vision in the Load: " + name, st == 0 and len(loads) == 1 and "DolbyHdrInfo" not in loads[0], str(loads))
    st, loads, text = load(8, tv, SFSTUB_NO_LOAD="dv")
    check("profile 8 refused by the TV: loaded as HDR10", st == 0 and len(loads) == 2 and "DolbyHdrInfo" in loads[0] and
          "DolbyHdrInfo" not in loads[1] and '"hdrType":"HDR10"' in text, "%d %s" % (st, loads))
    st, loads, text = load(5, tv, SFSTUB_NO_LOAD="dv")
    check("profile 5 refused by the TV: no HDR10 in it, NDL as for any stream", len(loads) == 1 and "using NDL" in text, "%d %s" % (st, loads))


def main():
    keep = "--keep" in sys.argv
    root = tempfile.mkdtemp(prefix="capstest-")
    exe = os.path.join(root, "atlvdec-stub")
    build(exe)
    build_plane(root)
    open(os.path.join(root, "vwin"), "w").write("win1\n")
    caps = os.path.join(root, "hwcaps.json")
    asked = os.path.join(root, "asked")
    luna = ("sh -c 'echo x >> %s; echo \"{\\\"configs\\\":{\\\"tv.model.supportHDR\\\":true,"
            "\\\"tv.config.supportDolbyHDRContents\\\":false,\\\"tv.model.edidType\\\":\\\"dolby dts\\\",\\\"tv.hw.panelResolution\\\":\\\"UD\\\","
            "\\\"tv.hw.ddrSize\\\":\\\"1.5G\\\",\\\"tv.config.supportDolbyTVATMOS\\\":true},\\\"returnValue\\\":true}\"'" % asked)
    maxres = "H264=3840x2160@60,H265=3840x2160@60,VP9=3840x2160@60,AV1=3840x2160@60,VP8=1920x1080@30,*=1920x1088@60"
    env = {"ATLVDEC_LUNA": luna, "SFSTUB_MAXRES": maxres}
    fails = []

    def check(name, ok, detail=""):
        print(("ok   " if ok else "FAIL ") + name + (": " + detail if detail and not ok else ""))
        if not ok:
            fails.append(name)

    # 1. webOS 10.3.2
    fs(root, "10.3.2", "k24", True)
    h = Helper(exe, root, caps, env)
    st, hello = h.ask(AVD_HELLO)
    j = wait_caps(caps, lambda j: j["tv"]["known"])
    h.stop()
    check("HELLO lists vp8", st == 0 and hello.startswith("atlvdec 2 starfish") and " vp8" in hello, hello)
    check("caps: firmware", j["fw"] == "10.3.2" and j["webos"] == 10 and j["machine"] == "k24", str(j))
    check("caps: backend starfish, NDL v2 usable", j["backend"] == "starfish" and j["ndl"] == 2 and j["ndlV2"], str(j))
    check("caps: 4K limits", j["video"].get("hevc") == {"w": 3840, "h": 2160, "fps": 60} and "av1" in j["video"], str(j["video"]))
    check("caps: VP8 full HD (not the no-codec answer)", j["video"].get("vp8") == {"w": 1920, "h": 1080, "fps": 30}, str(j["video"]))
    check("caps: TV flags from getConfigs", j["tv"].get("hdr10") is True and j["tv"].get("dolbyVision") is False and j["tv"].get("dts") is True
          and j["tv"].get("atmos") is True and j["tv"].get("uhd") is True and j["tv"].get("ddrMB") == 1536, str(j["tv"]))
    check("caps: setHdrInfo", j["setHdrInfo"] is True)

    # 2. same firmware: flags reused, no second getConfigs; new firmware: asked again
    n0 = len(open(asked).read().split())
    h = Helper(exe, root, caps, env)
    h.ask(AVD_HELLO)
    time.sleep(0.5)
    h.stop()
    j = json.load(open(caps))
    check("same firmware: TV flags kept, not asked again", len(open(asked).read().split()) == n0 and j["tv"].get("hdr10") is True,
          "asked %d -> %d" % (n0, len(open(asked).read().split())))
    fs(root, "10.4.0", "k24", True)
    h = Helper(exe, root, caps, env)
    j = wait_caps(caps, lambda j: j["fw"] == "10.4.0" and j["tv"]["known"])
    h.stop()
    check("new firmware: asked again", len(open(asked).read().split()) == n0 + 1 and j["tv"]["known"])

    # 3. k5lp without /dev/rtkmem
    fs(root, "4.9.0", "k5lp", False)
    os.unlink(caps)
    h = Helper(exe, root, caps, dict(env, ATLVDEC_LUNA="0"))
    st, hello = h.ask(AVD_HELLO)
    st2, m2 = h.ask(AVD_OPEN, open_msg(1, True))
    st3, m3 = h.ask(AVD_OPEN, open_msg(1, False))
    h.stop()
    j = json.load(open(caps))
    check("k5lp without rtkmem: HELLO none", hello == "atlvdec 2 none", hello)
    check("k5lp without rtkmem: OPEN refused (ahead and release-time)", st2 != 0 and st3 != 0, "%d %s / %d %s" % (st2, m2, st3, m3))
    check("k5lp without rtkmem: caps say no video", j["jail"] is False and j["backend"] == "none" and j["video"] == {}, str(j))
    fs(root, "4.9.0", "k5lp", True)
    h = Helper(exe, root, caps, dict(env, ATLVDEC_LUNA="0"))
    st, hello = h.ask(AVD_HELLO)
    h.stop()
    check("k5lp with rtkmem: Starfish offered", hello.startswith("atlvdec 2 starfish"), hello)

    # 4. webOS 4.4: no NDL v2
    fs(root, "4.4.3", "m16p", True)
    h = Helper(exe, root, caps, dict(env, ATLVDEC_LUNA="0"))
    st, m = h.ask(AVD_OPEN, open_msg(1, False))
    h.stop()
    j = json.load(open(caps))
    check("webOS 4.4: NDL v2 refused", st != 0 and "webOS 5" in m, "%d %s" % (st, m))
    check("webOS 4.4: caps ndlV2 false", j["ndlV2"] is False and j["webos"] == 4, str(j))
    # webOS 3: the same route as webOS 4, unless it is turned off
    fs(root, "3.9.3", "m16p", True)
    conf = dict(env, ATLVDEC_LUNA="0", ATLVDEC_WINID_FILE=os.path.join(root, "missing"), SFSTUB_WEBOS4="1")
    h = Helper(exe, root, caps, conf)
    st, reply = h.ask(AVD_OPEN, open_msg(1, True))
    h.stop()
    check("3.9 ACB route", st == 0 and "starfish" in reply, reply)
    h = Helper(exe, root, caps, dict(conf, ATLVDEC_LEGACY_ACB="0"))
    _, hello = h.ask(AVD_HELLO)
    started = time.monotonic()
    st, reply = h.ask(AVD_OPEN, open_msg(1, True))
    h.stop()
    check("3.9 turned off: refused at once", hello == "atlvdec 2 none" and st != 0 and time.monotonic() - started < 2, reply)
    # Request hardware video plus the paired Starfish audio mode.
    audio_open = bytearray(open_msg(1, True))
    struct.pack_into("<I", audio_open, 12, 3)  # AVD_OPEN_AHEAD | AVD_OPEN_AUDIO
    audio_open = bytes(audio_open)
    for version, overrides, expect_audio, label in [
        ("3.9.3", {}, False, "3.9 defaults to separate audio"),
        ("3.9.3", {"ATLVDEC_SF_AUDIO": "1"}, True, "3.9 explicit paired audio preserved"),
        ("3.9.3", {"ATLVDEC_SF_AUDIO": "0"}, False, "3.9 explicit separate audio preserved"),
        ("4.4.3", {}, True, "4.4 default paired audio unchanged"),
        ("4.4.3", {"ATLVDEC_SF_AUDIO": "0"}, False, "4.4 explicit separate audio preserved"),
    ]:
        fs(root, version, "m16p", True)
        h = Helper(exe, root, caps, dict(conf, **overrides))
        try:
            st, reply = h.ask(AVD_OPEN, audio_open)
            check(label, st == 0 and "starfish" in reply and ("ahead audio" in reply) == expect_audio, reply)
        finally:
            h.stop()
    check_plane(exe, root, caps, env, check)
    check_trial(exe, root, caps, env, check)
    check_places(exe, root, caps, env, check)
    fs(root, "5.5.0", "m16p", True)
    h = Helper(exe, root, caps, dict(env, ATLVDEC_LUNA="0", ATLVDEC_BACKEND="ndl"))
    st, m = h.ask(AVD_OPEN, open_msg(1, False))
    h.stop()
    check("webOS 5.5: NDL v2 loads", st == 0, "%d %s" % (st, m))
    check_dolby(exe, root, caps, env, check)
    check_secure_caps(exe, root, caps, env, check)

    if fails or keep:
        print("logs in", root)
    else:
        shutil.rmtree(root)
    print("PASS" if not fails else "FAIL (%d)" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
