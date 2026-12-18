/* Per-key RGB LED output via the two I2C LED controllers (0x6C / 0x63) on I2C2.
 * Protocol and channel map reverse-engineered from stock V1.16 firmware (see REPORT.md).
 * LED index = stock keymap matrix index (0..79), 80/81 = extra LEDs. */
#ifndef _LEDS_H_
#define _LEDS_H_

#include <stdint.h>

void leds_init( void );                          /* configure I2C2 + init controllers + all-on mask */
void leds_off( void );                           /* abort transfer, black both banks (USB suspend) */
void leds_set( uint8_t index, uint8_t r, uint8_t g, uint8_t b );   /* index 0..81 (matrix index) */
void leds_set_all( uint8_t r, uint8_t g, uint8_t b );
void leds_service( void );                       /* call from main loop: sends one frame chunk per call */
int  leds_busy( void );
uint8_t leds_x( uint8_t matrix );               /* physical X (0..255) of matrix key, for effects */
uint8_t leds_y( uint8_t matrix );
uint32_t leds_error_count( void );
uint32_t leds_frames_sent( void );

#endif /* _LEDS_H_ */
