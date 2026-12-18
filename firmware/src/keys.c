/* Key engine (stage 2):
 *  - averages resting Hall values for the first BOARD_KEY_CAL_SCANS scans -> per-key baseline;
 *  - depth = clamp((baseline - value) * 4096 / range, 0..1600)  (stock units: filtered value = sum of 4 samples);
 *  - actuation with hysteresis: press at depth >= act, release at depth < rel;
 *  - keymap from persistent settings (4 layers, 3-byte actions: 0x10 mod/usage, 0xF0 Fn/special,
 *    0x30 consumer); Fn action (0xF0,0xFF,layer) selects the layer while held;
 *  - builds a standard 8-byte boot keyboard report on EP3 (sent only on change).
 */
#include <string.h>
#include "ch32v30x.h"
#include "ch32v30x_usbhs_device.h"
#include "board.h"
#include "hid.h"
#include "sensor.h"
#include "settings.h"
#include "lighting.h"
#include "api/api_time.h"
#include "macros.h"
#include "keys.h"

static uint16_t key_base[ SENSOR_KEYS ];
static uint16_t key_filt[ SENSOR_KEYS ];   /* smoothed value for modes 1/2 */
static uint16_t key_depth[ SENSOR_KEYS ];
static uint8_t  key_down[ SENSOR_KEYS ];
static uint32_t cal_sum[ SENSOR_KEYS ];
static uint16_t cal_n;
static uint8_t  calibrated;
static uint32_t last_scans;
static uint8_t  last_report[ 8 ];
static uint8_t  report_pending;
static uint16_t last_consumer, last_system;
static uint8_t  consumer_pending, system_pending;
static uint8_t  key_prev[ SENSOR_KEYS ];      /* previous poll state for press-edge detection */
static uint8_t  base_layer;                   /* 0 = Windows layers, 2 = Mac layers (Fn+O / Fn+P) */
static uint16_t key_min[ SENSOR_KEYS ];       /* RT: shallowest depth since release */
static uint16_t key_max[ SENSOR_KEYS ];       /* RT: deepest depth since press */
static uint8_t  nkro_last[ 18 ];              /* report id 2 + mods + 16-byte usage bitmap */
static uint8_t  nkro_pending;

/* guided full-travel calibration state (per scan index) */
static uint8_t  cal_full_active;
static uint16_t cal_full_max[ SENSOR_KEYS ];      /* deepest raw delta seen */
static uint16_t cal_full_peak[ SENSOR_KEYS ];     /* peak of current press cycle */
static uint8_t  cal_full_cycles[ SENSOR_KEYS ];   /* completed press-release cycles */
static uint8_t  cal_full_armed[ SENSOR_KEYS ];
static uint8_t  cal_full_done[ SENSOR_KEYS ];

/* advanced keys runtime state */
static uint32_t key_seq[ SENSOR_KEYS ];
static uint32_t seq_counter;
static uint8_t  adv_toggle_on[ SENSOR_KEYS ];
static uint8_t  mt_state[ SENSOR_KEYS ];      /* 0 idle, 1 pending, 2 hold, 3 tap pulse */
static uint32_t mt_t0[ SENSOR_KEYS ];
static uint32_t mt_tap_until[ SENSOR_KEYS ];
static uint8_t  mt_tap[ SENSOR_KEYS ][ 3 ];
static int8_t   macro_held[ SENSOR_KEYS ];    /* hold-mode macro slot owned by physical key, -1 none */

/* host-injected HID state, merged with physical input */
static uint8_t  inj_mods;
static uint8_t  inj_bitmap[ 16 ];
static uint16_t inj_consumer, inj_system;
static uint8_t  inj_mouse_buttons;
static int32_t  inj_dx, inj_dy, inj_wheel;
static uint8_t  inj_mouse_dirty;
static uint8_t  last_mouse_buttons;

void keys_inject_kbd( uint8_t mods, const uint8_t bitmap[ 16 ] )
{
    inj_mods = mods;
    memcpy( inj_bitmap, bitmap, 16 );
}

void keys_inject_consumer( uint16_t consumer, uint16_t system )
{
    inj_consumer = consumer;
    inj_system = system;
}

