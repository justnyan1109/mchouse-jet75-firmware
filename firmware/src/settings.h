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
/* USBHS HID polling mode (keyboard EP3 + extended EP4): 0=8 kHz, 1=4 kHz, 2=2 kHz,
 * 3=1 kHz, 4=500 Hz, 5=250 Hz. Stored in the former light_pad byte of the v8 blob
 * (old v8 blobs have 0 there -> 8 kHz default); applied by descriptor init at boot and
 * after SET_USB_POLL/profile-switch reboots. */
extern uint8_t  settings_usb_poll_rate;

/* ---- lighting ---- */
#define SETTINGS_LIGHT_EFFECTS 9      /* 0 static, 1 reactive, 2 rainbow, 3 breathing, 4 gradient, 5 off, 6 trail, 7 aurora, 8 ripple */
extern uint8_t  settings_light_effect;
extern uint8_t  settings_light_brightness;   /* 0..100 */
extern uint8_t  settings_light_speed;        /* 0..100 */
extern uint8_t  settings_light_c1[ 3 ];      /* base / primary colour */
extern uint8_t  settings_light_c2[ 3 ];      /* active / secondary colour */
extern uint8_t  settings_light_perkey[ SETTINGS_KEYS ][ 3 ]; /* static effect per-key colours (matrix index) */
/* lighting flags: bit0 Caps Lock indicator, bit1 Fn indicator (while layer active),
 * bit2 optional profile-switch flash animation */
#define SETTINGS_LIGHT_FLAG_CAPS          0x01u
#define SETTINGS_LIGHT_FLAG_FN            0x02u
#define SETTINGS_LIGHT_FLAG_PROFILE_FLASH 0x04u
#define SETTINGS_LIGHT_FLAG_MASK          0x07u
extern uint8_t  settings_light_flags;

/* ---- per-key trigger / rapid trigger (indexed by physical scan index, same as act/rel/range) ---- */
#define SETTINGS_RT_OFF        0      /* normal hysteresis act/rel */
#define SETTINGS_RT_NORMAL     1      /* rapid trigger: initial press at act, release by rt_up from peak */
#define SETTINGS_RT_CONTINUOUS 2      /* continuous rapid trigger: press/release by distances only */
extern uint8_t  settings_key_mode[ SETTINGS_KEYS ];
extern uint8_t  settings_rt_down[ SETTINGS_KEYS ];   /* 0.01 mm: press sensitivity / distance */
extern uint8_t  settings_rt_up[ SETTINGS_KEYS ];     /* 0.01 mm: release sensitivity / distance */
extern uint8_t  settings_dz_top[ SETTINGS_KEYS ];    /* 0.01 mm: top dead zone (forces rest below it) */
extern uint8_t  settings_dz_bottom[ SETTINGS_KEYS ]; /* 0.01 mm: bottom dead zone (clamps peak near bottom) */

/* ---- per-key depth curve presets (indexed by scan index, 2 bits packed in blob v8) ---- */
#define SETTINGS_CURVE_LINEAR  0   /* effective depth = raw depth */
#define SETTINGS_CURVE_SOFT    1   /* ease-out: faster rise, lighter press */
#define SETTINGS_CURVE_HARD    2   /* ease-in: slower rise, deeper press */
#define SETTINGS_CURVE_SCURVE  3   /* smoothstep: soft start and end, fast middle */
#define SETTINGS_CURVE_COUNT   4
extern uint8_t  settings_key_curve[ SETTINGS_KEYS ];

