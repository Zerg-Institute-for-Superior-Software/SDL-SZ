/* A stand-in for the header of FreeBSD, with the parts that SDL uses */
#ifndef fake_consio_h_
#define fake_consio_h_

#include <sys/ioctl.h>

struct mouse_info
{
    int operation;
    int data[8];
};
#define MOUSE_SHOW    0x01
#define MOUSE_HIDE    0x02
#define CONS_MOUSECTL _IOWR('c', 10, struct mouse_info)
#define CONS_SETKBD   _IO('c', 110)

struct vt_mode
{
    char mode;
    char waitv;
    short relsig;
    short acqsig;
    short frsig;
};
#define VT_AUTO    0
#define VT_PROCESS 1
#define VT_ACKACQ  2
#define VT_SETMODE _IOW('v', 2, struct vt_mode)
#define VT_RELDISP _IO('v', 4)

#endif /* fake_consio_h_ */
