/* cfgd - cfgd-v1 device protocol over HID: request [cmd,args...] -> reply [cmd|0x80,status,payload...] */
#ifndef CFGD_PROTO_H
#define CFGD_PROTO_H

#include <stddef.h>
#include <stdint.h>
#include "profile.h"

#define DEV_STATE_DISCONNECTED 0
#define DEV_STATE_CUSTOM       1
#define DEV_STATE_UPGRADER     2
#define DEV_STATE_STOCK        3

typedef struct
{
    int state;
    const char *state_name;
    int connected;        /* custom firmware device present */
    int info_ok;
    char info[ 128 ];     /* GET_INFO text */
    int has_bootflag;
    int bootflag;         /* trial boot flag parsed from "bf=<0|1>" */
    char product[ 128 ];
} dev_status_t;

/* Generic request/response. Returns 0 on success, negative on error:
 *  -1 device not found/open failed, -2 timeout, -3 write failed, -4 bad args */
int proto_xfer( const profile_t *pf, uint8_t cmd, const uint8_t *args, int args_len,
                uint8_t *resp, int resp_len );

/* Detect state (custom / upgrader / stock / disconnected); for custom also queries GET_INFO. */
void proto_status( const profile_t *pf, dev_status_t *st );

/* Convenience wrappers (all return 0 on success). */
int proto_get_info( const profile_t *pf, char *out, size_t out_sz, int *bootflag );
int proto_ping( const profile_t *pf, const uint8_t *data, int n, uint8_t *out, int *out_n );
int proto_read( const profile_t *pf, uint32_t addr, int len, uint8_t *out, int *out_n );
int proto_enter_boot( const profile_t *pf );
int proto_reboot( const profile_t *pf );

/* Hall sensor / key engine */
int proto_get_u16_array( const profile_t *pf, uint8_t cmd, uint16_t *out, int count ); /* chunks of 24 */
int proto_get_key_state( const profile_t *pf, int *calibrated, int *settings_ok, uint32_t *scans, int *mode, int *leds );
int proto_set_sensor_mode( const profile_t *pf, int mode );
int proto_get_keycfg( const profile_t *pf, int first, int count, uint16_t *acts, uint16_t *rels, uint16_t *ranges );
int proto_set_keycfg_one( const profile_t *pf, int index, uint16_t act, uint16_t rel, uint16_t range );
int proto_get_keymap( const profile_t *pf, int layer, uint8_t *out80x3 );
int proto_set_keymap_chunk( const profile_t *pf, int layer, int first, const uint8_t *acts3, int count );
/* Lighting */
typedef struct
{
    int effect;
    int brightness;
    int speed;
    uint8_t color1[ 3 ];
    uint8_t color2[ 3 ];
    int effects_count;
    int flags;             /* bit0 Caps Lock indicator, bit1 Fn key indicator */
} lighting_cfg_t;
int proto_get_lighting( const profile_t *pf, lighting_cfg_t *out );
int proto_set_lighting( const profile_t *pf, const lighting_cfg_t *cfg );
int proto_set_light_flags( const profile_t *pf, int flags );
int proto_get_perkey( const profile_t *pf, uint8_t *out80x3 );
int proto_set_perkey_chunk( const profile_t *pf, int first, const uint8_t *rgb, int count );

/* Per-key trigger / rapid trigger settings (5 bytes per key: mode, rt_down, rt_up, dz_top, dz_bottom) */
int proto_get_trigger( const profile_t *pf, uint8_t *out80x5 );
int proto_set_trigger_one( const profile_t *pf, int index, int mode, int rt_down, int rt_up, int dz_top, int dz_bottom );

/* Guided full-travel calibration */
int proto_fullcal_start( const profile_t *pf );
int proto_fullcal_finish( const profile_t *pf, int *calibrated );
int proto_fullcal_status( const profile_t *pf, int *active, int *done, uint8_t mask[ 10 ] );

/* Advanced keys: 7-byte records {type, partner, mode, hold[3], time10ms} per scan index */
int proto_get_adv( const profile_t *pf, uint8_t *out80x7 );
int proto_set_adv_chunk( const profile_t *pf, int first, const uint8_t *recs7, int count );
/* Extended advanced keys: 16-byte records per key
 * {dks_thr[4], dks_key[4][mods,usage], tap2[mods,usage], tap3[mods,usage]} */
