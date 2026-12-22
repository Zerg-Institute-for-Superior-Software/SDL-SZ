/* A stand-in for the header of the BSDs, with the parts that SDL uses */
#ifndef fake_dev_usb_usbhid_h_
#define fake_dev_usb_usbhid_h_

#define UHID_INPUT_REPORT   1
#define UHID_OUTPUT_REPORT  2
#define UHID_FEATURE_REPORT 3

#define HUP_GENERIC_DESKTOP 0x0001
#define HUP_BUTTON          0x0009

#define HUG_X          0x0030
#define HUG_Y          0x0031
#define HUG_Z          0x0032
#define HUG_RX         0x0033
#define HUG_RY         0x0034
#define HUG_RZ         0x0035
#define HUG_SLIDER     0x0036
#define HUG_WHEEL      0x0038
#define HUG_HAT_SWITCH 0x0039

#endif /* fake_dev_usb_usbhid_h_ */
