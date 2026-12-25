#!/usr/bin/env python3
"""Tests for report.py (problem reports): redaction, likely causes, the last 3 runs, run records, extra logging,
zip contents, QR code. Run: python3 manager/build/tests/test_report.py"""
import io, os, sys, tempfile, zipfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "manager"))
import report  # noqa: E402

fails = 0


def check(name, ok):
    global fails
    print(("ok   " if ok else "FAIL ") + name)
    fails += not ok


# --- redaction: private details go, useful details stay
SECRETS = {
    "bearer": "Authorization: Bearer abcDEF1234567890ghijklmnop",
    "jwt": "tok eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxMjM0NTY3ODkwIn0.dozjgNryP4J3jVmNHl0w5N_XgL0n3I9P",
    "json token": '{"access_token":"ya29.a0AfH6SMBx9kQ","refresh_token":"1//0gxyzABCDEF"}',
    "url query": "GET https://api.example.com/v1/play?id=123&sig=abcdef HTTP/1.1",
    "url login": "rtsp://admin:hunter22@cam.local/stream",
    "email": "user me.someone@gmail.com logged in",
    "ip": "connect to 192.168.1.22:8790 failed",
    "mac": "wlan0 a4:5e:60:12:ab:cd",
    "password": "password=Secret123!",
    "cookie": "Cookie: SAPISID=AbCdEf12345",
    "device id": "android_id=9774d56d682e549c",
    "long token": "key AIzaSyD3x7Kq9mPzR2vW8nL4tY6bH1cF5jQ0aE",
}
for name, line in SECRETS.items():
    out, n = report.redact(line)
    check("redacts %s -> %s" % (name, out), n > 0 and out != line)
check("hidden value gone", "hunter22" not in report.redact(SECRETS["url login"])[0])
check("hidden value gone (password)", "Secret123" not in report.redact(SECRETS["password"])[0])
KEEP = [
    "E/AndroidRuntime( 2588): FATAL EXCEPTION: main",
    "java.lang.NullPointerException: Attempt to invoke virtual method 'int android.view.View.getId()'",
    "xdgshim: key 108 down",
    "I/LicenseClient( 2588): Local install check bypassed due to old SDK version.",
    "sha256 39a2e056d203ef562ee0aa75de79a1f596997494860069e90ac9ca0552d7c81a",
    "at com.example.app.MainActivity.onCreate(MainActivity.java:42)",
    "loaded /tmp/atl32/atl/lib/libart.so",
    "runtime 0.2.9 webOS 10.3.2",
]
for line in KEEP:
    out, n = report.redact(line)
    check("keeps: %s" % line[:60], out == line)

# --- likely causes
LOG = """I/LicenseClient( 2588): Local install check bypassed due to old SDK version.
E/LicenseClient( 2588): Error while checking license: com.pairip.licensecheck.LicenseCheckException: Could not bind
W/WindowInsetsCompat( 987): java.lang.NullPointerException
W/ATLSTUB: android.app.Foo.bar()
W/ATLSTUB: android.app.Foo.bar()
E/AndroidRuntime( 2588): FATAL EXCEPTION: main
E/AndroidRuntime( 2588): java.lang.IllegalStateException: boom
"""
c = report.analyze(LOG)
names = [x[0] for x in c]
check("cause: Play licence check", any("licence" in n for n in names))
check("cause: uncaught Java exception", any("uncaught" in n for n in names))
check("cause: ATL stubs", any("stubs" in n for n in names))
first = next(x for x in c if x[0] == "first Java exception in the log")
check("first exception skips WindowInsetsCompat noise", "IllegalStateException" in first[2] or "FATAL" in first[2])
check("licence provider loading alone is not a cause",
      not any("licence" in x[0] for x in report.analyze("I/ATLProvider: Loading content provider "
                                                        "com.pairip.licensecheck.LicenseContentProvider")))
check("clean log: no causes", report.analyze("I/foo: all good\n") == [])

