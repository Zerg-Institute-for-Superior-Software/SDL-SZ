/* A stand-in for the header of the BSDs, with the parts that SDL uses */
#ifndef fake_usb_h_
#define fake_usb_h_

#include <stdint.h>
#include <sys/ioctl.h>

struct usb_ctl_report
{
    int ucr_report;
    unsigned char ucr_data[1024];
};

#define USB_GET_REPORT_ID _IOR('U', 25, int)

#endif /* fake_usb_h_ */
