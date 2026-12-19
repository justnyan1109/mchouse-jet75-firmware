/* Persistent keyboard settings: per-key thresholds, 4 keymap layers, lighting, RT, advanced
 * keys and per-key depth curves, stored as a CRC-protected blob in internal flash at
 * BOARD_SETTINGS_FLASH_ADDR (version 8, 16 pages; older v2..v7 blobs are migrated
 * automatically). */
#include <string.h>
#include "ch32v30x.h"
#include "board.h"
#include "api/api_flash.h"
#include "settings.h"
#include "profiles.h"
#include "lighting.h"

typedef struct
{
    uint32_t magic;                              /* 'J75S' */
    uint16_t version;
    uint16_t size;                               /* sizeof( settings_blob_t ) */
    uint16_t act[ SETTINGS_KEYS ];
    uint16_t rel[ SETTINGS_KEYS ];
    uint16_t range[ SETTINGS_KEYS ];
    uint8_t  keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
    uint8_t  sensor_mode;
    uint8_t  light_effect;
    uint8_t  light_brightness;
    uint8_t  light_speed;
    uint8_t  light_c1[ 3 ];
    uint8_t  light_c2[ 3 ];
    uint8_t  light_flags;                        /* former light_pad[0]: status indicator overlay */
    uint8_t  light_pad;
    uint8_t  light_perkey[ SETTINGS_KEYS ][ 3 ];
    uint8_t  key_mode[ SETTINGS_KEYS ];
    uint8_t  rt_down[ SETTINGS_KEYS ];
    uint8_t  rt_up[ SETTINGS_KEYS ];
    uint8_t  dz_top[ SETTINGS_KEYS ];
    uint8_t  dz_bottom[ SETTINGS_KEYS ];
    uint8_t  adv_type[ SETTINGS_KEYS ];
    uint8_t  adv_partner[ SETTINGS_KEYS ];
    uint8_t  adv_mode[ SETTINGS_KEYS ];
    uint8_t  adv_hold[ SETTINGS_KEYS ][ 3 ];
    uint8_t  adv_time[ SETTINGS_KEYS ];
    uint8_t  adv_dks_thr[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ];
    uint8_t  adv_dks_key[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ][ 2 ];
    uint8_t  adv_tap2[ SETTINGS_KEYS ][ 2 ];
    uint8_t  adv_tap3[ SETTINGS_KEYS ][ 2 ];
    settings_combo_t combos[ SETTINGS_COMBOS ];
    uint32_t crc32;
} __attribute__((packed)) settings_blob_v7_t;

/* version 8 adds 2-bit depth-curve presets per key (80 keys -> 20 packed bytes).
 * All v7 fields keep identical offsets before the curve area; crc32 moves to the end. */
#define SETTINGS_CURVE_PACKED_LEN ( ( SETTINGS_KEYS + 3u ) / 4u )
typedef struct
{
    uint32_t magic;                              /* 'J75S' */
    uint16_t version;
    uint16_t size;                               /* sizeof( settings_blob_t ) */
    uint16_t act[ SETTINGS_KEYS ];
    uint16_t rel[ SETTINGS_KEYS ];
    uint16_t range[ SETTINGS_KEYS ];
    uint8_t  keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
    uint8_t  sensor_mode;
    uint8_t  light_effect;
    uint8_t  light_brightness;
    uint8_t  light_speed;
    uint8_t  light_c1[ 3 ];
    uint8_t  light_c2[ 3 ];
    uint8_t  light_flags;
    uint8_t  usb_poll_mode;                      /* former light_pad: 0=8 kHz .. 5=250 Hz */
    uint8_t  light_perkey[ SETTINGS_KEYS ][ 3 ];
    uint8_t  key_mode[ SETTINGS_KEYS ];
    uint8_t  rt_down[ SETTINGS_KEYS ];
    uint8_t  rt_up[ SETTINGS_KEYS ];
    uint8_t  dz_top[ SETTINGS_KEYS ];
    uint8_t  dz_bottom[ SETTINGS_KEYS ];
    uint8_t  adv_type[ SETTINGS_KEYS ];
    uint8_t  adv_partner[ SETTINGS_KEYS ];
    uint8_t  adv_mode[ SETTINGS_KEYS ];
    uint8_t  adv_hold[ SETTINGS_KEYS ][ 3 ];
    uint8_t  adv_time[ SETTINGS_KEYS ];
    uint8_t  adv_dks_thr[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ];
    uint8_t  adv_dks_key[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ][ 2 ];
    uint8_t  adv_tap2[ SETTINGS_KEYS ][ 2 ];
    uint8_t  adv_tap3[ SETTINGS_KEYS ][ 2 ];
    settings_combo_t combos[ SETTINGS_COMBOS ];
    uint8_t  curve_packed[ SETTINGS_CURVE_PACKED_LEN ];
    uint32_t crc32;
} __attribute__((packed)) settings_blob_t;

typedef char settings_blob_size_check[ ( sizeof( settings_blob_t ) <= BOARD_SETTINGS_FLASH_LEN ) ? 1 : -1 ];
typedef char settings_blob_v7_size_check[ ( sizeof( settings_blob_v7_t ) == 4072 ) ? 1 : -1 ];
typedef char settings_blob_v8_size_check[ ( sizeof( settings_blob_t ) == 4092 ) ? 1 : -1 ];
typedef char settings_curve_packed_check[ ( SETTINGS_CURVE_PACKED_LEN == 20u ) ? 1 : -1 ];
typedef char settings_combo_size_check[ ( sizeof( settings_combo_t ) == 8 ) ? 1 : -1 ];

/* version 6 layout (advanced keys incl. DKS / tap-dance extras, no combos) for migration */
typedef struct
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint16_t act[ SETTINGS_KEYS ];
    uint16_t rel[ SETTINGS_KEYS ];
    uint16_t range[ SETTINGS_KEYS ];
    uint8_t  keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
    uint8_t  sensor_mode;
    uint8_t  light_effect;
    uint8_t  light_brightness;
    uint8_t  light_speed;
    uint8_t  light_c1[ 3 ];
    uint8_t  light_c2[ 3 ];
    uint8_t  light_pad[ 2 ];
    uint8_t  light_perkey[ SETTINGS_KEYS ][ 3 ];
    uint8_t  key_mode[ SETTINGS_KEYS ];
    uint8_t  rt_down[ SETTINGS_KEYS ];
    uint8_t  rt_up[ SETTINGS_KEYS ];
    uint8_t  dz_top[ SETTINGS_KEYS ];
    uint8_t  dz_bottom[ SETTINGS_KEYS ];
    uint8_t  adv_type[ SETTINGS_KEYS ];
    uint8_t  adv_partner[ SETTINGS_KEYS ];
    uint8_t  adv_mode[ SETTINGS_KEYS ];
    uint8_t  adv_hold[ SETTINGS_KEYS ][ 3 ];
    uint8_t  adv_time[ SETTINGS_KEYS ];
    uint8_t  adv_dks_thr[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ];
    uint8_t  adv_dks_key[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ][ 2 ];
    uint8_t  adv_tap2[ SETTINGS_KEYS ][ 2 ];
    uint8_t  adv_tap3[ SETTINGS_KEYS ][ 2 ];
    uint32_t crc32;
} __attribute__((packed)) settings_blob_v6_t;

