/* api_usb.h - USBHS composite device bring-up abstraction (CH32V30x).
 *
 * Brings up the USBHS device with the descriptors from usb_desc.c and exposes
 * enumeration state.  HID report transport itself is in hid.h (hid_send /
 * hid_kbd_send / hid_ext_send); protocol framing is in proto.h.
 */
#ifndef API_USB_H
#define API_USB_H

#include <stdint.h>

/* Fill board-dependent string descriptors and start USBHS device (ENABLE). */
int  api_usb_init( void );

/* 1 when the host has configured the device (SET_CONFIGURATION seen). */
int  api_usb_enumerated( void );

#endif /* API_USB_H */
