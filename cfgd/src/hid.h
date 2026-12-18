/* cfgd - minimal cross-platform raw HID transport (no external libraries)
 * Windows: SetupAPI + hid.dll (HidD_* / HidP_*) + overlapped ReadFile/WriteFile
 * Linux:   /dev/hidraw* + ioctl(HIDIOCGRAWINFO/HIDIOCGRAWNAME)
 */
#ifndef CFGD_HID_H
#define CFGD_HID_H

#include <stdint.h>

typedef struct
{
    uint16_t vid;
    uint16_t pid;
    uint16_t release;
    uint16_t usage_page;
    uint16_t usage;
    int input_len;       /* OS report buffer lengths incl. report id byte if any (0 on Linux) */
    int output_len;
    char path[ 512 ];    /* OS device path (opaque) */
    char product[ 128 ]; /* UTF-8 product string if available */
} hid_info_t;

typedef struct hid_dev hid_dev_t;

/* Enumerate present HID devices. cb returns non-zero to continue, 0 to stop.
 * Returns number of devices visited or -1 on error. */
int hid_enumerate( int (*cb)( const hid_info_t *info, void *user ), void *user );

/* Find first device with matching vid/pid (usage_page==0 matches any). 0 = found. */
int hid_find( uint16_t vid, uint16_t pid, uint16_t usage_page, hid_info_t *out );

/* Open device; report_size = HID report payload size without report id (e.g. 64). */
hid_dev_t *hid_open( const char *path, int report_size );
void hid_close( hid_dev_t *dev );

/* Returns bytes written or -1. */
int hid_write( hid_dev_t *dev, const uint8_t *data, int len );

/* Returns payload bytes read (>0), 0 on timeout, -1 on error.
 * With report_size set, a leading report-id 0 byte is stripped automatically. */
int hid_read_timeout( hid_dev_t *dev, uint8_t *buf, int len, int timeout_ms );

/* Feature reports (synchronous).  buf[0] is the report id, buf[1..len-1] the payload.
 * len is the total buffer length including the report id byte.  0 = success, -1 = error. */
int hid_get_feature( hid_dev_t *dev, uint8_t *buf, int len );
int hid_set_feature( hid_dev_t *dev, const uint8_t *buf, int len );

#endif /* CFGD_HID_H */