/* version 5 layout (advanced keys without DKS / tap-dance extras) for migration */
typedef struct
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint16_t act[ SETTINGS_KEYS ];
    uint16_t rel[ SETTINGS_KEYS ];
    uint16_t range[ SETTINGS_KEYS ];
    uint8_t  keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
    uint8_t  sensor_mode;
    uint8_t  light_effect;
    uint8_t  light_brightness;
    uint8_t  light_speed;
    uint8_t  light_c1[ 3 ];
    uint8_t  light_c2[ 3 ];
    uint8_t  light_pad[ 2 ];
    uint8_t  light_perkey[ SETTINGS_KEYS ][ 3 ];
    uint8_t  key_mode[ SETTINGS_KEYS ];
    uint8_t  rt_down[ SETTINGS_KEYS ];
    uint8_t  rt_up[ SETTINGS_KEYS ];
    uint8_t  dz_top[ SETTINGS_KEYS ];
    uint8_t  dz_bottom[ SETTINGS_KEYS ];
    uint8_t  adv_type[ SETTINGS_KEYS ];
    uint8_t  adv_partner[ SETTINGS_KEYS ];
    uint8_t  adv_mode[ SETTINGS_KEYS ];
    uint8_t  adv_hold[ SETTINGS_KEYS ][ 3 ];
    uint8_t  adv_time[ SETTINGS_KEYS ];
    uint32_t crc32;
} __attribute__((packed)) settings_blob_v5_t;

/* version 4 layout (no advanced keys) for migration */
typedef struct
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint16_t act[ SETTINGS_KEYS ];
    uint16_t rel[ SETTINGS_KEYS ];
    uint16_t range[ SETTINGS_KEYS ];
    uint8_t  keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
    uint8_t  sensor_mode;
    uint8_t  light_effect;
    uint8_t  light_brightness;
    uint8_t  light_speed;
    uint8_t  light_c1[ 3 ];
    uint8_t  light_c2[ 3 ];
    uint8_t  light_pad[ 2 ];
    uint8_t  light_perkey[ SETTINGS_KEYS ][ 3 ];
    uint8_t  key_mode[ SETTINGS_KEYS ];
    uint8_t  rt_down[ SETTINGS_KEYS ];
    uint8_t  rt_up[ SETTINGS_KEYS ];
    uint8_t  dz_top[ SETTINGS_KEYS ];
    uint8_t  dz_bottom[ SETTINGS_KEYS ];
    uint32_t crc32;
} __attribute__((packed)) settings_blob_v4_t;

/* version 3 layout (lighting, no RT) for migration */
typedef struct
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint16_t act[ SETTINGS_KEYS ];
    uint16_t rel[ SETTINGS_KEYS ];
    uint16_t range[ SETTINGS_KEYS ];
    uint8_t  keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
    uint8_t  sensor_mode;
    uint8_t  light_effect;
    uint8_t  light_brightness;
    uint8_t  light_speed;
    uint8_t  light_c1[ 3 ];
    uint8_t  light_c2[ 3 ];
    uint8_t  light_pad[ 2 ];
    uint8_t  light_perkey[ SETTINGS_KEYS ][ 3 ];
    uint32_t crc32;
} __attribute__((packed)) settings_blob_v3_t;

/* version 2 layout (without lighting) for migration */
typedef struct
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint16_t act[ SETTINGS_KEYS ];
    uint16_t rel[ SETTINGS_KEYS ];
    uint16_t range[ SETTINGS_KEYS ];
    uint8_t  keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
    uint8_t  sensor_mode;
    uint8_t  pad[ 3 ];
    uint32_t crc32;
} __attribute__((packed)) settings_blob_v2_t;

#define SETTINGS_MAGIC   0x5335374Au             /* "J75S" (LE bytes 'J','7','5','S') */
#define SETTINGS_VERSION 9u

#include "keys_map.inc"
#include "leds.h"