# --- reading a log: an app whose Java heap the TV refuses repeats one line after the cause
HEAP = "A/app(1): heap.cc:469] Check failed: main_mem_map_1.IsValid() Failed anonymous mmap((nil), 536870912): Cannot allocate memory\n"
with tempfile.TemporaryDirectory() as td:
    p = os.path.join(td, "app.log")

    def read(text, **kw):
        with open(p, "w") as f:
            f.write(text)
        return report.read_log(p, **kw).decode()

    t = read("start\n" + HEAP + "A/app(1): Check failed: shutting_down\n" * 47000 + "end\n")
    check("a repeated line is counted, not listed", len(t) < 400 and "46999 more times" in t and t.endswith("end\n"))
    check("cause: Java heap", report.analyze(t)[0][0].startswith("the TV refused the memory"))
    check("a refused large object is no start failure", report.analyze(
        "W/app(1): Large object allocation failed: Failed anonymous mmap((nil), 69632): Cannot allocate memory\n") == [])
    lines = "".join("line %d\n" % i for i in range(20000))
    check("a log within the limit is whole", read(lines) == lines and read("") == "")
    t = read(lines, limit=8000)
    check("over the limit: its start and its end", t.startswith("line 0\nline 1\n") and t.endswith("line 19999\n")
          and "of the middle left out" in t and 7000 < len(t) < 8200)
    check("one endless line stays within the limit", len(read("x" * 100000, limit=8000)) == 8000)
    check("no such log", report.read_log(os.path.join(td, "none")) is None)
CS = ("W/ConnectionStatusConfig( 6299): Dynamic intent resolution failed: android.os.RemoteException: Failed to "
      "acquire ContentProviderClient\n"
      "E/ExoPlayerImplInternal( 6299):   Caused by: androidx.media3.exoplayer.source.UnrecognizedInputFormatException: "
      "None of the available extractors\n")
CS += """I/COMPACT ( 6299): ERROR_CODE_PARSING_CONTAINER_UNSUPPORTED (3003)
""" + "[1.0] atlvdec: starfish: Pause -> 1 (the app stopped releasing frames, clock held at 0.3 s)\n" * 40
names = [x[0] for x in report.analyze(CS)]
check("ContentProviderClient warning alone is not 'needs Google Play services'",
      not any("Play services" in n for n in names))
check("ExoPlayer container error explained", any("not a format it recognised" in n for n in names))
check("only one video-player cause for one error code", sum(n.startswith("video player") for n in names) == 1)
check("evidence line without the NUL byte ATL may log",
      report.analyze("\x00I/x: ERROR_CODE_IO_BAD_HTTP_STATUS (2004)\n")[0][2].startswith("I/x"))
check("Flutter without GL explained", any("OpenGL" in x[0] for x in report.analyze(
    "E/flutter ( 7624): [ERROR:flutter/shell/platform/android/android_context_gl_skia.cc(70)] Could not create an "
    "Android GL environment.\n")))
check("hardware video stutter counted", any(n.startswith("video stutter") and "40 times" in n for n in names))

# --- rotation: the last 3 runs
d = tempfile.mkdtemp()
log = os.path.join(d, "app.log")
for i in range(5):
    open(log, "w").write("run %d\n" % i)
    if i == 2:
        open(log + ".1", "w").write("run 2 earlier part\n")
    if i < 4:
        report.rotate(log)
check("current log is run 4", open(log).read() == "run 4\n")
check(".run1 is run 3", open(log + ".run1").read() == "run 3\n")
check(".run2 is run 2 with its earlier part", open(log + ".run2").read() == "run 2 earlier part\nrun 2\n")
check("no .run3 (3 runs kept)", not os.path.exists(log + ".run3"))
check(".1 consumed", not os.path.exists(log + ".1"))
open(log + ".prev", "w").write("old\n")
os.remove(log + ".run1")
report.rotate(log)
check("old .prev counts as the previous run", open(log + ".run2").read() == "old\n")
big = b"A" * (2 << 20) + b"END\n"
open(log, "wb").write(big)
report.rotate(log)
r1 = open(log + ".run1", "rb").read()
check("a big run keeps start and end (%d bytes)" % len(r1), len(r1) < 1100 << 10 and r1.endswith(b"END\n")
      and b"left out" in r1)