/* ---- advanced keys (per physical scan index) ----
 * adv_type: 0 none,
 *           1 toggle (latch),
 *           2 mod-tap (tap = normal action, hold = adv_hold after adv_time),
 *           3 SOCD/Snap Tap with partner key (adv_partner, adv_mode: 0 last-input, 1 cancel both, 2 priority this key),
 *           4 DKS / dynamic keystroke: up to 4 depth stages (adv_dks_thr, adv_dks_key),
 *           5 auto-shift: tap = normal key, hold >= adv_time = Shift + key,
 *           6 one-shot: tap arms keymap modifiers or Fn layer for the next key, hold works normally,
 *           7 tap-dance: 1x keymap, 2x adv_tap2, 3x adv_tap3, hold = adv_hold after adv_time,
 *           8 rapid strike (RS): partner pair, while both are held the deeper-pressed key wins,
 *           9 lift-tap (LT): partner pair, releasing one while the other is held re-triggers
 *             (25 ms release gap + press) the still-held partner key */
#define SETTINGS_ADV_NONE       0
#define SETTINGS_ADV_TOGGLE     1
#define SETTINGS_ADV_MODTAP     2
#define SETTINGS_ADV_SOCD       3
#define SETTINGS_ADV_DKS        4
#define SETTINGS_ADV_AUTOSHIFT  5
#define SETTINGS_ADV_ONESHOT    6
#define SETTINGS_ADV_TAPDANCE   7
#define SETTINGS_ADV_RS         8
#define SETTINGS_ADV_LT         9
#define SETTINGS_ADV_COUNT      10
#define SETTINGS_DKS_STAGES     4
#define SETTINGS_DKS_THR_MAX    40      /* 0.1 mm units (0..4.0 mm); 0 disables the stage */
extern uint8_t  settings_adv_type[ SETTINGS_KEYS ];
extern uint8_t  settings_adv_partner[ SETTINGS_KEYS ];   /* scan index 0..79 or 0xFF */
extern uint8_t  settings_adv_mode[ SETTINGS_KEYS ];
extern uint8_t  settings_adv_hold[ SETTINGS_KEYS ][ 3 ]; /* hold action (3-byte key action) for Mod-Tap / Tap-Dance */
extern uint8_t  settings_adv_time[ SETTINGS_KEYS ];      /* hold threshold / tap window, 10 ms units */
extern uint8_t  settings_adv_dks_thr[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ];       /* 0.1 mm, 0 = off */
extern uint8_t  settings_adv_dks_key[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ][ 2 ];  /* [mods, usage] HID */
extern uint8_t  settings_adv_tap2[ SETTINGS_KEYS ][ 2 ]; /* double-tap action [mods, usage] */
extern uint8_t  settings_adv_tap3[ SETTINGS_KEYS ][ 2 ]; /* triple-tap action [mods, usage] */

/* ---- combos / chords (up to 16 combos, 2..4 physical scan keys each) ----
 * keys[s] = physical scan index 0..79 or 0xFF (unused); action[3] is a keymap action
 * (0x10 keyboard key/mods, 0x30 consumer, 0x40 system); window is the chord press window
 * in 10 ms units (1..25 = 10..250 ms, 0 = combo disabled). */
#define SETTINGS_COMBOS           16
#define SETTINGS_COMBO_KEYS       4
#define SETTINGS_COMBO_WINDOW_MAX 25
typedef struct __attribute__((packed))
{
    uint8_t keys[ SETTINGS_COMBO_KEYS ];
    uint8_t action[ 3 ];
    uint8_t window;
} settings_combo_t;
extern settings_combo_t settings_combos[ SETTINGS_COMBOS ];

void settings_defaults( void );       /* fill RAM with stock defaults (does not save) */
void settings_init( void );           /* load active profile slot (or defaults + save if needed) */
int  settings_save( void );           /* write RAM settings to active profile slot, 0 on success */
int  settings_store_snapshot( uint32_t addr ); /* write RAM settings as a valid blob to any slot addr */
int  settings_blob_valid_at( uint32_t addr );  /* 1 if current-version valid blob at addr */
int  settings_reload_active( void );           /* re-read + apply active slot blob into RAM */
int  settings_loaded_ok( void );      /* 1 if flash contained valid settings */

#endif /* _SETTINGS_H_ */
