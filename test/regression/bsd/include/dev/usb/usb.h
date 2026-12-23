/* A stand-in for the header of the BSDs, with the parts that SDL uses */
#ifndef fake_usb_h_
#define fake_usb_h_

#include <stdint.h>
#include <sys/ioctl.h>

#define USB_MAX_DEVNAMELEN         16
#define USB_MAX_DEVNAMES           4
#define USB_MAX_DEVICES            128
#define USB_MAX_ENCODED_STRING_LEN 384

typedef uint8_t uWord[2];
#define UGETW(w) ((w)[0] | ((w)[1] << 8))

typedef struct
{
    uint8_t bLength;
    uint8_t bDescriptorType;
    uWord bString[126];
} usb_string_descriptor_t;

struct usb_ctl_report_desc
{
    int ucrd_size;
    unsigned char ucrd_data[1024];
};

struct usb_ctl_report
{
    int ucr_report;
    unsigned char ucr_data[1024];
};

struct usb_string_desc
{
    int usd_string_index;
    int usd_language_id;
    usb_string_descriptor_t usd_desc;
};

struct usb_device_info
{
    uint8_t udi_addr;
    char udi_product[USB_MAX_ENCODED_STRING_LEN];
    char udi_vendor[USB_MAX_ENCODED_STRING_LEN];
    char udi_serial[USB_MAX_ENCODED_STRING_LEN];
    uint16_t udi_productNo;
    uint16_t udi_vendorNo;
    uint16_t udi_releaseNo;
    int udi_nports;
    char udi_devnames[USB_MAX_DEVNAMES][USB_MAX_DEVNAMELEN];
    uint8_t udi_ports[16];
};

#define USB_DEVICEINFO      _IOWR('U', 4, struct usb_device_info)
#define USB_GET_REPORT_DESC _IOR('U', 21, struct usb_ctl_report_desc)
#define USB_GET_REPORT      _IOWR('U', 23, struct usb_ctl_report)
#define USB_SET_REPORT      _IOW('U', 24, struct usb_ctl_report)
#define USB_GET_REPORT_ID   _IOR('U', 25, int)
#define USB_GET_STRING_DESC _IOWR('U', 110, struct usb_string_desc)
#define USB_GET_DEVICEINFO  _IOR('U', 112, struct usb_device_info)

#endif /* fake_usb_h_ */
