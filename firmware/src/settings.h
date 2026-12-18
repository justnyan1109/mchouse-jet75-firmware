/* Persistent keyboard settings (thresholds + keymaps) stored in internal flash. */
#ifndef _SETTINGS_H_
#define _SETTINGS_H_

#include <stdint.h>
#include "board.h"

#define SETTINGS_LAYERS  4
#define SETTINGS_KEYS    BOARD_HALL_KEYS

extern uint16_t settings_act[ SETTINGS_KEYS ];
extern uint16_t settings_rel[ SETTINGS_KEYS ];
extern uint16_t settings_range[ SETTINGS_KEYS ];
extern uint8_t  settings_keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
/* sensor/key precision mode: 0 = raw/precise (no filtering, rest jitter visible),
 * 1 = balanced (light EMA + small deadzone), 2 = quiet (stronger EMA + deadzone) */
extern uint8_t  settings_sensor_mode;

/* ---- lighting ---- */
#define SETTINGS_LIGHT_EFFECTS 6      /* 0 static, 1 reactive, 2 rainbow wave, 3 breathing, 4 gradient, 5 off */
extern uint8_t  settings_light_effect;
extern uint8_t  settings_light_brightness;   /* 0..100 */
extern uint8_t  settings_light_speed;        /* 0..100 */
extern uint8_t  settings_light_c1[ 3 ];      /* base / primary colour */
extern uint8_t  settings_light_c2[ 3 ];      /* active / secondary colour */
extern uint8_t  settings_light_perkey[ SETTINGS_KEYS ][ 3 ]; /* static effect per-key colours (matrix index) */

/* ---- per-key trigger / rapid trigger (indexed by physical scan index, same as act/rel/range) ---- */
#define SETTINGS_RT_OFF        0      /* normal hysteresis act/rel */
#define SETTINGS_RT_NORMAL     1      /* rapid trigger: initial press at act, release by rt_up from peak */
#define SETTINGS_RT_CONTINUOUS 2      /* continuous rapid trigger: press/release by distances only */
extern uint8_t  settings_key_mode[ SETTINGS_KEYS ];
extern uint8_t  settings_rt_down[ SETTINGS_KEYS ];   /* 0.01 mm: press sensitivity / distance */
extern uint8_t  settings_rt_up[ SETTINGS_KEYS ];     /* 0.01 mm: release sensitivity / distance */
extern uint8_t  settings_dz_top[ SETTINGS_KEYS ];    /* 0.01 mm: top dead zone (forces rest below it) */
extern uint8_t  settings_dz_bottom[ SETTINGS_KEYS ]; /* 0.01 mm: bottom dead zone (clamps peak near bottom) */

/* ---- advanced keys (per physical scan index) ----
 * adv_type: 0 none, 1 toggle (latch), 2 mod-tap (tap = normal action, hold = adv_hold after adv_time),
 *           3 SOCD/Snap Tap with partner key (adv_partner, adv_mode: 0 last-input, 1 cancel both, 2 priority this key) */
#define SETTINGS_ADV_NONE     0
#define SETTINGS_ADV_TOGGLE   1
#define SETTINGS_ADV_MODTAP   2
#define SETTINGS_ADV_SOCD     3
extern uint8_t  settings_adv_type[ SETTINGS_KEYS ];
extern uint8_t  settings_adv_partner[ SETTINGS_KEYS ];   /* scan index 0..79 or 0xFF */
extern uint8_t  settings_adv_mode[ SETTINGS_KEYS ];
extern uint8_t  settings_adv_hold[ SETTINGS_KEYS ][ 3 ]; /* ModTap hold action (3-byte key action) */
extern uint8_t  settings_adv_time[ SETTINGS_KEYS ];      /* ModTap hold threshold, 10 ms units */

void settings_defaults( void );       /* fill RAM with stock defaults (does not save) */
void settings_init( void );           /* load from flash or defaults + save if needed */
int  settings_save( void );           /* write RAM settings to flash, 0 on success */
int  settings_loaded_ok( void );      /* 1 if flash contained valid settings */

#endif /* _SETTINGS_H_ */
