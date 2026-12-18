#ifndef _HID_H_
#define _HID_H_

#include <stdint.h>

#define SET_REPORT_DEAL_OVER   0x00
#define SET_REPORT_WAIT_DEAL   0x01

extern uint8_t HID_Report_Buffer[ ];
extern volatile uint8_t HID_Set_Report_Flag;
extern volatile uint8_t hid_kbd_leds;
extern uint8_t hid_kbd_in_report[ 8 ];

/* send one 64-byte interrupt IN report on EP2 (config interface); returns 0 on success, -1 if EP busy */
int hid_send( const uint8_t *buf, uint16_t len );

/* send one keyboard-interface report on EP3 (exact report length, e.g. 8 / 16 / 3 bytes) */
int hid_kbd_send( const uint8_t *buf, uint16_t len );

/* send one report on EP4 (interface 2): NKRO id 2 (18 B) or consumer/system id 3/4 (3 B) */
int hid_ext_send( const uint8_t *buf, uint16_t len );

#endif /* _HID_H_ */