void keys_inject_mouse( uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel )
{
    inj_mouse_buttons = buttons;
    inj_dx += dx;
    inj_dy += dy;
    inj_wheel += wheel;
    if( inj_dx > 2048 ) inj_dx = 2048;
    if( inj_dx < -2048 ) inj_dx = -2048;
    if( inj_dy > 2048 ) inj_dy = 2048;
    if( inj_dy < -2048 ) inj_dy = -2048;
    if( inj_wheel > 512 ) inj_wheel = 512;
    if( inj_wheel < -512 ) inj_wheel = -512;
    inj_mouse_dirty = 1;
}

/* Fn special codes (F0 xx yy) executed once on press. */
static void handle_special( uint8_t code )
{
    switch( code )
    {
        case 0x2F: lighting_effect_step( 1 ); break;     /* next main light effect */
        case 0x2E: lighting_effect_step( -1 ); break;    /* previous effect */
        case 0x2C: lighting_effect_off( ); break;        /* light off */
        case 0x32: lighting_brightness_step( 10 ); break;/* brightness up */
        case 0x33: lighting_brightness_step( -10 ); break;/* brightness down */
        case 0x35: lighting_brightness_toggle( ); break; /* brightness 0 <-> last */
        case 0x36: lighting_speed_step( 10 ); break;     /* speed up */
        case 0x37: lighting_speed_step( -10 ); break;    /* speed down */
        case 0x3E: lighting_color_preset_step( 1 ); break;  /* next colour preset */
        case 0x3C:
        case 0x3D: lighting_color_preset_step( -1 ); break; /* previous colour preset */
        case 0x04: base_layer = 0; break;                /* Windows mode */
        case 0x05: base_layer = 2; break;                /* Mac mode */
        default: break;
    }
}

/* F0 preset combos (Win+Space etc): translate to modifier mask + HID usage. */
static int f0_combo( uint8_t code, uint8_t *mods, uint8_t *usage )
{
    switch( code )
    {
        case 0x51: *mods = 0x08; *usage = 0x2C; return 1;       /* Win+Space */
        case 0x53: *mods = 0x0A; *usage = 0x20; return 1;       /* Shift+Win+3 */
        case 0x54: *mods = 0x0A; *usage = 0x21; return 1;       /* Shift+Win+4 */
        case 0x57: *mods = 0x02; *usage = 0x45; return 1;       /* Shift+F12 */
        case 0x58: *mods = 0x08; *usage = 0x14; return 1;       /* Win+Q */
        default: return 0;
    }
}

extern uint8_t hid_kbd_in_report[ 8 ];

/* add a 3-byte key action to the pending HID report accumulators (used by advanced keys) */
static void accumulate_action( const uint8_t *a, uint8_t *mods, uint8_t keys[ 6 ], int *nkeys,
                               uint8_t *all_usages, int *nusages, uint16_t *consumer, uint16_t *system )
{
    if( a[ 0 ] == 0x10 )
    {
        *mods |= a[ 1 ];
        if( a[ 2 ] != 0 )
        {
            int dup = 0, k;
            for( k = 0; k < *nusages; k++ )
            {
                if( all_usages[ k ] == a[ 2 ] ) dup = 1;
            }
            if( !dup && *nusages < 128 )
            {
                all_usages[ ( *nusages )++ ] = a[ 2 ];
                if( *nkeys < 6 ) keys[ ( *nkeys )++ ] = a[ 2 ];
            }
        }
    }
    else if( a[ 0 ] == 0x30 )
    {
        if( *consumer == 0 ) *consumer = (uint16_t)( a[ 1 ] | ( a[ 2 ] << 8 ) );
    }
    else if( a[ 0 ] == 0x40 )
    {
        if( *system == 0 ) *system = (uint16_t)( a[ 1 ] | ( a[ 2 ] << 8 ) );
    }
    else if( a[ 0 ] == 0xF0 )
    {
        uint8_t cm = 0, cu = 0;
        if( f0_combo( a[ 1 ], &cm, &cu ) )
        {
            int dup = 0, k;
            *mods |= cm;
            for( k = 0; k < *nusages; k++ )
            {
                if( all_usages[ k ] == cu ) dup = 1;
            }
            if( !dup && *nusages < 128 )
            {
                all_usages[ ( *nusages )++ ] = cu;
                if( *nkeys < 6 ) keys[ ( *nkeys )++ ] = cu;
            }
        }
    }
}

