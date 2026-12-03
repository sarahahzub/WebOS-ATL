#!/bin/sh
# mkpy3.sh: inside the Debian trixie armel container: a self-contained python3.13 in /tmp/py3 (own loader, libs, CA file)
set -e
apt-get install -y -qq python3-minimal libpython3.13-stdlib ca-certificates >/dev/null 2>&1 || true
O=/tmp/py3; rm -rf $O; mkdir -p $O/bin $O/lib
V=python3.13
cp /usr/bin/$V $O/bin/$V.bin
cp -a /usr/lib/$V $O/lib/$V
cd $O/lib/$V
rm -rf test idlelib tkinter turtledemo ensurepip pydoc_data lib2to3 config-* site-packages dist-packages __phello__ venv \
	sqlite3/test ctypes/test distutils/tests unittest/test turtle.py
find . -name __pycache__ -prune -exec rm -rf {} +
[ -d lib-dynload ] || cp -a /usr/lib/$V/lib-dynload .
# shared libraries: closure of the binary and the extension modules
need() { ldd "$1" 2>/dev/null | awk '/=>/ {print $3} /ld-linux/ {print $1}' | grep '^/'; }
L=$( (need $O/bin/$V.bin; for f in lib-dynload/*.so; do need $f; done) | sort -u)
for f in $L; do cp -L "$f" $O/lib/; done
cp -L /lib/ld-linux.so.3 $O/lib/ld-linux.so.3
cd /usr/lib/arm-linux-gnueabi && cp -L libssl.so.3 libcrypto.so.3 libbz2.so.1.0 liblzma.so.5 libzstd.so.1 $O/lib/ && cd $O/lib/$V
cp -L /etc/ssl/certs/ca-certificates.crt $O/lib/cacert.pem
cat > $O/bin/python3 <<'SH'
#!/bin/sh
# self-contained python3 for TVs without one (webOS 6): own loader and libraries (Debian trixie armel, glibc 2.41).
# The TV's LD_PRELOAD / LD_LIBRARY_PATH would pull its old glibc pieces into this process (webOS 6.5.3:
# "/lib/libpthread.so.0: undefined symbol: __libc_vfork, version GLIBC_PRIVATE"): they are kept aside here and
# put back for the programs python starts (sitecustomize.py).
P=$(cd "$(dirname "$0")/.." && pwd)
[ -n "${LD_PRELOAD+x}" ] && { WEBOSATL_HOST_LD_PRELOAD=$LD_PRELOAD; export WEBOSATL_HOST_LD_PRELOAD; }
[ -n "${LD_LIBRARY_PATH+x}" ] && { WEBOSATL_HOST_LD_LIBRARY_PATH=$LD_LIBRARY_PATH; export WEBOSATL_HOST_LD_LIBRARY_PATH; }
unset LD_PRELOAD LD_LIBRARY_PATH
export PYTHONHOME=$P PYTHONDONTWRITEBYTECODE=1 SSL_CERT_FILE=${SSL_CERT_FILE:-$P/lib/cacert.pem}
exec "$P/lib/ld-linux.so.3" --library-path "$P/lib" --argv0 python3 "$P/bin/python3.13.bin" "$@"
SH
chmod 755 $O/bin/python3
# the TV's /etc/ld.so.preload must not reach this glibc (webOS 6 preloads its own older libraries): same-length rename
python3 - $O/lib/ld-linux.so.3 <<'PY'
import sys
p = sys.argv[1]; b = open(p, "rb").read(); a, n = b"/etc/ld.so.preload\0", b"/etc/ld.so.nopreld\0"
assert b.count(a) == 1; open(p, "wb").write(b.replace(a, n))
PY
rm -f $O/lib/$V/sitecustomize.py   # Debian's is a symlink into /etc
cat > $O/lib/$V/sitecustomize.py <<'PY'
# bundled python3 (ATL WebOS): give the programs python starts the TV's LD_PRELOAD / LD_LIBRARY_PATH back
import os
for _k in ("LD_PRELOAD", "LD_LIBRARY_PATH"):
    _v = os.environ.pop("WEBOSATL_HOST_" + _k, None)
    if _v is not None:
        os.environ[_k] = _v
PY
du -sh $O; ls $O/lib | head -40
