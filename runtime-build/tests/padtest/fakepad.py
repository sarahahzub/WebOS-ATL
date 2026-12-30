#!/usr/bin/env python3
"""fakepad.py DIR add NODE xbox|generic|keyboard|lgrcu [late] | DIR node NODE | DIR send NODE type:code:value ... | DIR unplug NODE
A controller made of files: DIR/sys as /sys/class/input, DIR/dev as /dev/input (FIFOs with 32 bit input_events).
late: no node yet (an open fails, as before udev has given the rights); "node" makes it."""
import os, struct, sys, time
d, cmd, node = sys.argv[1:4]
dev, sysd = f"{d}/dev/{node}", f"{d}/sys/{node}/device"
def words(codes):
    n = sum(1 << c for c in codes); w = []
    while n: w.append("%x" % (n & 0xffffffff)); n >>= 32
    return " ".join(reversed(w)) or "0"
KINDS = {  # name, vendor, product, keys, axes, force feedback
    "xbox": ("Fake X-Box 360 pad", "045e", "028e", [0x130, 0x131, 0x133, 0x134, 0x136, 0x137, 0x13a, 0x13b, 0x13c, 0x13d, 0x13e], [0, 1, 2, 3, 4, 5, 16, 17], [0x50]),
    "generic": ("Fake BT pad", "2dc8", "3106", range(0x130, 0x13f), [0, 1, 2, 5, 9, 10, 16, 17], []),
    "lgrcu": ("LGE RCU", "0001", "0001", range(1, 0x500), [], []),  # as on an OLED83C6: it claims every key
    "keyboard": ("Fake keyboard", "0001", "0001", range(1, 120), [], []),
}
if cmd == "add":
    name, vendor, product, keys, axes, ff = KINDS[sys.argv[4]]
    os.makedirs(f"{d}/dev", exist_ok=True); "late" in sys.argv or os.mkfifo(dev)
    tmp = f"{d}/.{node}"; os.makedirs(tmp + "/device/id"); os.makedirs(tmp + "/device/capabilities"); os.makedirs(f"{d}/sys", exist_ok=True)
    for f, v in {"name": name, "uniq": "", "id/vendor": vendor, "id/product": product, "capabilities/key": words(keys), "capabilities/abs": words(axes), "capabilities/ff": words(ff)}.items():
        open(f"{tmp}/device/{f}", "w").write(v + "\n")
    os.rename(tmp, f"{d}/sys/{node}")
elif cmd == "node":
    os.mkfifo(dev)
elif cmd == "send":  # "w0.5" waits
    fd = os.open(dev, os.O_WRONLY)
    for a in sys.argv[4:]:
        if a[0] == "w": time.sleep(float(a[1:])); continue
        t, c, v = (int(x, 0) for x in a.split(":"))
        os.write(fd, struct.pack("<iiHHi", 0, 0, t, c, v) + struct.pack("<iiHHi", 0, 0, 0, 0, 0))
elif cmd == "unplug":  # the kernel gives a read error; a FIFO can only give a short read
    import shutil; shutil.rmtree(f"{d}/sys/{node}")
    fd = os.open(dev, os.O_WRONLY); os.write(fd, b"x"); os.close(fd); os.unlink(dev)