/* Scan index -> keymap index.
 * ADC1 (low half, even scan indices) matches the stock key order directly.
 * ADC2 (high half, odd scan indices) lags by one rank/trigger on this setup: the value
 * observed at scan index k (odd) is the stock key (k - 2) mod 80. Verified live. */
static int scan_to_key( int k )
{
    if( k & 1 ) return ( k + 78 ) % SENSOR_KEYS;
    return k;
}

void keys_init( void )
{
    int i;
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        key_base[ i ] = 0;
        key_filt[ i ] = 0;
        key_depth[ i ] = 0;
        key_down[ i ] = 0;
        key_prev[ i ] = 0;
        key_min[ i ] = 0;
        key_max[ i ] = 0;
        cal_sum[ i ] = 0;
        macro_held[ i ] = -1;
    }
    cal_n = 0;
    calibrated = 0;
    base_layer = 0;
    last_scans = 0;
    report_pending = 0;
    nkro_pending = 0;
    memset( nkro_last, 0, sizeof( nkro_last ) );
    last_consumer = 0;
    last_system = 0;
    consumer_pending = 0;
    system_pending = 0;
    memset( last_report, 0, sizeof( last_report ) );
    memset( hid_kbd_in_report, 0, 8 );
}

void keys_recalibrate( void )
{
    int i;
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        key_base[ i ] = 0;
        key_filt[ i ] = 0;
        key_depth[ i ] = 0;
        key_down[ i ] = 0;
        key_prev[ i ] = 0;
        key_min[ i ] = 0;
        key_max[ i ] = 0;
        cal_full_max[ i ] = 0;
        cal_full_peak[ i ] = 0;
        cal_full_cycles[ i ] = 0;
        cal_full_armed[ i ] = 0;
        cal_full_done[ i ] = 0;
        key_seq[ i ] = 0;
        adv_toggle_on[ i ] = 0;
        mt_state[ i ] = 0;
        mt_t0[ i ] = 0;
        mt_tap_until[ i ] = 0;
        memset( mt_tap[ i ], 0, 3 );
        cal_sum[ i ] = 0;
        macro_held[ i ] = -1;
    }
    cal_n = 0;
    calibrated = 0;
    cal_full_active = 0;
    seq_counter = 0;
    macros_stop_all( );
}

void keys_full_cal_start( void )
{
    int i;
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        cal_full_max[ i ] = 0;
        cal_full_peak[ i ] = 0;
        cal_full_cycles[ i ] = 0;
        cal_full_armed[ i ] = 0;
        cal_full_done[ i ] = 0;
    }
    cal_full_active = 1;
    keys_reset_state( );
}

int keys_full_cal_active( void )
{
    return cal_full_active;
}

int keys_full_cal_count( void )
{
    int i, n = 0;
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        if( cal_full_done[ i ] ) n++;
    }
    return n;
}

void keys_full_cal_mask( uint8_t mask[ 10 ] )
{
    int i;
    memset( mask, 0, 10 );
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        if( cal_full_done[ i ] )
        {
            mask[ i >> 3 ] |= (uint8_t)( 1u << ( i & 7 ) );
        }
    }
}

int keys_full_cal_finish( void )
{
    int i, n = 0;
    cal_full_active = 0;
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        /* write a new range only for keys that completed two press-release cycles */
        if( cal_full_done[ i ] && cal_full_max[ i ] >= 200u )
        {
            uint32_t r = ( (uint32_t)cal_full_max[ i ] * 4096u ) / 1600u;
            if( r < 200u ) r = 200u;
            if( r > 4000u ) r = 4000u;
            settings_range[ i ] = (uint16_t)r;
            n++;
        }
    }
    return n;
}

void keys_reset_state( void )
{
    int i;
    macros_stop_all( );
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        key_down[ i ] = 0;
        key_prev[ i ] = 0;
        key_min[ i ] = 0;
        key_max[ i ] = 0;
        adv_toggle_on[ i ] = 0;
        mt_state[ i ] = 0;
        mt_tap_until[ i ] = 0;
        key_depth[ i ] = 0;
        key_filt[ i ] = key_base[ i ];
        macro_held[ i ] = -1;
    }
}

int keys_calibrated( void )
{
    return calibrated;
}

int keys_any_down( void )
{
    int i;
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        if( key_down[ i ] ) return 1;
    }
    return 0;
}

uint16_t keys_get_depth( int key )
{
    if( key < 0 || key >= (int)SENSOR_KEYS ) return 0;
    return key_depth[ key ];
}

