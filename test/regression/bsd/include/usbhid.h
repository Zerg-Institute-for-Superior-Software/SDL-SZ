/* A stand-in for the header of the BSD library that parses HID reports, see usbhid(3). The test has the functions. */
#ifndef fake_usbhid_h_
#define fake_usbhid_h_

#include <stdint.h>

#define HID_PAGE(usage)  (((usage) >> 16) & 0xffff)
#define HID_USAGE(usage) ((usage) & 0xffff)

typedef struct report_desc *report_desc_t;
typedef struct hid_data *hid_data_t;

typedef enum hid_kind
{
    hid_input,
    hid_output,
    hid_feature,
    hid_collection,
    hid_endcollection
} hid_kind_t;

typedef struct hid_item
{
    int32_t logical_minimum;
    int32_t logical_maximum;
    int32_t usage;
    uint32_t report_size;
    uint32_t pos;
    hid_kind_t kind;
} hid_item_t;

report_desc_t hid_get_report_desc(int file);
void hid_dispose_report_desc(report_desc_t d);
hid_data_t hid_start_parse(report_desc_t d, int kindset, int id);
void hid_end_parse(hid_data_t s);
int hid_get_item(hid_data_t s, hid_item_t *h);
int hid_report_size(report_desc_t d, hid_kind_t k, int id);
int32_t hid_get_data(const void *p, const hid_item_t *h);
void hid_init(const char *file);

#endif /* fake_usbhid_h_ */