int proto_get_adv2( const profile_t *pf, uint8_t *out80x16 );
int proto_set_adv2_chunk( const profile_t *pf, int first, const uint8_t *recs16, int count );
/* Combo/chord table: 16 records x 8 bytes {keys[4] (0..79 or 0xFF), action[3], window10ms} */
int proto_get_combos( const profile_t *pf, uint8_t *out16x8 );
int proto_set_combo_chunk( const profile_t *pf, int first, const uint8_t *recs8, int count );
/* Per-key depth curve presets: 80 bytes (0 linear, 1 soft, 2 hard, 3 S-curve), chunks of 20 */
int proto_get_key_curves( const profile_t *pf, uint8_t *out80 );
int proto_set_key_curve_chunk( const profile_t *pf, int first, const uint8_t *curves, int count );

/* Virtual analog axes: 4 x 10-byte configs
 * {enabled, source, target, curve, invert, max_output, deadzone u16, range u16} */
int proto_get_axes( const profile_t *pf, uint8_t *out40 );
int proto_set_axis( const profile_t *pf, int index, const uint8_t cfg10[ 10 ] );
int proto_save_axes( const profile_t *pf );

/* Backup/restore helpers: chunked reads from arbitrary flash and 256-byte page writes (0x64). */
int proto_read_chunks( const profile_t *pf, uint32_t addr, uint8_t *out, int len );
int proto_write_flash_page( const profile_t *pf, uint32_t addr, const uint8_t page[ 256 ] );

/* Safe self-OTA over HID (J75O raw code package): begin staged upload, 56-byte data chunks,
 * finish validation/apply (device reboots; on failure before apply old firmware stays). */
int proto_ota_begin( const profile_t *pf, uint32_t size, uint32_t crc, uint32_t *max_size, uint8_t *max_chunk );
int proto_ota_data( const profile_t *pf, uint32_t offset, const uint8_t *data, int len );
int proto_ota_finish( const profile_t *pf, uint32_t *pages );

/* USB polling mode (0..5: 8k/4k/2k/1k/500/250 Hz): GET returns active mode + intervals/Hz;
 * SET saves the active profile setting and makes the firmware reset to re-enumerate. */
int proto_get_usb_poll( const profile_t *pf, int *mode, int *hs_interval, int *fs_interval, int *hz );
int proto_set_usb_poll( const profile_t *pf, int mode );

/* Live colours: set all 80 matrix LEDs (RGB triplets) on the keyboard (RAM, ~1 s timeout) */
int proto_live_frame( const profile_t *pf, const uint8_t *rgb80x3 );

/* Host HID injection: the keyboard emits these as normal HID reports to the PC */
int proto_inject_kbd( const profile_t *pf, uint8_t mods, const uint8_t bitmap[ 16 ] );
int proto_inject_consumer( const profile_t *pf, uint16_t consumer, uint16_t system );
int proto_inject_mouse( const profile_t *pf, uint8_t buttons, int dx, int dy, int wheel );

/* Profile slots (8 independent settings profiles; slot 0 = legacy settings region, macros shared) */
int proto_get_profile( const profile_t *pf, int slot, int *active, int *valid, uint8_t name[ 16 ] );
int proto_profile_switch( const profile_t *pf, int slot, int *active );
int proto_profile_store( const profile_t *pf, int slot );
int proto_profile_rename( const profile_t *pf, int slot, const uint8_t name[ 16 ] );
int proto_profile_clear( const profile_t *pf, int slot );

/* Onboard keyboard macros (chunked slot read/write + flash save + preview playback) */
int proto_macro_caps( const profile_t *pf, int *slots, int *max_steps, int *def_size, int *name_len );
int proto_macro_read_slot( const profile_t *pf, int slot, int def_size, uint8_t *out );
int proto_macro_write_slot( const profile_t *pf, int slot, int def_size, const uint8_t *raw );
int proto_macro_play( const profile_t *pf, int slot );
int proto_macro_stop( const profile_t *pf );

int proto_cmd_save( const profile_t *pf );
int proto_cmd_reset( const profile_t *pf );
int proto_cmd_recalibrate( const profile_t *pf );

#endif /* CFGD_PROTO_H */