# --- run records
rd = tempfile.mkdtemp()
report.run_start(rd, extra=False, sdk="30")
report.run_end(rd, report.how_from_rc(-11))
report.run_start(rd)
report.run_start(rd, extra=True)   # previous start had no end: TV off / restart
report.run_end(rd, report.how_from_rc(None))
report.run_end(rd, "second end ignored")
runs = report.last_runs(rd)
check("3 runs recorded", len(runs) == 3)
check("newest run: closed, extra logging", runs[0][1]["how"].startswith("closed") and runs[0][0]["extra"])
check("middle run: no end -> TV off/restart", "turned off or restarted" in runs[1][1]["how"])
check("oldest run: crash SIGSEGV", "SIGSEGV" in runs[2][1]["how"])
check("double end ignored", sum(1 for r in report.read_runs(rd) if r["ev"] == "end") == 2)
sd = tempfile.mkdtemp()
open(os.path.join(sd, "runs.log"), "w").write('{"ev": "start", "t": 1, "up": 10}\n'
                                              '{"ev": "end", "t": 2, "up": 70, "rc": 139}\n')
sh = report.last_runs(sd)[0]
check("shell end with rc 139 -> SIGSEGV, ran 60 s", "SIGSEGV" in sh[1]["how"] and sh[1]["ran_s"] == 60)
check("rc 137 (shell) = SIGKILL", "SIGKILL" in report.how_from_rc(137))
check("rc 0 = exited by itself", report.how_from_rc(0).startswith("exited"))

# --- extra logging: the page's switch stays on until turned off; the launcher marks each run it covers
report.request_extra(rd)
check("switch written, and the one-start request for older launchers",
      os.path.exists(os.path.join(rd, report.EXTRA_KEEP)) and os.path.exists(os.path.join(rd, report.EXTRA_FLAG)))
check("requested", report.extra_requested(rd))
check("not on before the launcher takes it", not report.extra_on(rd))
os.remove(os.path.join(rd, report.EXTRA_FLAG))  # what run.sh does at a start
open(os.path.join(rd, report.EXTRA_MARK), "w").close()
check("on for this run", report.extra_on(rd))
check("still requested for the next starts", report.extra_requested(rd))
report.request_extra(rd, on=False)
check("switch off: nothing requested", not report.extra_requested(rd))
report.request_extra(rd, on=False)
check("switch off twice is fine", not report.extra_requested(rd))
check("extra env is logging only", all(k.endswith(("DEBUG", "TRACE", "DIAG")) for k in report.EXTRA_ENV))

# --- the zip
ad = tempfile.mkdtemp()
open(os.path.join(ad, "app.log"), "w").write(LOG + "token=abcdef123456 from 10.0.0.5\n")
open(os.path.join(ad, "app.log.run1"), "w").write("I/x: earlier run\n")
files = report.app_files([(n, os.path.join(ad, n)) for n in ("app.log", "shim.log")])
z, summary = report.build("Test app", [("Package", "com.example"), ("Runtime", "0.2.9")], runs, files)
zf = zipfile.ZipFile(io.BytesIO(z))
check("zip has summary first", zf.namelist()[0] == "summary.txt")
check("zip has run0 and run1 logs", "run0-latest/app.log" in zf.namelist() and "run1/app.log" in zf.namelist())
body = zf.read("run0-latest/app.log").decode()
check("zip logs are redacted", "abcdef123456" not in body and "10.0.0.5" not in body)
check("summary lists runs and causes", "run0" in summary and "licence" in summary and "Package:" in summary)
check("summary counts blanked details", "Private details blanked: 2" in summary)

# --- QR code: the PNG read back must show exactly qrcodegen's modules
import struct, zlib  # noqa: E402
import qrcodegen  # noqa: E402
url = "http://192.168.1.22:8790/"
png = report.qr_png(url, scale=4, border=4)
check("QR PNG signature", png[:8] == b"\x89PNG\r\n\x1a\n")
w = struct.unpack(">I", png[16:20])[0]
i, idat = 8, b""
while i < len(png):
    n = struct.unpack(">I", png[i:i + 4])[0]
    if png[i + 4:i + 8] == b"IDAT":
        idat += png[i + 8:i + 8 + n]
    i += 12 + n
raw = zlib.decompress(idat)
q = qrcodegen.QrCode.encode_text(url, qrcodegen.QrCode.Ecc.MEDIUM)
ok = True
for my in range(q.get_size()):
    for mx in range(q.get_size()):
        y, x = (my + 4) * 4 + 1, (mx + 4) * 4 + 1
        dark = raw[y * (w + 1) + 1 + x] == 0
        ok &= dark == q.get_module(mx, my)
check("QR PNG modules match the code (%dx%d)" % (q.get_size(), q.get_size()), ok)

print("ALL OK" if not fails else "%d FAILED" % fails)
sys.exit(1 if fails else 0)