uint16_t settings_act[ SETTINGS_KEYS ];
uint16_t settings_rel[ SETTINGS_KEYS ];
uint16_t settings_range[ SETTINGS_KEYS ];
uint8_t  settings_keymap[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
uint8_t  settings_sensor_mode;
uint8_t  settings_usb_poll_rate;
uint8_t  settings_light_effect;
uint8_t  settings_light_brightness;
uint8_t  settings_light_speed;
uint8_t  settings_light_c1[ 3 ];
uint8_t  settings_light_c2[ 3 ];
uint8_t  settings_light_perkey[ SETTINGS_KEYS ][ 3 ];
uint8_t  settings_light_flags;
uint8_t  settings_key_mode[ SETTINGS_KEYS ];
uint8_t  settings_rt_down[ SETTINGS_KEYS ];
uint8_t  settings_rt_up[ SETTINGS_KEYS ];
uint8_t  settings_dz_top[ SETTINGS_KEYS ];
uint8_t  settings_dz_bottom[ SETTINGS_KEYS ];
uint8_t  settings_adv_type[ SETTINGS_KEYS ];
uint8_t  settings_adv_partner[ SETTINGS_KEYS ];
uint8_t  settings_adv_mode[ SETTINGS_KEYS ];
uint8_t  settings_adv_hold[ SETTINGS_KEYS ][ 3 ];
uint8_t  settings_adv_time[ SETTINGS_KEYS ];
uint8_t  settings_adv_dks_thr[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ];
uint8_t  settings_adv_dks_key[ SETTINGS_KEYS ][ SETTINGS_DKS_STAGES ][ 2 ];
uint8_t  settings_adv_tap2[ SETTINGS_KEYS ][ 2 ];
uint8_t  settings_adv_tap3[ SETTINGS_KEYS ][ 2 ];
settings_combo_t settings_combos[ SETTINGS_COMBOS ];
uint8_t  settings_key_curve[ SETTINGS_KEYS ];

static uint8_t blob_buf[ BOARD_SETTINGS_FLASH_LEN ] __attribute__((aligned(4)));
static uint8_t blob_loaded_ok;

static void settings_pack_curves( uint8_t out[ SETTINGS_CURVE_PACKED_LEN ] )
{
    int i;
    memset( out, 0, SETTINGS_CURVE_PACKED_LEN );
    for( i = 0; i < (int)SETTINGS_KEYS; i++ )
    {
        uint8_t c = settings_key_curve[ i ] & 0x03u;
        out[ i >> 2 ] |= (uint8_t)( c << ( ( i & 3 ) * 2 ) );
    }
}

static void settings_unpack_curves( const uint8_t in[ SETTINGS_CURVE_PACKED_LEN ] )
{
    int i;
    for( i = 0; i < (int)SETTINGS_KEYS; i++ )
    {
        uint8_t c = (uint8_t)( ( in[ i >> 2 ] >> ( ( i & 3 ) * 2 ) ) & 0x03u );
        settings_key_curve[ i ] = ( c < SETTINGS_CURVE_COUNT ) ? c : SETTINGS_CURVE_LINEAR;
    }
}

static uint32_t crc32_calc( const uint8_t *p, uint32_t len )
{
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t i;
    int b;
    for( i = 0; i < len; i++ )
    {
        crc ^= p[ i ];
        for( b = 0; b < 8; b++ )
        {
            crc = ( crc >> 1 ) ^ ( 0xEDB88320u & ( 0u - ( crc & 1u ) ) );
        }
    }
    return ~crc;
}

void settings_defaults( void )
{
    int i, l;
    for( i = 0; i < (int)SETTINGS_KEYS; i++ )
    {
        settings_act[ i ] = BOARD_KEY_ACT_DEFAULT;
        settings_rel[ i ] = BOARD_KEY_REL_DEFAULT;
        settings_range[ i ] = BOARD_KEY_RANGE_DEFAULT;
    }
    settings_sensor_mode = 0;                    /* default: raw/precise mode */
    settings_usb_poll_rate = 0;                  /* default: 8 kHz HS polling */
    /* lighting defaults: deep indigo base -> electric cyan active, 80% brightness */
    settings_light_effect = 1;                   /* reactive (Hall depth) */
    settings_light_brightness = 80;
    settings_light_speed = 50;
    settings_light_c1[ 0 ] = 14; settings_light_c1[ 1 ] = 12; settings_light_c1[ 2 ] = 40;
    settings_light_c2[ 0 ] = 0;  settings_light_c2[ 1 ] = 220; settings_light_c2[ 2 ] = 255;
    settings_light_flags = SETTINGS_LIGHT_FLAG_FN;   /* show Fn-layer shortcuts by default */
    for( i = 0; i < (int)SETTINGS_KEYS; i++ )
    {
        /* pleasant static default: left violet -> right cyan gradient by physical X */
        uint32_t x = leds_x( (uint8_t)i );       /* 0..255 */
        settings_light_perkey[ i ][ 0 ] = (uint8_t)( 110u - ( 110u * x ) / 255u );
        settings_light_perkey[ i ][ 1 ] = (uint8_t)( 40u + ( 190u * x ) / 255u );
        settings_light_perkey[ i ][ 2 ] = (uint8_t)( 200u + ( 55u * x ) / 255u );
        settings_key_mode[ i ] = SETTINGS_RT_OFF;
        settings_rt_down[ i ] = 30;              /* 0.30 mm */
        settings_rt_up[ i ] = 30;                /* 0.30 mm */
        settings_dz_top[ i ] = 0;
        settings_dz_bottom[ i ] = 0;
        settings_key_curve[ i ] = SETTINGS_CURVE_LINEAR;
        settings_adv_type[ i ] = SETTINGS_ADV_NONE;
        settings_adv_partner[ i ] = 0xFF;
        settings_adv_mode[ i ] = 0;
        settings_adv_hold[ i ][ 0 ] = 0x10;
        settings_adv_hold[ i ][ 1 ] = 0;
        settings_adv_hold[ i ][ 2 ] = 0;
        settings_adv_time[ i ] = 20;             /* 200 ms */
        /* DKS: sensible 0.1 mm stage defaults, no actions until the user assigns keys */
        for( int s = 0; s < SETTINGS_DKS_STAGES; s++ )
        {
            static const uint8_t dks_def[ SETTINGS_DKS_STAGES ] = { 10, 20, 30, 35 };
            settings_adv_dks_thr[ i ][ s ] = dks_def[ s ];
            settings_adv_dks_key[ i ][ s ][ 0 ] = 0;
            settings_adv_dks_key[ i ][ s ][ 1 ] = 0;
        }
        settings_adv_tap2[ i ][ 0 ] = 0;
        settings_adv_tap2[ i ][ 1 ] = 0;
        settings_adv_tap3[ i ][ 0 ] = 0;
        settings_adv_tap3[ i ][ 1 ] = 0;
    }
    for( int c = 0; c < SETTINGS_COMBOS; c++ )
    {
        for( int s = 0; s < SETTINGS_COMBO_KEYS; s++ ) settings_combos[ c ].keys[ s ] = 0xFF;
        settings_combos[ c ].action[ 0 ] = 0x10;
        settings_combos[ c ].action[ 1 ] = 0;
        settings_combos[ c ].action[ 2 ] = 0;
        settings_combos[ c ].window = 0;
    }
    for( l = 0; l < SETTINGS_LAYERS; l++ )
    {
        for( i = 0; i < (int)SETTINGS_KEYS; i++ )
        {
            settings_keymap[ l ][ i ][ 0 ] = default_keymap[ l ][ i ][ 0 ];
            settings_keymap[ l ][ i ][ 1 ] = default_keymap[ l ][ i ][ 1 ];
            settings_keymap[ l ][ i ][ 2 ] = default_keymap[ l ][ i ][ 2 ];
        }
    }
}

static uint32_t settings_active_addr( void )
{
    uint32_t addr = profiles_slot_addr( profiles_active_slot( ) );
    return addr ? addr : BOARD_SETTINGS_FLASH_ADDR;
}

/* Copy and sanitize all common v7/v8 fields (identical offsets before the curve area). */
static void settings_apply_common_v7( const settings_blob_v7_t *b )
{
    int i;
    memcpy( settings_act, b->act, sizeof( settings_act ) );
    memcpy( settings_rel, b->rel, sizeof( settings_rel ) );
    memcpy( settings_range, b->range, sizeof( settings_range ) );
    memcpy( settings_keymap, b->keymap, sizeof( settings_keymap ) );
    settings_sensor_mode = b->sensor_mode;
    if( settings_sensor_mode > 2 ) settings_sensor_mode = 0;
    settings_light_effect = b->light_effect;
    if( settings_light_effect >= SETTINGS_LIGHT_EFFECTS ) settings_light_effect = 1;
    settings_light_brightness = b->light_brightness;
    if( settings_light_brightness > 100 ) settings_light_brightness = 100;
    settings_light_speed = b->light_speed;
    if( settings_light_speed > 100 ) settings_light_speed = 100;
    memcpy( settings_light_c1, b->light_c1, 3 );
    memcpy( settings_light_c2, b->light_c2, 3 );
    settings_light_flags = b->light_flags & SETTINGS_LIGHT_FLAG_MASK;
    memcpy( settings_light_perkey, b->light_perkey, sizeof( settings_light_perkey ) );
    memcpy( settings_key_mode, b->key_mode, sizeof( settings_key_mode ) );
    memcpy( settings_rt_down, b->rt_down, sizeof( settings_rt_down ) );
    memcpy( settings_rt_up, b->rt_up, sizeof( settings_rt_up ) );
    memcpy( settings_dz_top, b->dz_top, sizeof( settings_dz_top ) );
    memcpy( settings_dz_bottom, b->dz_bottom, sizeof( settings_dz_bottom ) );
    memcpy( settings_adv_type, b->adv_type, sizeof( settings_adv_type ) );
    memcpy( settings_adv_partner, b->adv_partner, sizeof( settings_adv_partner ) );
    memcpy( settings_adv_mode, b->adv_mode, sizeof( settings_adv_mode ) );
    memcpy( settings_adv_hold, b->adv_hold, sizeof( settings_adv_hold ) );
    memcpy( settings_adv_time, b->adv_time, sizeof( settings_adv_time ) );
    memcpy( settings_adv_dks_thr, b->adv_dks_thr, sizeof( settings_adv_dks_thr ) );
    memcpy( settings_adv_dks_key, b->adv_dks_key, sizeof( settings_adv_dks_key ) );
    memcpy( settings_adv_tap2, b->adv_tap2, sizeof( settings_adv_tap2 ) );
    memcpy( settings_adv_tap3, b->adv_tap3, sizeof( settings_adv_tap3 ) );
    memcpy( settings_combos, b->combos, sizeof( settings_combos ) );
    for( i = 0; i < (int)SETTINGS_KEYS; i++ )
    {
        if( settings_range[ i ] < 200u ) settings_range[ i ] = 200u;
        else if( settings_range[ i ] > 4000u ) settings_range[ i ] = 4000u;
        if( settings_act[ i ] < 20u ) settings_act[ i ] = 20u;
        else if( settings_act[ i ] > 1600u ) settings_act[ i ] = 1600u;
        if( settings_rel[ i ] > settings_act[ i ] ) settings_rel[ i ] = settings_act[ i ];
        if( settings_rt_down[ i ] < 1u ) settings_rt_down[ i ] = 1u;
        if( settings_rt_up[ i ] < 1u ) settings_rt_up[ i ] = 1u;
        if( settings_key_mode[ i ] > 2u ) settings_key_mode[ i ] = 0;
        if( settings_adv_type[ i ] >= SETTINGS_ADV_COUNT ) settings_adv_type[ i ] = 0;
        if( settings_adv_partner[ i ] >= SETTINGS_KEYS ) settings_adv_partner[ i ] = 0xFF;
        if( settings_adv_mode[ i ] > 2u ) settings_adv_mode[ i ] = 0;
        if( settings_adv_time[ i ] == 0 ) settings_adv_time[ i ] = 20;
        for( int s = 0; s < SETTINGS_DKS_STAGES; s++ )
        {
            if( settings_adv_dks_thr[ i ][ s ] > SETTINGS_DKS_THR_MAX )
                settings_adv_dks_thr[ i ][ s ] = SETTINGS_DKS_THR_MAX;
        }
    }
    for( int c = 0; c < SETTINGS_COMBOS; c++ )
    {
        settings_combo_t *cm = &settings_combos[ c ];
        int valid = 0, dup = 0, p, s;
        if( cm->window > SETTINGS_COMBO_WINDOW_MAX ) cm->window = SETTINGS_COMBO_WINDOW_MAX;
        for( s = 0; s < SETTINGS_COMBO_KEYS; s++ )
        {
            if( cm->keys[ s ] >= (uint8_t)SETTINGS_KEYS ) { cm->keys[ s ] = 0xFF; continue; }
            for( p = 0; p < s; p++ )
            {
                if( cm->keys[ p ] == cm->keys[ s ] ) dup = 1;
            }
            valid++;
        }
        if( dup || valid < 2 ) cm->window = 0;
        if( !( ( cm->action[ 0 ] == 0x10 && ( cm->action[ 1 ] || cm->action[ 2 ] ) ) ||
                ( cm->action[ 0 ] == 0x30 && ( cm->action[ 1 ] || cm->action[ 2 ] ) ) ||
                ( cm->action[ 0 ] == 0x40 && ( cm->action[ 1 ] || cm->action[ 2 ] ) ) ) )
        {
            cm->window = 0;
        }
    }
    blob_loaded_ok = 1;
}

static int settings_apply_v8( const uint8_t *buf )
{
    const settings_blob_t *b = (const settings_blob_t *)buf;
    if( b->magic != SETTINGS_MAGIC || b->version != SETTINGS_VERSION ||
        b->size != (uint16_t)sizeof( settings_blob_t ) ||
        b->crc32 != crc32_calc( buf, (uint32_t)sizeof( settings_blob_t ) - 4u ) )
    {
        return 0;
    }
    settings_apply_common_v7( (const settings_blob_v7_t *)buf );
    settings_unpack_curves( b->curve_packed );
    settings_usb_poll_rate = ( b->usb_poll_mode < 6u ) ? b->usb_poll_mode : 0u;
    return 1;
}

/* Legacy stock Fn-layer assignments (old v8 default) for non-destructive v8->v9 migration:
 * entries whose current keymap still equals these old stock actions are replaced with the new
 * default Fn layer; customised assignments are preserved. */
typedef struct { uint8_t m, a, b, c; } legacy_fn_t;
static const legacy_fn_t legacy_fn_actions[ ] = {
    { 6, 0xF0, 0xA0, 0x00 }, { 9, 0x10, 0x00, 0x49 }, { 10, 0xF0, 0x32, 0x00 },
    { 11, 0xF0, 0x2F, 0x00 }, { 12, 0xF0, 0x36, 0x00 }, { 13, 0xF0, 0x04, 0x00 },
    { 16, 0xF0, 0x16, 0x00 }, { 19, 0x10, 0x00, 0x4D }, { 20, 0xF0, 0x15, 0x00 },
    { 23, 0xF0, 0x05, 0x00 }, { 26, 0xF0, 0x18, 0x00 }, { 35, 0x30, 0xB6, 0x00 },
    { 36, 0xF0, 0x1A, 0x00 }, { 45, 0x30, 0xCD, 0x00 }, { 49, 0x30, 0xE9, 0x00 },
    { 50, 0xF0, 0x08, 0x00 }, { 59, 0x30, 0xEA, 0x00 }, { 61, 0xF0, 0x33, 0x00 },
    { 62, 0xF0, 0x3E, 0x00 }, { 65, 0x30, 0x70, 0x00 }, { 69, 0x30, 0xB5, 0x00 },
    { 75, 0x30, 0x6F, 0x00 }, { 79, 0x30, 0xE2, 0x00 },
};
#define LEGACY_FN_COUNT ( (int)( sizeof( legacy_fn_actions ) / sizeof( legacy_fn_actions[ 0 ] ) ) )

static void settings_upgrade_fn_defaults( void )
{
    static const uint8_t layers[ 2 ] = { 1, 3 };
    int li, m, k;
    for( li = 0; li < 2; li++ )
    {
        uint8_t l = layers[ li ];
        for( m = 0; m < (int)SETTINGS_KEYS; m++ )
        {
            uint8_t *cur = settings_keymap[ l ][ m ];
            int stock = 0;
            if( m == 37 )
            {
                uint8_t oldv = ( l == 3u ) ? 3u : 1u;
                if( cur[ 0 ] == 0xF0u && cur[ 1 ] == 0xFFu && cur[ 2 ] == oldv ) stock = 1;
            }
            else if( m == 76 )
            {
                if( l == 1u && cur[ 0 ] == 0xF0u && cur[ 1 ] == 0x02u && cur[ 2 ] == 0u ) stock = 1;
                else if( l == 3u ) stock = 1;      /* was transparent on old Mac Fn layer */
            }
            else
            {
                for( k = 0; k < LEGACY_FN_COUNT; k++ )
                {
                    if( legacy_fn_actions[ k ].m == (uint8_t)m )
                    {
                        if( cur[ 0 ] == legacy_fn_actions[ k ].a &&
                            cur[ 1 ] == legacy_fn_actions[ k ].b &&
                            cur[ 2 ] == legacy_fn_actions[ k ].c )
                        {
                            stock = 1;
                        }
                        break;
                    }
                }
                if( !stock && cur[ 0 ] == 0x10u && cur[ 1 ] == 0u && cur[ 2 ] == 0u ) stock = 1;
            }
            if( stock )
            {
                cur[ 0 ] = default_keymap[ l ][ m ][ 0 ];
                cur[ 1 ] = default_keymap[ l ][ m ][ 1 ];
                cur[ 2 ] = default_keymap[ l ][ m ][ 2 ];
            }
        }
    }
}

/* v8 blobs have the same layout as v9 (4092 bytes, CRC32); v9 only changes the default Fn
 * layer and migrates it safely above. */
static int settings_v8_blob_valid( const uint8_t *buf )
{
    const settings_blob_t *b = (const settings_blob_t *)buf;
    if( b->magic != SETTINGS_MAGIC || b->version != 8u ||
        b->size != (uint16_t)sizeof( settings_blob_t ) )
    {
        return 0;
    }
    return ( b->crc32 == crc32_calc( buf, (uint32_t)sizeof( settings_blob_t ) - 4u ) ) ? 1 : 0;
}

static void settings_migrate_from_v8( const uint8_t *buf )
{
    const settings_blob_t *b = (const settings_blob_t *)buf;
    settings_defaults( );
    settings_apply_common_v7( (const settings_blob_v7_t *)buf );
    settings_unpack_curves( b->curve_packed );
    settings_usb_poll_rate = ( b->usb_poll_mode < 6u ) ? b->usb_poll_mode : 0u;
    settings_upgrade_fn_defaults( );
}

static int settings_v7_blob_valid( const uint8_t *buf )
{
    const settings_blob_v7_t *b = (const settings_blob_v7_t *)buf;
    if( b->magic != SETTINGS_MAGIC || b->version != 7u ||
        b->size != (uint16_t)sizeof( settings_blob_v7_t ) )
    {
        return 0;
    }
    return ( b->crc32 == crc32_calc( buf, (uint32_t)sizeof( settings_blob_v7_t ) - 4u ) ) ? 1 : 0;
}

void settings_init( void )
{
    const settings_blob_t *b = (const settings_blob_t *)blob_buf;
    uint32_t saddr = settings_active_addr( );
    int i;
    memcpy( blob_buf, (const void *)saddr, BOARD_SETTINGS_FLASH_LEN );
    blob_loaded_ok = 0;
    if( settings_apply_v8( blob_buf ) ) return;
    /* migrate v8 blob: new Fn lighting/media/OS defaults + standard palette rules */
    if( settings_v8_blob_valid( blob_buf ) )
    {
        settings_migrate_from_v8( blob_buf );
        settings_save( );
        return;
    }
    /* migrate v7 blob (adds per-key depth-curve presets, defaults to linear) */
    if( settings_v7_blob_valid( blob_buf ) )
    {
        const settings_blob_v7_t *o = (const settings_blob_v7_t *)blob_buf;
        settings_defaults( );
        settings_apply_common_v7( o );
        settings_upgrade_fn_defaults( );
        settings_save( );
        return;
    }
    /* migrate v6 blob (advanced keys 2.0, no combos) */
    if( b->magic == SETTINGS_MAGIC && b->version == 6u &&
        b->size == (uint16_t)sizeof( settings_blob_v6_t ) )
    {
        const settings_blob_v6_t *o = (const settings_blob_v6_t *)blob_buf;
        if( o->crc32 == crc32_calc( blob_buf, (uint32_t)sizeof( settings_blob_v6_t ) - 4u ) )
        {
            settings_defaults( );
            memcpy( settings_act, o->act, sizeof( settings_act ) );
            memcpy( settings_rel, o->rel, sizeof( settings_rel ) );
            memcpy( settings_range, o->range, sizeof( settings_range ) );
            memcpy( settings_keymap, o->keymap, sizeof( settings_keymap ) );
            settings_sensor_mode = ( o->sensor_mode <= 2 ) ? o->sensor_mode : 0;
            settings_light_effect = ( o->light_effect < SETTINGS_LIGHT_EFFECTS ) ? o->light_effect : 1;
            settings_light_brightness = ( o->light_brightness <= 100 ) ? o->light_brightness : 100;
            settings_light_speed = ( o->light_speed <= 100 ) ? o->light_speed : 50;
            memcpy( settings_light_c1, o->light_c1, 3 );
            memcpy( settings_light_c2, o->light_c2, 3 );
            memcpy( settings_light_perkey, o->light_perkey, sizeof( settings_light_perkey ) );
            memcpy( settings_key_mode, o->key_mode, sizeof( settings_key_mode ) );
            memcpy( settings_rt_down, o->rt_down, sizeof( settings_rt_down ) );
            memcpy( settings_rt_up, o->rt_up, sizeof( settings_rt_up ) );
            memcpy( settings_dz_top, o->dz_top, sizeof( settings_dz_top ) );
            memcpy( settings_dz_bottom, o->dz_bottom, sizeof( settings_dz_bottom ) );
            memcpy( settings_adv_type, o->adv_type, sizeof( settings_adv_type ) );
            memcpy( settings_adv_partner, o->adv_partner, sizeof( settings_adv_partner ) );
            memcpy( settings_adv_mode, o->adv_mode, sizeof( settings_adv_mode ) );
            memcpy( settings_adv_hold, o->adv_hold, sizeof( settings_adv_hold ) );
            memcpy( settings_adv_time, o->adv_time, sizeof( settings_adv_time ) );
            memcpy( settings_adv_dks_thr, o->adv_dks_thr, sizeof( settings_adv_dks_thr ) );
            memcpy( settings_adv_dks_key, o->adv_dks_key, sizeof( settings_adv_dks_key ) );
            memcpy( settings_adv_tap2, o->adv_tap2, sizeof( settings_adv_tap2 ) );
            memcpy( settings_adv_tap3, o->adv_tap3, sizeof( settings_adv_tap3 ) );
            for( i = 0; i < (int)SETTINGS_KEYS; i++ )
            {
                if( settings_key_mode[ i ] > 2u ) settings_key_mode[ i ] = 0;
                if( settings_adv_type[ i ] >= SETTINGS_ADV_COUNT ) settings_adv_type[ i ] = 0;
                if( settings_adv_partner[ i ] >= SETTINGS_KEYS ) settings_adv_partner[ i ] = 0xFF;
                if( settings_adv_mode[ i ] > 2u ) settings_adv_mode[ i ] = 0;
                if( settings_adv_time[ i ] == 0 ) settings_adv_time[ i ] = 20;
                for( int s = 0; s < SETTINGS_DKS_STAGES; s++ )
                {
                    if( settings_adv_dks_thr[ i ][ s ] > SETTINGS_DKS_THR_MAX )
                        settings_adv_dks_thr[ i ][ s ] = SETTINGS_DKS_THR_MAX;
                }
            }
            settings_save( );
            return;
        }
    }
    /* migrate v5 blob (advanced keys without DKS / tap-dance extras) */
    if( b->magic == SETTINGS_MAGIC && b->version == 5u &&
        b->size == (uint16_t)sizeof( settings_blob_v5_t ) )
    {
        const settings_blob_v5_t *o = (const settings_blob_v5_t *)blob_buf;
        if( o->crc32 == crc32_calc( blob_buf, (uint32_t)sizeof( settings_blob_v5_t ) - 4u ) )
        {
            settings_defaults( );
            memcpy( settings_act, o->act, sizeof( settings_act ) );
            memcpy( settings_rel, o->rel, sizeof( settings_rel ) );
            memcpy( settings_range, o->range, sizeof( settings_range ) );
            memcpy( settings_keymap, o->keymap, sizeof( settings_keymap ) );
            settings_sensor_mode = ( o->sensor_mode <= 2 ) ? o->sensor_mode : 0;
            settings_light_effect = ( o->light_effect < SETTINGS_LIGHT_EFFECTS ) ? o->light_effect : 1;
            settings_light_brightness = ( o->light_brightness <= 100 ) ? o->light_brightness : 100;
            settings_light_speed = ( o->light_speed <= 100 ) ? o->light_speed : 50;
            memcpy( settings_light_c1, o->light_c1, 3 );
            memcpy( settings_light_c2, o->light_c2, 3 );
            memcpy( settings_light_perkey, o->light_perkey, sizeof( settings_light_perkey ) );
            memcpy( settings_key_mode, o->key_mode, sizeof( settings_key_mode ) );
            memcpy( settings_rt_down, o->rt_down, sizeof( settings_rt_down ) );
            memcpy( settings_rt_up, o->rt_up, sizeof( settings_rt_up ) );
            memcpy( settings_dz_top, o->dz_top, sizeof( settings_dz_top ) );
            memcpy( settings_dz_bottom, o->dz_bottom, sizeof( settings_dz_bottom ) );
            memcpy( settings_adv_type, o->adv_type, sizeof( settings_adv_type ) );
            memcpy( settings_adv_partner, o->adv_partner, sizeof( settings_adv_partner ) );
            memcpy( settings_adv_mode, o->adv_mode, sizeof( settings_adv_mode ) );
            memcpy( settings_adv_hold, o->adv_hold, sizeof( settings_adv_hold ) );
            memcpy( settings_adv_time, o->adv_time, sizeof( settings_adv_time ) );
            for( i = 0; i < (int)SETTINGS_KEYS; i++ )
            {
                if( settings_key_mode[ i ] > 2u ) settings_key_mode[ i ] = 0;
                if( settings_adv_type[ i ] > SETTINGS_ADV_SOCD ) settings_adv_type[ i ] = 0;
                if( settings_adv_partner[ i ] >= SETTINGS_KEYS ) settings_adv_partner[ i ] = 0xFF;
                if( settings_adv_mode[ i ] > 2u ) settings_adv_mode[ i ] = 0;
                if( settings_adv_time[ i ] == 0 ) settings_adv_time[ i ] = 20;
            }
            settings_save( );
            return;
        }
    }
    /* migrate v4 blob (no advanced keys) */
    if( b->magic == SETTINGS_MAGIC && b->version == 4u &&
        b->size == (uint16_t)sizeof( settings_blob_v4_t ) )
    {
        const settings_blob_v4_t *o = (const settings_blob_v4_t *)blob_buf;
        if( o->crc32 == crc32_calc( blob_buf, (uint32_t)sizeof( settings_blob_v4_t ) - 4u ) )
        {
            uint8_t bak_pk[ SETTINGS_KEYS ][ 3 ];
            uint8_t bak_km[ SETTINGS_KEYS ], bak_rd[ SETTINGS_KEYS ], bak_ru[ SETTINGS_KEYS ];
            uint8_t bak_dt[ SETTINGS_KEYS ], bak_db[ SETTINGS_KEYS ];
            uint16_t bak_act[ SETTINGS_KEYS ], bak_rel[ SETTINGS_KEYS ], bak_range[ SETTINGS_KEYS ];
            uint8_t bak_map[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
            uint8_t bak_mode = o->sensor_mode, bak_eff = o->light_effect;
            uint8_t bak_br = o->light_brightness, bak_sp = o->light_speed;
            uint8_t bak_c1[ 3 ], bak_c2[ 3 ];
            memcpy( bak_act, o->act, sizeof( bak_act ) );
            memcpy( bak_rel, o->rel, sizeof( bak_rel ) );
            memcpy( bak_range, o->range, sizeof( bak_range ) );
            memcpy( bak_map, o->keymap, sizeof( bak_map ) );
            memcpy( bak_c1, o->light_c1, 3 );
            memcpy( bak_c2, o->light_c2, 3 );
            memcpy( bak_pk, o->light_perkey, sizeof( bak_pk ) );
            memcpy( bak_km, o->key_mode, sizeof( bak_km ) );
            memcpy( bak_rd, o->rt_down, sizeof( bak_rd ) );
            memcpy( bak_ru, o->rt_up, sizeof( bak_ru ) );
            memcpy( bak_dt, o->dz_top, sizeof( bak_dt ) );
            memcpy( bak_db, o->dz_bottom, sizeof( bak_db ) );
            settings_defaults( );
            memcpy( settings_act, bak_act, sizeof( settings_act ) );
            memcpy( settings_rel, bak_rel, sizeof( settings_rel ) );
            memcpy( settings_range, bak_range, sizeof( settings_range ) );
            memcpy( settings_keymap, bak_map, sizeof( settings_keymap ) );
            settings_sensor_mode = ( bak_mode <= 2 ) ? bak_mode : 0;
            settings_light_effect = ( bak_eff < SETTINGS_LIGHT_EFFECTS ) ? bak_eff : 1;
            settings_light_brightness = ( bak_br <= 100 ) ? bak_br : 100;
            settings_light_speed = ( bak_sp <= 100 ) ? bak_sp : 50;
            memcpy( settings_light_c1, bak_c1, 3 );
            memcpy( settings_light_c2, bak_c2, 3 );
            memcpy( settings_light_perkey, bak_pk, sizeof( settings_light_perkey ) );
            memcpy( settings_key_mode, bak_km, sizeof( settings_key_mode ) );
            memcpy( settings_rt_down, bak_rd, sizeof( settings_rt_down ) );
            memcpy( settings_rt_up, bak_ru, sizeof( settings_rt_up ) );
            memcpy( settings_dz_top, bak_dt, sizeof( settings_dz_top ) );
            memcpy( settings_dz_bottom, bak_db, sizeof( settings_dz_bottom ) );
            settings_save( );
            return;
        }
    }
    /* migrate v3 blob (with lighting, no RT) */
    if( b->magic == SETTINGS_MAGIC && b->version == 3u &&
        b->size == (uint16_t)sizeof( settings_blob_v3_t ) )
    {
        const settings_blob_v3_t *o = (const settings_blob_v3_t *)blob_buf;
        if( o->crc32 == crc32_calc( blob_buf, (uint32_t)sizeof( settings_blob_v3_t ) - 4u ) )
        {
            uint16_t bak_act[ SETTINGS_KEYS ], bak_rel[ SETTINGS_KEYS ], bak_range[ SETTINGS_KEYS ];
            uint8_t bak_map[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
            uint8_t bak_mode = o->sensor_mode;
            uint8_t bak_effect = o->light_effect, bak_br = o->light_brightness, bak_sp = o->light_speed;
            uint8_t bak_c1[ 3 ], bak_c2[ 3 ], bak_pk[ SETTINGS_KEYS ][ 3 ];
            memcpy( bak_act, o->act, sizeof( bak_act ) );
            memcpy( bak_rel, o->rel, sizeof( bak_rel ) );
            memcpy( bak_range, o->range, sizeof( bak_range ) );
            memcpy( bak_map, o->keymap, sizeof( bak_map ) );
            memcpy( bak_c1, o->light_c1, 3 );
            memcpy( bak_c2, o->light_c2, 3 );
            memcpy( bak_pk, o->light_perkey, sizeof( bak_pk ) );
            settings_defaults( );
            memcpy( settings_act, bak_act, sizeof( settings_act ) );
            memcpy( settings_rel, bak_rel, sizeof( settings_rel ) );
            memcpy( settings_range, bak_range, sizeof( settings_range ) );
            memcpy( settings_keymap, bak_map, sizeof( settings_keymap ) );
            settings_sensor_mode = ( bak_mode <= 2 ) ? bak_mode : 0;
            settings_light_effect = ( bak_effect < SETTINGS_LIGHT_EFFECTS ) ? bak_effect : 1;
            settings_light_brightness = ( bak_br <= 100 ) ? bak_br : 100;
            settings_light_speed = ( bak_sp <= 100 ) ? bak_sp : 50;
            memcpy( settings_light_c1, bak_c1, 3 );
            memcpy( settings_light_c2, bak_c2, 3 );
            memcpy( settings_light_perkey, bak_pk, sizeof( settings_light_perkey ) );
            settings_save( );
            return;
        }
    }
    /* migrate v2 blob (thresholds/keymaps/sensor mode) without losing user settings */
    if( b->magic == SETTINGS_MAGIC && b->version == 2u &&
        b->size == (uint16_t)sizeof( settings_blob_v2_t ) )
    {
        const settings_blob_v2_t *o = (const settings_blob_v2_t *)blob_buf;
        if( o->crc32 == crc32_calc( blob_buf, (uint32_t)sizeof( settings_blob_v2_t ) - 4u ) )
        {
            uint16_t bak_act[ SETTINGS_KEYS ], bak_rel[ SETTINGS_KEYS ], bak_range[ SETTINGS_KEYS ];
            uint8_t bak_map[ SETTINGS_LAYERS ][ SETTINGS_KEYS ][ 3 ];
            uint8_t bak_mode = o->sensor_mode;
            memcpy( bak_act, o->act, sizeof( bak_act ) );
            memcpy( bak_rel, o->rel, sizeof( bak_rel ) );
            memcpy( bak_range, o->range, sizeof( bak_range ) );
            memcpy( bak_map, o->keymap, sizeof( bak_map ) );
            settings_defaults( );
            memcpy( settings_act, bak_act, sizeof( settings_act ) );
            memcpy( settings_rel, bak_rel, sizeof( settings_rel ) );
            memcpy( settings_range, bak_range, sizeof( settings_range ) );
            memcpy( settings_keymap, bak_map, sizeof( settings_keymap ) );
            settings_sensor_mode = ( bak_mode <= 2 ) ? bak_mode : 0;
            settings_save( );
            return;
        }
    }
    /* no valid settings in flash yet: use stock defaults and store them */
    settings_defaults( );
    settings_save( );
}

int settings_loaded_ok( void )
{
    return blob_loaded_ok ? 1 : 0;
}

static uint32_t settings_build_blob( void )
{
    settings_blob_t *b = (settings_blob_t *)blob_buf;
    int i;
    for( i = 0; i < (int)sizeof( blob_buf ); i++ ) blob_buf[ i ] = 0;
    b->magic = SETTINGS_MAGIC;
    b->version = SETTINGS_VERSION;
    b->size = (uint16_t)sizeof( settings_blob_t );
    memcpy( b->act, settings_act, sizeof( settings_act ) );
    memcpy( b->rel, settings_rel, sizeof( settings_rel ) );
    memcpy( b->range, settings_range, sizeof( settings_range ) );
    memcpy( b->keymap, settings_keymap, sizeof( settings_keymap ) );
    b->sensor_mode = settings_sensor_mode;
    b->light_effect = settings_light_effect;
    b->light_brightness = settings_light_brightness;
    b->light_speed = settings_light_speed;
    memcpy( b->light_c1, settings_light_c1, 3 );
    memcpy( b->light_c2, settings_light_c2, 3 );
    b->light_flags = settings_light_flags & SETTINGS_LIGHT_FLAG_MASK;
    b->usb_poll_mode = ( settings_usb_poll_rate < 6u ) ? settings_usb_poll_rate : 0u;
    memcpy( b->light_perkey, settings_light_perkey, sizeof( settings_light_perkey ) );
    memcpy( b->key_mode, settings_key_mode, sizeof( settings_key_mode ) );
    memcpy( b->rt_down, settings_rt_down, sizeof( settings_rt_down ) );
    memcpy( b->rt_up, settings_rt_up, sizeof( settings_rt_up ) );
    memcpy( b->dz_top, settings_dz_top, sizeof( settings_dz_top ) );
    memcpy( b->dz_bottom, settings_dz_bottom, sizeof( settings_dz_bottom ) );
    memcpy( b->adv_type, settings_adv_type, sizeof( settings_adv_type ) );
    memcpy( b->adv_partner, settings_adv_partner, sizeof( settings_adv_partner ) );
    memcpy( b->adv_mode, settings_adv_mode, sizeof( settings_adv_mode ) );
    memcpy( b->adv_hold, settings_adv_hold, sizeof( settings_adv_hold ) );
    memcpy( b->adv_time, settings_adv_time, sizeof( settings_adv_time ) );
    memcpy( b->adv_dks_thr, settings_adv_dks_thr, sizeof( settings_adv_dks_thr ) );
    memcpy( b->adv_dks_key, settings_adv_dks_key, sizeof( settings_adv_dks_key ) );
    memcpy( b->adv_tap2, settings_adv_tap2, sizeof( settings_adv_tap2 ) );
    memcpy( b->adv_tap3, settings_adv_tap3, sizeof( settings_adv_tap3 ) );
    memcpy( b->combos, settings_combos, sizeof( settings_combos ) );
    settings_pack_curves( b->curve_packed );
    b->crc32 = crc32_calc( blob_buf, (uint32_t)sizeof( settings_blob_t ) - 4u );
    return b->crc32;
}

static int settings_write_blob( uint32_t addr, uint32_t crc )
{
    settings_blob_t *b = (settings_blob_t *)blob_buf;
    if( api_flash_write( addr, blob_buf, BOARD_SETTINGS_FLASH_LEN ) != 0 )
    {
        return -1;
    }
    /* verify */
    memcpy( blob_buf, (const void *)addr, BOARD_SETTINGS_FLASH_LEN );
    if( b->magic != SETTINGS_MAGIC || b->crc32 != crc )
    {
        return -2;
    }
    return 0;
}

int settings_save( void )
{
    uint32_t crc = settings_build_blob( );
    int rc = settings_write_blob( settings_active_addr( ), crc );
    if( rc != 0 ) return rc;
    blob_loaded_ok = 1;
    lighting_ack_saved( );
    return 0;
}

int settings_store_snapshot( uint32_t addr )
{
    uint32_t crc;
    if( addr == 0u ) return -1;
    crc = settings_build_blob( );
    return settings_write_blob( addr, crc );
}

int settings_blob_valid_at( uint32_t addr )
{
    const settings_blob_t *b = (const settings_blob_t *)addr;
    if( addr == 0u ) return 0;
    if( b->magic == SETTINGS_MAGIC &&
        ( b->version == SETTINGS_VERSION || b->version == 8u ) &&
        b->size == (uint16_t)sizeof( settings_blob_t ) )
    {
        return ( b->crc32 == crc32_calc( (const uint8_t *)addr, (uint32_t)sizeof( settings_blob_t ) - 4u ) ) ? 1 : 0;
    }
    return settings_v7_blob_valid( (const uint8_t *)addr );
}

int settings_reload_active( void )
{
    uint32_t addr = settings_active_addr( );
    blob_loaded_ok = 0;
    if( addr == 0u ) return 0;
    memcpy( blob_buf, (const void *)addr, BOARD_SETTINGS_FLASH_LEN );
    if( settings_apply_v8( blob_buf ) ) return 1;
    if( settings_v8_blob_valid( blob_buf ) )
    {
        settings_migrate_from_v8( blob_buf );
        (void)settings_save( );
        return 1;
    }
    if( settings_v7_blob_valid( blob_buf ) )
    {
        const settings_blob_v7_t *o = (const settings_blob_v7_t *)blob_buf;
        settings_defaults( );
        settings_apply_common_v7( o );
        settings_upgrade_fn_defaults( );
        (void)settings_save( );
        return 1;   /* RAM state is loaded even if flash rewrite failed */
    }
    return 0;
}
