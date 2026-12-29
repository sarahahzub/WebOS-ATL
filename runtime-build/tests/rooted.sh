# rooted.sh (sourced by hwrun.sh and padrun.sh): root_helper USB runs the launcher's root helper (native/atlvdec/rootd.c)
# in $H/root, whose /dev has the test's devices. The app does not see them there, as in a TV's jail: it can only get them
# from the helper, at $H/root/s. Needs root.
root_helper() {
	mkdir -p $H/root/proc/$$
	A=$HERE/../../../native/atlvdec
	cat > $H/rootd.c <<'END'
#include "rootd.h"
/* EVIOCGBIT(EV_KEY) on a FIFO: BTN_GAMEPAD */
int fake_ioctl(int fd, unsigned long r, unsigned char *k) { (void)fd, (void)r; k[0x130 / 8] = 1; return 0; }
int main(int c, char **v) { return rootd_main(c, v); }
END
	sed 's/ioctl(fd, EVIOCGBIT/fake_ioctl(fd, EVIOCGBIT/; s/^#include "rootd.h"/&\nint fake_ioctl(int, unsigned long, unsigned char *);/' "$A/rootd.c" > $H/rootd2.c
	gcc -static -DROOTD_TEST -DROOTD_CPU='"/none"' -I"$A" -o $H/root/rootd $H/rootd.c $H/rootd2.c || exit 1
	chroot $H/root /rootd --rootd /s $(id -u) $$ $1 &
	n=0; while [ ! -S $H/root/s ] && [ $n -lt 50 ]; do sleep 0.1; n=$((n+1)); done
}
