#!/usr/bin/env python3
"""Test of rootd.c, as root on any Linux machine: who gets which descriptor, the CPU governor, and its end with the app.
Files stand in for the devices (/dev/bus/usb/250, /dev/input/event25x: made and removed here)."""
import array, ctypes, os, signal, socket, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
UID = 12345
failed = []


def check(name, ok, detail=""):
    print("ok  " if ok else "FAIL", name, detail)
    ok or failed.append(name)


def ask(sock, path, uid=UID):
    """(reply, content of the descriptor) as another user gets it"""
    r, w = os.pipe()
    if os.fork() == 0:
        os.setgid(uid), os.setuid(uid)
        out = b"no reply"
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
            s.connect(sock), s.send(path.encode())
            m, anc, _, _ = s.recvmsg(4, socket.CMSG_SPACE(4))
            if m:
                out = b"%d" % struct.unpack("i", m)[0]
            for _, _, d in anc:
                out += b" fd " + os.pread(array.array("i", d)[0], 2, 0).hex().encode()
        except OSError as e:
            out = str(e).encode()
        os.write(w, out)
        os._exit(0)
    os.wait(), os.close(w)
    return os.read(r, 99).decode()


def usb(cls, *interfaces):  # an interface: its class, or (class, subclass, protocol)
    interfaces = [c if isinstance(c, tuple) else (c, 0, 0) for c in interfaces]
    return bytes([18, 1, 0, 2, cls, 0, 0, 64, 1, 2, 3, 4, 0, 0, 0, 0, 0, 1, 9, 2, 32, 0, 1, 1, 0, 128, 50]) + b"".join(bytes([9, 4, i, 0, 0, *c, 0]) for i, c in enumerate(interfaces))


