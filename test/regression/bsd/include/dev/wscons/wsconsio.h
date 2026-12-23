/* A stand-in for the header of OpenBSD, with the parts that SDL uses */
#ifndef fake_wsconsio_h_
#define fake_wsconsio_h_

#include <sys/ioctl.h>
#include <sys/types.h>
#include <time.h>

#include <dev/wscons/wsksymvar.h>

struct wscons_event
{
    u_int type;
    int value;
    struct timespec time;
};
#define WSCONS_EVENT_KEY_UP      1
#define WSCONS_EVENT_KEY_DOWN    2
#define WSCONS_EVENT_ALL_KEYS_UP 3

struct wskbd_map_data
{
    u_int maplen;
    struct wscons_keymap *map;
};

#define WSKBD_LED_COMPOSE  0x08
#define WSKBD_TYPE_PC_AT   4
#define WSKBD_TYPE_USB     5
#define WSKBDIO_GTYPE       _IOR('W', 0, u_int)
#define WSKBDIO_SETLEDS     _IOW('W', 11, int)
#define WSKBDIO_GETLEDS     _IOR('W', 12, int)
#define WSKBDIO_GETMAP      _IOWR('W', 13, struct wskbd_map_data)
#define WSKBDIO_GETENCODING _IOR('W', 15, kbd_t)

#endif /* fake_wsconsio_h_ */
