/* Key engine: Hall depth -> actuation -> layers/keymap -> boot keyboard HID report */
#ifndef _KEYS_H_
#define _KEYS_H_

#include <stdint.h>

void keys_init( void );
void keys_poll( void );                 /* call from main loop; processes new scans */
void keys_recalibrate( void );          /* restart resting-baseline calibration */
void keys_reset_state( void );          /* clear pressed/depth state */
int  keys_calibrated( void );
int  keys_any_down( void );
int  keys_boot_recovery( void );        /* Esc+Backspace held during boot calibration -> Upgrader */
uint8_t keys_ui_layer( void );          /* last effective keymap layer (held Fn / one-shot) */
uint8_t keys_ui_base_layer( void );     /* 0 Windows or 2 Mac base layer */
void keys_set_base_layer( uint8_t layer ); /* 0 = Windows, 2 = Mac (default after reset) */

/* Guided full-travel calibration: press each key to the bottom and release twice.
 * While active, normal HID output is suppressed; finish() stores per-key range so full
 * press maps to depth 1600. Returns number of calibrated keys. */
void keys_full_cal_start( void );
int  keys_full_cal_finish( void );
int  keys_full_cal_active( void );
int  keys_full_cal_count( void );
void keys_full_cal_mask( uint8_t mask[ 10 ] );

/* Host HID injection (merged with physical input; PC sees normal HID events from the keyboard) */
void keys_inject_kbd( uint8_t mods, const uint8_t bitmap[ 16 ] ); /* usages 0..127 bitmap; clear with zeros */
void keys_inject_consumer( uint16_t consumer, uint16_t system );
void keys_inject_mouse( uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel );
void keys_mouse_add_delta( int dx, int dy, int wheel ); /* add relative motion (virtual axes) */
uint16_t keys_get_depth( int key );     /* last depth (0..1600) for debug */
uint16_t keys_get_base( int key );      /* boot baseline ADC value */
uint16_t keys_get_depth_matrix( int matrix ); /* depth by stock keymap matrix index */
uint16_t keys_axis_depth( uint8_t axis_slot ); /* summed depth of keys mapped to action 0x80 axis */

#endif /* _KEYS_H_ */