with tempfile.TemporaryDirectory() as d:
    os.chmod(d, 0o755)
    exe, gov = d + "/rootd", d + "/gov"
    open(d + "/main.c", "w").write('#include "%s/rootd.h"\n#include <stdarg.h>\n#include <stdio.h>\n#include <string.h>\n#include <unistd.h>\n'
        '/* EVIOCGBIT(EV_KEY): event250 has BTN_GAMEPAD, event251 the letter A, event252 every key (LG remote) */\n'
        'int fake_ioctl(int fd, unsigned long r, ...) { (void)r; va_list a; va_start(a, r); unsigned char *k = va_arg(a, unsigned char *); va_end(a);\n'
        'char l[40], p[99] = ""; snprintf(l, 40, "/proc/self/fd/%%d", fd); if (readlink(l, p, 98) < 0) return -1;\n'
        'if (strstr(p, "event252")) memset(k, 255, 0x2ff / 8); else if (strstr(p, "event250")) k[0x130 / 8] = 1; else k[30 / 8] = 64; return 0; }\n'
        'int main(int c, char **v) { return rootd_main(c, v); }\n' % HERE)
    subprocess.check_call(["gcc", "-Wall", "-Wextra", "-Werror", "-O2", "-DROOTD_TEST", "-Dioctl=fake_ioctl", '-DROOTD_CPU="%s"' % gov, '-DROOTD_SYS="%s/sys"' % d, "-o", exe, d + "/main.c", HERE + "/rootd.c"])
    open(gov, "w").write("ondemand")  # a file is not cut by a shorter write as sysfs is: compared by its start
    bus = "/dev/bus/usb/250"
    os.makedirs(bus)
    os.makedirs("/dev/input", exist_ok=True)
    pads = ["/dev/input/event250", "/dev/input/event251", "/dev/input/event252"]
    try:
        for f in pads:
            open(f, "x").write("pad")
            os.chmod(f, 0o600)
        for n, b in ((1, usb(0, 14, 1)), (2, usb(0, 8)), (3, usb(9, 9)), (4, usb(0, 255, 8)), (5, b"short"),
                     (7, usb(0xef, 0xe0, 0xe0, 0xe0, 255)), (8, usb(0, 255)), (9, usb(0, (3, 1, 1))), (10, usb(0, 255)), (11, usb(0, (3, 1, 2)))):
            open(bus + "/%03d" % n, "wb").write(b)
            os.chmod(bus + "/%03d" % n, 0o600)
        os.symlink("/etc/shadow", bus + "/006")
        for n, sub in ((8, "net/wlan0"), (10, "bluetooth/hci0"), (1, "video4linux/video0")):  # what the kernel made of them
            os.makedirs(d + "/sys/189:%d/1-1:1.0/%s" % (249 * 128 + n - 1, sub))
        app = subprocess.Popen(["sleep", "60"], preexec_fn=lambda: os.setuid(UID))
        time.sleep(.2)
        sock = d + "/s"
        check("no process of that user: ends", subprocess.call([exe, "--rootd", sock, str(UID + 1), str(app.pid), "1"]) == 2)
        check("without root: ends", subprocess.call([exe, "--rootd", sock, str(UID), str(app.pid), "1"], preexec_fn=lambda: os.setuid(UID)) == 2)
        off = subprocess.Popen([exe, "--rootd", sock, str(UID), str(app.pid), "0"])
        time.sleep(.5)
        check("USB not turned on: refused", ask(sock, bus + "/001") == "-13", ask(sock, bus + "/001"))
        off.terminate(), off.wait()
        p = subprocess.Popen([exe, "--rootd", sock, str(UID), str(app.pid), "1"])
        time.sleep(.5)
        check("the app has priority", os.getpriority(os.PRIO_PROCESS, app.pid) == -5)
        check("the CPU runs fast", open(gov).read().startswith("performance"))
        check("webcam", ask(sock, bus + "/001") == "0 fd 1201", ask(sock, bus + "/001"))
        check("game controller", ask(sock, "/dev/input/event250") == "0 fd 7061", ask(sock, "/dev/input/event250"))
        check("keyboard: refused", ask(sock, "/dev/input/event251") == "-13", ask(sock, "/dev/input/event251"))
        check("the TV's remote: refused", ask(sock, "/dev/input/event252") == "-13", ask(sock, "/dev/input/event252"))
        for name, path in (("drive", "/002"), ("hub", "/003"), ("a drive in a composite device", "/004"), ("no descriptors", "/005"),
                           ("the TV's Wi-Fi and Bluetooth (OLED83C6)", "/007"), ("Wi-Fi of class ff", "/008"), ("a keyboard", "/009"), ("Bluetooth of class ff", "/010")):
            check(name + ": refused", ask(sock, bus + path) == "-13", ask(sock, bus + path))
        check("mouse", ask(sock, bus + "/011") == "0 fd 1201", ask(sock, bus + "/011"))
        check("link: refused", ask(sock, bus + "/006") == "-40", ask(sock, bus + "/006"))
        for path in ("/etc/shadow", "/dev/bus/usb/250/001/../../../../../etc/shadow", "/dev/bus/usb/250/1", " /dev/input/event1", "/dev/input/event1x", "/dev/input/mouse0", "/dev/mem", "x" * 63):
            check("path %.45s: refused" % path, ask(sock, path) == "-13", ask(sock, path))
        check("another user: no answer", ask(sock, bus + "/001", UID + 1) in ("no reply", "[Errno 104] Connection reset by peer", "[Errno 32] Broken pipe"), ask(sock, bus + "/001", UID + 1))
        check("still there", ask(sock, bus + "/001") == "0 fd 1201")
        app2 = subprocess.Popen(["sleep", "60"], preexec_fn=lambda: os.setuid(UID))
        time.sleep(.2)
        p2 = subprocess.Popen([exe, "--rootd", sock, str(UID), str(app2.pid), "1"])  # opened again before the first has ended
        time.sleep(.5)
        app.kill(), app.wait()
        try:
            p.wait(4)
        except subprocess.TimeoutExpired:
            p.kill()
        check("ends with the app", p.returncode == 0)
        time.sleep(1.5)
        check("the CPU still runs fast for the second app", open(gov).read().startswith("performance"), open(gov).read())
        check("the next start's helper still answers", ask(sock, bus + "/001") == "0 fd 1201", ask(sock, bus + "/001"))
        app2.kill(), app2.wait(), p2.wait(4)
        check("nothing stays", not os.path.exists(sock))
        check("the CPU as before", open(gov).read().startswith("ondemand"), open(gov).read())
    finally:
        for f in os.listdir(bus):
            os.unlink(bus + "/" + f)
        os.rmdir(bus)
        for f in pads:
            os.path.exists(f) and os.unlink(f)
print("PASS" if not failed else "FAIL: " + ", ".join(failed))
sys.exit(bool(failed))
