/* xkey KEYCODE [HOLD_MS]: press and release one X keycode (evdev code + 8) on $DISPLAY with XTest, holding it HOLD_MS
 * (default 150). A HOLD_MS of 0 sends the press and the release in one request. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
typedef struct _XDisplay Display;
extern Display *XOpenDisplay(const char *);
extern int XFlush(Display *), XSync(Display *, int), XCloseDisplay(Display *);
extern int XTestFakeKeyEvent(Display *, unsigned int, int, unsigned long);
int main(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "usage: xkey KEYCODE [HOLD_MS]\n"); return 2; }
	Display *d = XOpenDisplay(NULL);
	if (!d) { fprintf(stderr, "no display\n"); return 1; }
	unsigned kc = atoi(argv[1]); int hold = argc > 2 ? atoi(argv[2]) : 150;
	XTestFakeKeyEvent(d, kc, 1, 0);
	if (hold > 0) { XSync(d, 0); usleep(hold * 1000); }
	XTestFakeKeyEvent(d, kc, 0, 0);
	XSync(d, 0);
	XCloseDisplay(d);
	return 0;
}
