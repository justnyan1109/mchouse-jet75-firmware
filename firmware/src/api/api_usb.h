/* api_usb.h - USBHS composite device bring-up abstraction (CH32V30x).
 *
 * Brings up the USBHS device with the descriptors from usb_desc.c and exposes
 * enumeration state.  HID report transport itself is in hid.h (hid_send /
 * hid_kbd_send / hid_ext_send); protocol framing is in proto.h.
 * Supplemental CDC ACM virtual COM port transport (EP5 notify IN, EP6 bulk IN,
 * EP7 bulk OUT) is exposed below for the cdc.c host-channel feature module.
 */
#ifndef API_USB_H
#define API_USB_H

#include <stdint.h>

/* Select HID polling mode (0=8 kHz .. 5=250 Hz) before api_usb_init(); descriptors are
 * patched so the host re-enumerates with the chosen HS bInterval / FS bInterval. */
void    api_usb_set_poll_mode( uint8_t mode );
uint8_t api_usb_poll_mode( void );
uint8_t api_usb_poll_hs_binterval( uint8_t mode );
uint8_t api_usb_poll_fs_binterval( uint8_t mode );
uint16_t api_usb_poll_hz( uint8_t mode );
uint8_t api_usb_hs_binterval( void );
uint8_t api_usb_fs_binterval( void );

/* Fill board-dependent string descriptors and start USBHS device (ENABLE). */
int  api_usb_init( void );

/* 1 when the host has configured the device (SET_CONFIGURATION seen). */
int  api_usb_enumerated( void );

/* 1 while the host bus is suspended (PC sleep/hibernate/shutdown with standby power).
 * Set/cleared by the USBHS suspend/wakeup interrupts on the USBHS_DevSleepStatus bit1. */
int  api_usb_suspended( void );

/* ---- CDC ACM virtual COM port transport ---- */
int      api_usb_cdc_ready( void );           /* 1 when enumerated + configured */
uint16_t api_usb_cdc_packet_size( void );     /* 512 in HS, 64 in FS */
int      api_usb_cdc_tx_busy( void );
int      api_usb_cdc_tx_packet( const uint8_t *buf, uint16_t len ); /* len 0 = ZLP */
uint16_t api_usb_cdc_rx_pop( uint8_t *out, uint16_t max );          /* drain RX ring */

#endif /* API_USB_H */