uint16_t keys_get_base( int key )
{
    if( key < 0 || key >= (int)SENSOR_KEYS ) return 0;
    return key_base[ key ];
}

/* Depth by stock keymap matrix index (used by the LED layer: LED index = matrix index). */
uint16_t keys_get_depth_matrix( int matrix )
{
    int scan;
    if( matrix < 0 || matrix >= (int)SENSOR_KEYS ) return 0;
    scan = ( matrix & 1 ) ? ( ( matrix + 2 ) % SENSOR_KEYS ) : matrix;
    return key_depth[ scan ];
}

void keys_poll( void )
{
    uint32_t sc = sensor_scans;
    int i;

    if( sc == last_scans || sc == 0 ) return;
    last_scans = sc;

    if( !calibrated )
    {
        for( i = 0; i < (int)SENSOR_KEYS; i++ )
        {
            cal_sum[ i ] += sensor_val[ i ];
        }
        if( ++cal_n >= BOARD_KEY_CAL_SCANS )
        {
            for( i = 0; i < (int)SENSOR_KEYS; i++ )
            {
                key_base[ i ] = (uint16_t)( ( cal_sum[ i ] + ( cal_n / 2 ) ) / cal_n );
                key_filt[ i ] = key_base[ i ];
            }
            calibrated = 1;
        }
        return;
    }

    /* precision modes (settings_sensor_mode):
     *   0 = raw/precise: no extra filtering, no deadzone (rest jitter 0..8-12 visible)
     *   1 = balanced:    1/2 EMA + 5-count deadzone
     *   2 = quiet:       1/4 EMA + 8-count deadzone */
    const uint8_t mode = settings_sensor_mode;
    const int32_t deadzone = ( mode == 1 ) ? 5 : ( ( mode == 2 ) ? 8 : 0 );

    uint8_t fn_layer = base_layer;
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        uint16_t v = sensor_val[ i ];
        if( mode == 1 )
        {
            key_filt[ i ] = (uint16_t)( ( (uint32_t)key_filt[ i ] + v + 1u ) >> 1 );
            v = key_filt[ i ];
        }
        else if( mode == 2 )
        {
            key_filt[ i ] = (uint16_t)( ( (uint32_t)key_filt[ i ] * 3u + v + 2u ) >> 2 );
            v = key_filt[ i ];
        }
        else
        {
            key_filt[ i ] = v;
        }
        int32_t delta = (int32_t)key_base[ i ] - (int32_t)v - deadzone;
        uint32_t depth = 0;
        if( delta > 0 )
        {
            /* Stock units: the filtered Hall value is a sum of 4 samples, so delta_avg * 4.
             * depth = delta_sum * 1024 / range (range default 1850), clamped to 1600. */
            depth = ( (uint32_t)delta * 4096u ) / settings_range[ i ];
            if( depth > 1600u ) depth = 1600u;
        }
        key_depth[ i ] = (uint16_t)depth;

        if( cal_full_active )
        {
            /* full-travel calibration: suppress typing, track deepest raw delta and
             * count complete press-release cycles (press above ~220 counts, return < 70) */
            uint32_t d = ( delta > 0 ) ? (uint32_t)delta : 0u;
            if( d > 220u )
            {
                if( !cal_full_armed[ i ] )
                {
                    cal_full_armed[ i ] = 1;
                    cal_full_peak[ i ] = (uint16_t)d;
                }
                else if( d > cal_full_peak[ i ] )
                {
                    cal_full_peak[ i ] = (uint16_t)d;
                }
            }
            else if( d < 70u && cal_full_armed[ i ] )
            {
                if( cal_full_peak[ i ] > cal_full_max[ i ] ) cal_full_max[ i ] = cal_full_peak[ i ];
                if( cal_full_cycles[ i ] < 250u ) cal_full_cycles[ i ]++;
                cal_full_armed[ i ] = 0;
                cal_full_peak[ i ] = 0;
                if( cal_full_cycles[ i ] >= 2u ) cal_full_done[ i ] = 1;
            }
            key_down[ i ] = 0;
            key_min[ i ] = 0;
            key_max[ i ] = 0;
            continue;
        }

        /* per-key trigger mode: normal hysteresis / rapid trigger / continuous RT.
         * RT distances and dead zones are stored in 0.01 mm; depth is 1/400 mm -> *4. */
        {
            const uint8_t kmode = settings_key_mode[ i ];
            const uint32_t dz_top_u = (uint32_t)settings_dz_top[ i ] * 4u;
            const uint32_t dz_bot_u = (uint32_t)settings_dz_bottom[ i ] * 4u;
            const uint32_t rt_dn_u = (uint32_t)settings_rt_down[ i ] * 4u;
            const uint32_t rt_up_u = (uint32_t)settings_rt_up[ i ] * 4u;

            if( depth <= dz_top_u )
            {
                /* top dead zone: treated as rest, forces release */
                key_down[ i ] = 0;
                key_min[ i ] = 0;
                key_max[ i ] = 0;
            }
            else if( kmode == SETTINGS_RT_OFF )
            {
                if( !key_down[ i ] )
                {
                    if( depth >= settings_act[ i ] ) key_down[ i ] = 1;
                }
                else
                {
                    if( depth < settings_rel[ i ] ) key_down[ i ] = 0;
                }
                key_min[ i ] = (uint16_t)depth;
                key_max[ i ] = (uint16_t)depth;
            }
            else if( !key_down[ i ] )
            {
                uint32_t thr = (uint32_t)key_min[ i ] + rt_dn_u;
                if( kmode == SETTINGS_RT_NORMAL && thr < (uint32_t)settings_act[ i ] )
                {
                    /* mode 1: from rest (or after lifting below act) press needs act */
                    thr = (uint32_t)settings_act[ i ];
                }
                if( depth >= thr )
                {
                    key_down[ i ] = 1;
                    key_max[ i ] = (uint16_t)depth;
                }
                else if( depth < key_min[ i ] )
                {
                    key_min[ i ] = (uint16_t)depth;
                }
            }
            else
            {
                /* pressed: track peak with bottom dead zone clamp, release on lifting rt_up */
                uint32_t dclamp = depth;
                uint32_t max_allowed = ( dz_bot_u < 1600u ) ? ( 1600u - dz_bot_u ) : 0u;
                if( dclamp > max_allowed ) dclamp = max_allowed;
                if( dclamp > (uint32_t)key_max[ i ] ) key_max[ i ] = (uint16_t)dclamp;
                if( ( depth + rt_up_u ) <= (uint32_t)key_max[ i ] )
                {
                    key_down[ i ] = 0;
                    key_min[ i ] = (uint16_t)depth;
                }
            }
        }
        if( key_down[ i ] && !key_prev[ i ] ) key_seq[ i ] = ++seq_counter;
        if( key_down[ i ] )
        {
            int m = scan_to_key( i );
            const uint8_t *a = settings_keymap[ base_layer ][ m ];
            if( a[ 0 ] == 0xF0 && a[ 1 ] == 0xFF )
            {
                fn_layer = a[ 2 ];
                if( fn_layer >= SETTINGS_LAYERS ) fn_layer = (uint8_t)( base_layer + 1u );
            }
        }
    }

    /* SOCD / Snap Tap resolution on physical key states */
    uint8_t active[ SENSOR_KEYS ];
    memcpy( active, key_down, sizeof( active ) );
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        if( settings_adv_type[ i ] != SETTINGS_ADV_SOCD ) continue;
        {
            uint8_t p = settings_adv_partner[ i ];
            uint8_t mode = settings_adv_mode[ i ];
            if( p >= (uint8_t)SENSOR_KEYS || p == (uint8_t)i ) continue;
            if( active[ i ] && active[ p ] )
            {
                if( mode == 1u )
                {
                    active[ i ] = 0;
                    active[ p ] = 0;
                }
                else if( mode == 2u )
                {
                    active[ p ] = 0;
                }
                else
                {
                    if( key_seq[ i ] < key_seq[ p ] ) active[ i ] = 0;
                    else active[ p ] = 0;
                }
            }
        }
    }

    const uint8_t (*map)[ 3 ] = settings_keymap[ fn_layer ];

    uint8_t mods = 0;
    uint8_t keys[ 6 ];
    int nkeys = 0;
    uint8_t all_usages[ 128 ];
    int nusages = 0;
    uint16_t consumer = 0, system = 0;
    memset( keys, 0, sizeof( keys ) );

    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        if( !active[ i ] ) continue;
        if( settings_adv_type[ i ] == SETTINGS_ADV_TOGGLE ||
            settings_adv_type[ i ] == SETTINGS_ADV_MODTAP ) continue;
        int m = scan_to_key( i );
        const uint8_t *a = map[ m ];
        /* transparent entry (0x10, 0x00, 0x00) on an upper layer falls back to base layer */
        if( fn_layer != base_layer && a[ 0 ] == 0x10 && a[ 1 ] == 0 && a[ 2 ] == 0 )
        {
            a = settings_keymap[ base_layer ][ m ];
        }
        if( a[ 0 ] == 0x60 )
        {
            /* macro action: [0x60, slot, mode] */
            uint8_t slot = a[ 1 ];
            if( slot < MACROS_SLOTS && !key_prev[ i ] )
            {
                uint8_t mode = a[ 2 ];
                if( mode == MACRO_MODE_TOGGLE ) macros_toggle( slot );
                else if( mode == MACRO_MODE_ONCE ) macros_once( slot );
                else { macros_hold( slot, 1 ); macro_held[ i ] = (int8_t)slot; }
            }
            continue;
        }
        if( a[ 0 ] == 0x10 )
        {
            mods |= a[ 1 ];
            if( a[ 2 ] != 0 )
            {
                int dup = 0, k;
                for( k = 0; k < nusages; k++ )
                {
                    if( all_usages[ k ] == a[ 2 ] ) dup = 1;
                }
                if( !dup && nusages < 128 )
                {
                    all_usages[ nusages++ ] = a[ 2 ];
                    if( nkeys < 6 ) keys[ nkeys++ ] = a[ 2 ];
                }
            }
        }
        else if( a[ 0 ] == 0x30 )                /* Consumer control usage (16-bit) */
        {
            if( consumer == 0 ) consumer = (uint16_t)( a[ 1 ] | ( a[ 2 ] << 8 ) );
        }
        else if( a[ 0 ] == 0x40 )                /* System control usage (16-bit) */
        {
            if( system == 0 ) system = (uint16_t)( a[ 1 ] | ( a[ 2 ] << 8 ) );
        }
        else if( a[ 0 ] == 0xF0 )
        {
            uint8_t cm = 0, cu = 0;
            if( a[ 1 ] == 0xFF )
            {
                /* momentary layer handled above */
            }
            else if( f0_combo( a[ 1 ], &cm, &cu ) )
            {
                /* combo behaves like a normal key while held */
                int dup = 0, k;
                mods |= cm;
                for( k = 0; k < nusages; k++ )
                {
                    if( all_usages[ k ] == cu ) dup = 1;
                }
                if( !dup && nusages < 128 )
                {
                    all_usages[ nusages++ ] = cu;
                    if( nkeys < 6 ) keys[ nkeys++ ] = cu;
                }
            }
            else if( !key_prev[ i ] )
            {
                /* one-shot action on press edge */
                handle_special( a[ 1 ] );
            }
        }
    }

    /* stop hold-mode macros whose physical key is no longer active (released or SOCD-cancelled) */
    for( i = 0; i < (int)SENSOR_KEYS; i++ )
    {
        if( macro_held[ i ] >= 0 && !active[ i ] )
        {
            macros_hold( (uint8_t)macro_held[ i ], 0 );
            macro_held[ i ] = -1;
        }
    }

    /* advanced keys: Toggle and Mod-Tap (tap = normal resolved action, hold after threshold) */
    {
        uint32_t now = api_time_ms( );
        for( i = 0; i < (int)SENSOR_KEYS; i++ )
        {
            const uint8_t type = settings_adv_type[ i ];
            int m = scan_to_key( i );
            if( type == SETTINGS_ADV_TOGGLE )
            {
                if( key_down[ i ] && !key_prev[ i ] ) adv_toggle_on[ i ] ^= 1u;
                if( adv_toggle_on[ i ] )
                {
                    const uint8_t *a = map[ m ];
                    if( fn_layer != base_layer && a[ 0 ] == 0x10 && a[ 1 ] == 0 && a[ 2 ] == 0 )
                        a = settings_keymap[ base_layer ][ m ];
                    accumulate_action( a, &mods, keys, &nkeys, all_usages, &nusages, &consumer, &system );
                }
            }
            else if( type == SETTINGS_ADV_MODTAP )
            {
                if( key_down[ i ] && !key_prev[ i ] )
                {
                    const uint8_t *a = map[ m ];
                    if( fn_layer != base_layer && a[ 0 ] == 0x10 && a[ 1 ] == 0 && a[ 2 ] == 0 )
                        a = settings_keymap[ base_layer ][ m ];
                    mt_tap[ i ][ 0 ] = a[ 0 ];
                    mt_tap[ i ][ 1 ] = a[ 1 ];
                    mt_tap[ i ][ 2 ] = a[ 2 ];
                    mt_state[ i ] = 1;
                    mt_t0[ i ] = now;
                }
                if( mt_state[ i ] == 1u )
                {
                    if( !key_down[ i ] )
                    {
                        mt_state[ i ] = 3u;
                        mt_tap_until[ i ] = now + 25u;
                    }
                    else if( ( now - mt_t0[ i ] ) >= (uint32_t)settings_adv_time[ i ] * 10u )
                    {
                        mt_state[ i ] = 2u;
                    }
                }
                else if( mt_state[ i ] == 2u )
                {
                    if( !key_down[ i ] ) mt_state[ i ] = 0;
                }
                else if( mt_state[ i ] == 3u )
                {
                    if( (int32_t)( now - mt_tap_until[ i ] ) >= 0 ) mt_state[ i ] = 0;
                }
                if( mt_state[ i ] == 2u )
                {
                    accumulate_action( settings_adv_hold[ i ], &mods, keys, &nkeys, all_usages, &nusages, &consumer, &system );
                }
                else if( mt_state[ i ] == 3u )
                {
                    accumulate_action( mt_tap[ i ], &mods, keys, &nkeys, all_usages, &nusages, &consumer, &system );
                }
            }
        }
    }

    /* merge host-injected keyboard state into the pending report */
    mods |= inj_mods;
    for( int u = 1; u < 128; u++ )
    {
        if( inj_bitmap[ u >> 3 ] & ( 1u << ( u & 7 ) ) )
        {
            int dup = 0;
            for( int k = 0; k < nusages; k++ )
            {
                if( all_usages[ k ] == (uint8_t)u ) dup = 1;
            }
            if( !dup && nusages < 128 )
            {
                all_usages[ nusages++ ] = (uint8_t)u;
                if( nkeys < 6 ) keys[ nkeys++ ] = (uint8_t)u;
            }
        }
    }
    if( consumer == 0 ) consumer = inj_consumer;
    if( system == 0 ) system = inj_system;

    /* macro player: advance steps and merge active macro outputs into this report */
    {
        uint8_t macro_bitmap[ 16 ];
        uint16_t macro_consumer = 0, macro_system = 0;
        memset( macro_bitmap, 0, sizeof( macro_bitmap ) );
        macros_tick( api_time_ms( ) );
        macros_merge_kbd( &mods, macro_bitmap, &macro_consumer, &macro_system );
        for( int u = 1; u < 128; u++ )
        {
            if( macro_bitmap[ u >> 3 ] & ( 1u << ( u & 7 ) ) )
            {
                int dup = 0;
                for( int k = 0; k < nusages; k++ )
                {
                    if( all_usages[ k ] == (uint8_t)u ) dup = 1;
                }
                if( !dup && nusages < 128 )
                {
                    all_usages[ nusages++ ] = (uint8_t)u;
                    if( nkeys < 6 ) keys[ nkeys++ ] = (uint8_t)u;
                }
            }
        }
        if( consumer == 0 ) consumer = macro_consumer;
        if( system == 0 ) system = macro_system;
    }
    memcpy( key_prev, key_down, sizeof( key_prev ) );

    uint8_t report[ 8 ];
    report[ 0 ] = mods;
    report[ 1 ] = 0;
    memcpy( report + 2, keys, 6 );

    if( memcmp( report, last_report, 8 ) != 0 ) report_pending = 1;
    if( report_pending )
    {
        if( hid_kbd_send( report, 8 ) == 0 )
        {
            memcpy( last_report, report, 8 );
            memcpy( hid_kbd_in_report, report, 8 );
            report_pending = 0;
        }
    }

    /* consumer report id 3 on EP4 */
    if( consumer != last_consumer ) consumer_pending = 1;
    if( consumer_pending )
    {
        uint8_t rep[ 3 ];
        rep[ 0 ] = 3;
        rep[ 1 ] = (uint8_t)( consumer & 0xFF );
        rep[ 2 ] = (uint8_t)( consumer >> 8 );
        if( hid_ext_send( rep, 3 ) == 0 )
        {
            last_consumer = consumer;
            consumer_pending = 0;
        }
    }
    /* system report id 4 on EP4 */
    if( system != last_system ) system_pending = 1;
    if( system_pending )
    {
        uint8_t rep[ 3 ];
        rep[ 0 ] = 4;
        rep[ 1 ] = (uint8_t)( system & 0xFF );
        rep[ 2 ] = (uint8_t)( system >> 8 );
        if( hid_ext_send( rep, 3 ) == 0 )
        {
            last_system = system;
            system_pending = 0;
        }
    }

    /* NKRO report id 2 on EP4: only keys that did not fit into the 6-key boot report.
     * The boot keyboard interface stays untouched (1-6 keys); extra keys travel in the
     * 128-bit usage bitmap on interface 2, so both hosts see every key without duplicates. */
    {
        uint8_t nkro[ 18 ];
        memset( nkro, 0, sizeof( nkro ) );
        nkro[ 0 ] = 2;
        nkro[ 1 ] = mods;
        for( int u = 0; u < nusages; u++ )
        {
            uint8_t usage = all_usages[ u ];
            int inboot = 0, k;
            if( usage >= 0x80u ) continue;
            for( k = 0; k < nkeys; k++ )
            {
                if( keys[ k ] == usage ) inboot = 1;
            }
            if( !inboot )
            {
                nkro[ 2 + ( usage >> 3 ) ] |= (uint8_t)( 1u << ( usage & 7u ) );
            }
        }
        /* no overflow keys -> keep the NKRO keyboard idle (no duplicate modifiers) */
        {
            int any = 0, k;
            for( k = 2; k < 18; k++ ) any |= nkro[ k ];
            if( !any ) nkro[ 1 ] = 0;
        }
        if( memcmp( nkro, nkro_last, sizeof( nkro ) ) != 0 ) nkro_pending = 1;
        if( nkro_pending )
        {
            if( hid_ext_send( nkro, 18 ) == 0 )
            {
                memcpy( nkro_last, nkro, sizeof( nkro ) );
                nkro_pending = 0;
            }
        }
    }

    /* injected + macro mouse report id 5 on EP4: buttons + relative X/Y/Wheel (int8 each) */
    {
        uint8_t macro_mouse_buttons = 0;
        int32_t mdx = 0, mdy = 0, mw = 0;
        macros_get_mouse( &macro_mouse_buttons, &mdx, &mdy, &mw );
        if( mdx || mdy || mw )
        {
            inj_dx += mdx;
            inj_dy += mdy;
            inj_wheel += mw;
            if( inj_dx > 2048 ) inj_dx = 2048;
            if( inj_dx < -2048 ) inj_dx = -2048;
            if( inj_dy > 2048 ) inj_dy = 2048;
            if( inj_dy < -2048 ) inj_dy = -2048;
            if( inj_wheel > 512 ) inj_wheel = 512;
            if( inj_wheel < -512 ) inj_wheel = -512;
            inj_mouse_dirty = 1;
        }
        uint8_t out_buttons = (uint8_t)( inj_mouse_buttons | macro_mouse_buttons );
        if( inj_mouse_dirty || out_buttons != last_mouse_buttons )
        {
            int32_t dx = inj_dx, dy = inj_dy, wh = inj_wheel;
            if( dx > 127 ) dx = 127; else if( dx < -127 ) dx = -127;
            if( dy > 127 ) dy = 127; else if( dy < -127 ) dy = -127;
            if( wh > 127 ) wh = 127; else if( wh < -127 ) wh = -127;
            uint8_t mrep[ 5 ];
            mrep[ 0 ] = 5;
            mrep[ 1 ] = out_buttons;
            mrep[ 2 ] = (uint8_t)(int8_t)dx;
            mrep[ 3 ] = (uint8_t)(int8_t)dy;
            mrep[ 4 ] = (uint8_t)(int8_t)wh;
            if( hid_ext_send( mrep, 5 ) == 0 )
            {
                inj_dx -= dx; inj_dy -= dy; inj_wheel -= wh;
                last_mouse_buttons = out_buttons;
                if( inj_dx == 0 && inj_dy == 0 && inj_wheel == 0 ) inj_mouse_dirty = 0;
            }
        }
    }
}
