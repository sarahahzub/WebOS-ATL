#!/usr/bin/env python3
"""Bench test for atlvdec's capability probe (caps.c) and its guards, no TV needed.

  python3 native/atlvdec/capstest.py [--keep]      (builds atlvdec-stub with the host gcc)

Runs the stub helper (NDL and Starfish stand-ins) against a fake TV filesystem (ATLVDEC_SYSROOT) and a fake
getConfigs (ATLVDEC_LUNA), then checks the JSON it writes for ATL (ATLVDEC_CAPS), the HELLO reply and OPEN:
  1. webOS 10.3.2: per-codec limits from the decoder probe (VP8 full HD only, told apart from the answer for no
     codec), the TV's flags from getConfigs, backend starfish;
  2. a second start on the same firmware reuses the TV's flags without asking again; a new firmware asks;
  3. a k5lp TV whose jail lacks /dev/rtkmem: no hardware video (HELLO "none", OPEN refused), and with it: works;
  4. webOS 4.4: NDL v2 is never called (OPEN in release-time mode refused), Starfish still offered."""
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
AVD_OPEN, AVD_HELLO, AVD_RESULT = 1, 8, 16


def build(out):
    subprocess.check_call(["gcc", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Werror", "-Wno-format-truncation",
                           "-DNDL_STUB", "-DSF_STUB", "-rdynamic", "-o", out] +
                          [os.path.join(HERE, f) for f in ("atlvdec.c", "sf.c", "caps.c", "ssguard.c", "ndl_stub.c", "sf_stub.c")] +
                          ["-ldl", "-lpthread"])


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
                 ATLVDEC_WINID="win1", ATLVDEC_VIDEO_WINID_FILE=os.path.join(root, "vwin"), **env)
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


def main():
    keep = "--keep" in sys.argv
    root = tempfile.mkdtemp(prefix="capstest-")
    exe = os.path.join(root, "atlvdec-stub")
    build(exe)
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
    fs(root, "5.5.0", "m16p", True)
    h = Helper(exe, root, caps, dict(env, ATLVDEC_LUNA="0", ATLVDEC_BACKEND="ndl"))
    st, m = h.ask(AVD_OPEN, open_msg(1, False))
    h.stop()
    check("webOS 5.5: NDL v2 loads", st == 0, "%d %s" % (st, m))

    if fails or keep:
        print("logs in", root)
    else:
        shutil.rmtree(root)
    print("PASS" if not fails else "FAIL (%d)" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
