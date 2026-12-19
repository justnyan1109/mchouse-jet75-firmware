/* Lighting engine: effects over 80 key LEDs + deferred flash save of lighting settings. */
#ifndef _LIGHTING_H_
#define _LIGHTING_H_

#include <stdint.h>

void lighting_init( void );
void lighting_invalidate( void );               /* force a full LED frame re-send (after profile switch) */
void lighting_profile_flash( uint8_t slot );    /* optional slot-coloured flash when bit2 of settings_light_flags is set */
void lighting_tick( uint32_t now_ms );          /* call every main loop iteration */
void lighting_notify_changed( void );           /* RAM lighting settings changed -> deferred save */
void lighting_live_set( uint8_t first, uint8_t count, const uint8_t *rgb ); /* host live frame chunk (RAM only, 1 s timeout) */
int  lighting_live_active( void );              /* 1 while host live colours override the built-in effect */

/* Fn-key actions (from keys.c) */
void lighting_effect_step( int dir );           /* next/previous effect (0..4) */
void lighting_effect_off( void );               /* effect 5 = off */
void lighting_brightness_step( int delta );     /* +/- 10 */
void lighting_brightness_toggle( void );        /* 0 <-> last non-zero */
void lighting_speed_step( int delta );          /* +/- 10 */
void lighting_color_preset_step( int dir );     /* next/previous colour preset (legacy) */
void lighting_color_step( int which, int dir ); /* 0 = primary c1, 1 = secondary c2 */
void lighting_ack_saved( void );                /* current lighting RAM matches flash */
void lighting_hold_saves( uint32_t ms );        /* pause deferred save (restore/OTA) */
void lighting_flush_pending( void );            /* force-save pending change before profile switch */

int  lighting_save_pending( void );

#endif /* _LIGHTING_H_ */
