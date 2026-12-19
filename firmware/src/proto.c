/* Custom firmware - simple own HID protocol (64-byte reports, no report id)
 *
 * Request:  [cmd, args...]                                   (host -> EP1 OUT)
 * Response: [cmd | 0x80, status, payload...]                 (EP2 IN, 64 bytes)
 *
 *   0x01 GET_INFO   -> ASCII BOARD_PROTO_INFO_PREFIX + "<date> <time> bf=<0|1>"
 *   0x02 PING       -> payload bytes 2..57 echoed
 *   0x10 READ_FLASH -> req[1..4]=addr LE, req[5]=len (<= BOARD_PROTO_READ_MAX) -> resp[2..]=flash/RAM bytes
 *   0x20 GET_SENSOR -> req[1]=first key, req[2]=count -> count x u16 LE filtered Hall values
 *   0x21 GET_RAW    -> same, but the latest raw ADC samples
 *   0x22 GET_SENSOR_DBG -> 12 x u32 sensor/ADC/DMA debug snapshot
 *   0x23 GET_KEYDEPTH -> req[1]=first key, req[2]=count -> count x u16 LE depth (0..1600)
 *   0x24 GET_KEYBASE  -> same, boot baseline ADC values (average counts)
 *   0x30 GET_KEYCFG -> [first,count] -> count x {u16 act, u16 rel, u16 range}
 *   0x31 SET_KEYCFG -> [first,count, count x 6 bytes] (RAM only; 0x35 saves)
 *   0x32 GET_KEYMAP -> [layer,first,count] -> count x 3-byte actions (type,a,b)
 *   0x33 SET_KEYMAP -> [layer,first,count, count x 3 bytes] (RAM only)
 *   0x38 GET_KEYSTATE -> flags: [2]=calibrated, [3]=settings loaded ok, [4..7]=scan counter u32, [8]=sensor mode
 *   0x39 GET_SENSOR_MODE -> [2]=mode (0 precise/raw, 1 balanced, 2 quiet)
 *   0x3A SET_SENSOR_MODE -> req[1]=mode (RAM only; save with 0x35)
 *   0x3B GET_LEDSTATS -> [2..5]=frames u32, [6..9]=i2c errors u32
 *   0x40 GET_LIGHTING -> [2]=effect, [3]=brightness, [4]=speed, [5..7]=c1 RGB, [8..10]=c2 RGB, [11]=effects count, [12]=status flags
 *   0x41 SET_LIGHTING -> req[1]=effect, [2]=brightness, [3]=speed, [4..6]=c1, [7..9]=c2 (deferred save)
 *   0x49 SET_LIGHT_FLAGS -> req[1]=flags (bit0 Caps Lock indicator, bit1 Fn indicator, bit2 profile-switch flash; deferred save)
 *   0x42 GET_LIGHT_PERKEY -> req[1]=first matrix idx, req[2]=count (<=20) -> count x RGB (3 bytes at resp[2..])
 *   0x43 SET_LIGHT_PERKEY -> req[1]=first, req[2]=count, req[3]=pad, req[4..]=count x RGB (deferred save)
 *   0x44 GET_TRIGGER -> req[1]=first scan idx, req[2]=count (<=12) -> count x {mode, rt_down, rt_up, dz_top, dz_bottom}
 *   0x45 SET_TRIGGER -> req[1]=first, req[2]=count (<=12), req[3]=pad, req[4..]=count x 5 bytes (RAM only; 0x35 saves)
 *   0x46 FULLCAL_START  -> begin guided full-travel calibration (typing suppressed)
 *   0x47 FULLCAL_FINISH -> apply calibrated ranges + save; resp[2]=number of keys calibrated
 *   0x48 GET_FULLCAL   -> [2]=active, [3]=done count, [4..13]=10-byte done bitmask (scan indices)
 *   0x4A GET_ADV2 -> req[1]=first scan idx, req[2]=count (<=3) -> count x 16 bytes
 *                    {dks_thr[4], dks_key[4][mods,usage], tap2[mods,usage], tap3[mods,usage]}
 *   0x4B SET_ADV2 -> req[1]=first, req[2]=count (<=3), req[3]=pad, req[4..]=count x 16 bytes (RAM only; 0x35 saves)
 *   0x4C GET_COMBO -> req[1]=first, req[2]=count (<=7) -> count x 8 bytes {keys[4], action[3], window10ms}
 *   0x4D SET_COMBO -> req[1]=first, req[2]=count (<=7), req[3]=pad, req[4..]=count x 8 bytes (RAM only; 0x35 saves)
 *   0x4E GET_KEY_CURVE -> req[1]=first scan idx, req[2]=count (<=20) -> count x preset id
 *   0x4F SET_KEY_CURVE -> req[1]=first, req[2]=count (<=20), req[3]=pad, req[4..]=count x preset id (0..3; RAM only; 0x35 saves)
 *   0x50 LIVE_SET -> req[1]=first matrix idx, req[2]=count (<=20), req[3..]=count x RGB; RAM live frame (~1 s timeout)
 *   0x51 GET_AXES -> 4 x 10-byte virtual axis configs at resp[2..41]
 *   0x52 SET_AXIS -> req[1]=index (0..3), req[2..11]=10-byte axis config (RAM only; 0x53 saves)
 *   0x53 SAVE_AXES -> write virtual axis blob (J75A v1 at 0x08033000); status 3 on flash error
 *   0x54 GET_ADV -> req[1]=first scan idx, req[2]=count (<=8) -> count x 7 bytes {type,partner,mode,hold[3],time10ms}
 *   0x55 SET_ADV -> req[1]=first, req[2]=count (<=8), req[3]=pad, req[4..]=count x 7 bytes (RAM only; 0x35 saves)
 *   0x5C GET_PROFILE -> req[1]=slot -> [2]=active, [3]=valid, [4..19]=name (16 bytes, zero-padded)
 *   0x5D PROFILE_SWITCH -> req[1]=slot -> [2]=new active slot (status 4 bad slot, 5 empty/invalid, 6 flash error)
 *   0x5E PROFILE_STORE -> req[1]=slot -> snapshot current RAM settings into slot ([2]=slot; 6 flash error)
 *   0x5F PROFILE_RENAME -> req[1]=slot, req[2..17]=name16 -> [2]=slot
 *   0x60 INJECT_KBD -> req[1]=mods, req[2..17]=16-byte usage bitmap (injected keys merged with physical)
 *   0x61 INJECT_CONSUMER -> req[1..2]=consumer usage LE, req[3..4]=system usage LE
 *   0x62 INJECT_MOUSE -> req[1]=buttons bitmask, req[2]=dx int8, req[3]=dy int8, req[4]=wheel int8
 *   0x6A INJECT_GAMEPAD -> req[1..4]=X,Y,Z,Rz int8; sends gamepad report id 6 on EP4
 *        (used for latency/polling verification via the non-exclusive gamepad HID collection)
 *   0x63 PROFILE_CLEAR -> req[1]=slot (non-active) -> invalidate slot blob ([2]=slot; status 4 bad/active slot)
 *   0x64 WRITE_FLASH_PAGE -> [addr u32 LE, offset u16 LE, len u8, data len<=56]; chunks fill a 256-byte
 *        page (offset 0 starts, sequential), last chunk erases+writes+verifies the page; only data
 *        flash 0x08028000..0x080330FF allowed (settings/profile slots/macros/meta/axes); status 3 flash error, 4 bad args
 *   0x65 OTA_BEGIN -> [size u32 LE, crc32 u32 LE] -> [2..5]=max stage size u32, [6]=max chunk (56);
 *        starts staged raw-code upload session; status 4 bad size, 0 ok
 *   0x66 OTA_DATA -> [offset u32 LE, len u8 (1..56), data]; sequential offset == received;
 *        writes 256-byte staging pages; response [2..5]=current received offset; status 3 flash/verify error, 4 bad args/order
 *   0x67 OTA_FINISH -> validates staged image CRC32 from flash, sets trial flag, acknowledges
 *        ([2..5]=page count), then RAM apply rewrites app flash, verifies every page, clears
 *        trial flag and resets; failure before apply returns status 3/4/5 and old firmware keeps
 *        running; failure during apply resets into native Upgrader (trial flag stays set)
 *   0x68 GET_USB_POLL -> [2]=mode (0..5: 8k/4k/2k/1k/500/250 Hz), [3]=HS bInterval,
 *        [4]=FS bInterval, [5..6]=nominal HS rate Hz u16 LE
 *   0x69 SET_USB_POLL -> req[1]=mode (0..5); saves active profile settings, replies [2]=mode,
 *        then resets when the active descriptor mode differs so USB re-enumerates with new
 *        EP3/EP4 bInterval; status 4 bad mode, 3 flash save error
 *   0x35 SAVE_SETTINGS -> write RAM settings to active profile slot
 *   0x36 RESET_SETTINGS -> stock defaults + save
 *   0x37 RECALIBRATE -> restart resting baseline calibration
 *   0xFD REBOOT     -> reset without setting boot flag
 *   0xFE ENTER_BOOT -> set boot flag and reset -> native Upgrader
 */
#include <string.h>
#include "ch32v30x.h"
#include "ch32v30x_usbhs_device.h"
#include "debug.h"
#include "hid.h"
#include "bootflag.h"
#include "proto.h"
#include "api/api_irq.h"
#include "board.h"
#include "sensor.h"
#include "keys.h"
#include "settings.h"
#include "leds.h"
#include "lighting.h"
#include "api/api_time.h"
#include "api/api_system.h"
#include "api/api_flash.h"
#include "api/api_usb.h"
#include "macros.h"
#include "profiles.h"
#include "axes.h"
#include "ota.h"

#define PROTO_REPORT_SIZE   64u
#define PROTO_PING_LEN      56u
#define PROTO_FLASH_PAGE    256u
#define PROTO_FLASH_MAX_DATA 56u

static uint8_t  proto_flash_page[ PROTO_FLASH_PAGE ] __attribute__((aligned(4)));
static uint32_t proto_flash_addr;
static uint16_t proto_flash_len;             /* bytes buffered in current page */

static void send_resp( const uint8_t *resp )
{
    int i;
    for( i = 0; i < 100; i++ )
    {
        if( hid_send( resp, PROTO_REPORT_SIZE ) == 0 )
        {
            return;
        }
        api_time_delay_us( 50 );
    }
}

void proto_poll( void )
{
    uint8_t req[ PROTO_REPORT_SIZE ];
    uint8_t resp[ PROTO_REPORT_SIZE ];
    uint16_t len;
    uint8_t cmd;
    uint32_t mstatus;

    mstatus = irq_save( );
    len = hid_rx_len;
    if( len > PROTO_REPORT_SIZE ) len = PROTO_REPORT_SIZE;
    memcpy( req, hid_rx_dma, PROTO_REPORT_SIZE );
    if( len < PROTO_REPORT_SIZE )
    {
        memset( req + len, 0, PROTO_REPORT_SIZE - len );
    }
    hid_rx_flag = 0;
    irq_restore( mstatus );

    memset( resp, 0, sizeof( resp ) );
    cmd = req[ 0 ];
    resp[ 0 ] = (uint8_t)( cmd | 0x80 );
    resp[ 1 ] = 0;

    switch( cmd )
    {
        case 0x01:                                  /* GET_INFO */
        {
            const char *s = BOARD_PROTO_INFO_PREFIX __DATE__ " " __TIME__ " bf=";
            int k = 0;
            while( s[ k ] && k < (int)( PROTO_REPORT_SIZE - 4u ) )
            {
                resp[ 2 + k ] = (uint8_t)s[ k ];
                k++;
            }
            resp[ 2 + k ] = (uint8_t)( '0' + ( bootflag_get( ) & 1 ) );
            break;
        }
        case 0x02:                                  /* PING / echo */
        {
            memcpy( resp + 2, req + 2, PROTO_PING_LEN );
            break;
        }
        case 0x10:                                  /* READ_FLASH */
        {
            uint32_t addr = (uint32_t)req[ 1 ] | ( (uint32_t)req[ 2 ] << 8 ) |
                            ( (uint32_t)req[ 3 ] << 16 ) | ( (uint32_t)req[ 4 ] << 24 );
            uint8_t n = req[ 5 ];
            uint8_t i;
            if( n > BOARD_PROTO_READ_MAX ) n = (uint8_t)BOARD_PROTO_READ_MAX;
            if( ( addr >= BOARD_FLASH_BASE && addr + n <= BOARD_FLASH_BASE + BOARD_FLASH_SIZE ) ||
                ( addr >= BOARD_RAM_BASE && addr + n <= BOARD_RAM_BASE + BOARD_RAM_SIZE ) )
            {
                for( i = 0; i < n; i++ )
                {
                    resp[ 2 + i ] = *(volatile uint8_t *)( addr + i );
                }
            }
            else
            {
                resp[ 1 ] = 2;
            }
            break;
        }
        case 0x20:                                  /* GET_SENSOR: filtered values */
        case 0x21:                                  /* GET_RAW: latest raw samples */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( count > BOARD_PROTO_SENSOR_MAX ) count = (uint8_t)BOARD_PROTO_SENSOR_MAX;
            if( first >= SENSOR_KEYS )
            {
                resp[ 1 ] = 2;
                break;
            }
            if( (unsigned)first + count > SENSOR_KEYS ) count = (uint8_t)( SENSOR_KEYS - first );
            for( i = 0; i < count; i++ )
            {
                uint16_t v = ( cmd == 0x20 ) ? sensor_val[ first + i ] : sensor_raw[ first + i ];
                resp[ 2 + 2 * i ] = (uint8_t)( v & 0xFF );
                resp[ 3 + 2 * i ] = (uint8_t)( v >> 8 );
            }
            break;
        }
        case 0x23:                                  /* GET_KEYDEPTH: per-key depth (0..1600) */
        case 0x24:                                  /* GET_KEYBASE: per-key boot baseline ADC value */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( count > BOARD_PROTO_SENSOR_MAX ) count = (uint8_t)BOARD_PROTO_SENSOR_MAX;
            if( first >= SENSOR_KEYS )
            {
                resp[ 1 ] = 2;
                break;
            }
            if( (unsigned)first + count > SENSOR_KEYS ) count = (uint8_t)( SENSOR_KEYS - first );
            for( i = 0; i < count; i++ )
            {
                uint16_t v = ( cmd == 0x23 ) ? keys_get_depth( first + i ) : keys_get_base( first + i );
                resp[ 2 + 2 * i ] = (uint8_t)( v & 0xFF );
                resp[ 3 + 2 * i ] = (uint8_t)( v >> 8 );
            }
            break;
        }
        case 0x22:                                  /* GET_SENSOR_DBG */
        {
            uint32_t d[ 12 ];
            uint8_t i;
            sensor_debug( d );
            for( i = 0; i < 12; i++ )
            {
                resp[ 2 + 4 * i ] = (uint8_t)( d[ i ] & 0xFF );
                resp[ 3 + 4 * i ] = (uint8_t)( ( d[ i ] >> 8 ) & 0xFF );
                resp[ 4 + 4 * i ] = (uint8_t)( ( d[ i ] >> 16 ) & 0xFF );
                resp[ 5 + 4 * i ] = (uint8_t)( ( d[ i ] >> 24 ) & 0xFF );
            }
            break;
        }
        case 0x30:                                  /* GET_KEYCFG: first, count -> count x {act,rel,range} u16 */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( count > 10u ) count = 10u;
            if( first >= SETTINGS_KEYS || (unsigned)first + count > SETTINGS_KEYS )
            {
                resp[ 1 ] = 2;
                break;
            }
            for( i = 0; i < count; i++ )
            {
                uint16_t a = settings_act[ first + i ];
                uint16_t r = settings_rel[ first + i ];
                uint16_t g = settings_range[ first + i ];
                uint8_t *p = &resp[ 2 + 6u * i ];
                p[ 0 ] = (uint8_t)a; p[ 1 ] = (uint8_t)( a >> 8 );
                p[ 2 ] = (uint8_t)r; p[ 3 ] = (uint8_t)( r >> 8 );
                p[ 4 ] = (uint8_t)g; p[ 5 ] = (uint8_t)( g >> 8 );
            }
            break;
        }
        case 0x31:                                  /* SET_KEYCFG: first, count, count x {act,rel,range} */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( count > 9u || first >= SETTINGS_KEYS || (unsigned)first + count > SETTINGS_KEYS )
            {
                resp[ 1 ] = 2;
                break;
            }
            for( i = 0; i < count; i++ )
            {
                const uint8_t *p = &req[ 4 + 6u * i ];
                uint16_t a = (uint16_t)( p[ 0 ] | ( p[ 1 ] << 8 ) );
                uint16_t r = (uint16_t)( p[ 2 ] | ( p[ 3 ] << 8 ) );
                uint16_t g = (uint16_t)( p[ 4 ] | ( p[ 5 ] << 8 ) );
                if( g < 200u ) g = 200u;
                if( r > a ) r = a;
                settings_act[ first + i ] = a;
                settings_rel[ first + i ] = r;
                settings_range[ first + i ] = g;
            }
            break;
        }
        case 0x32:                                  /* GET_KEYMAP: layer, first, count -> count x 3 bytes */
        {
            uint8_t layer = req[ 1 ];
            uint8_t first = req[ 2 ];
            uint8_t count = req[ 3 ];
            uint8_t i;
            if( count > 20u ) count = 20u;
            if( layer >= SETTINGS_LAYERS || first >= SETTINGS_KEYS || (unsigned)first + count > SETTINGS_KEYS )
            {
                resp[ 1 ] = 2;
                break;
            }
            for( i = 0; i < count; i++ )
            {
                const uint8_t *a = settings_keymap[ layer ][ first + i ];
                resp[ 2 + 3u * i ] = a[ 0 ];
                resp[ 3 + 3u * i ] = a[ 1 ];
                resp[ 4 + 3u * i ] = a[ 2 ];
            }
            break;
        }
        case 0x33:                                  /* SET_KEYMAP: layer, first, count, count x 3 bytes */
        {
            uint8_t layer = req[ 1 ];
            uint8_t first = req[ 2 ];
            uint8_t count = req[ 3 ];
            uint8_t i;
            if( count > 20u || layer >= SETTINGS_LAYERS || first >= SETTINGS_KEYS ||
                (unsigned)first + count > SETTINGS_KEYS )
            {
                resp[ 1 ] = 2;
                break;
            }
            for( i = 0; i < count; i++ )
            {
                uint8_t *a = settings_keymap[ layer ][ first + i ];
                a[ 0 ] = req[ 4 + 3u * i ];
                a[ 1 ] = req[ 5 + 3u * i ];
                a[ 2 ] = req[ 6 + 3u * i ];
            }
            break;
        }
        case 0x38:                                  /* GET_KEYSTATE: flags + scan rate info */
        {
            resp[ 2 ] = keys_calibrated( ) ? 1 : 0;
            resp[ 3 ] = settings_loaded_ok( ) ? 1 : 0;
            resp[ 4 ] = (uint8_t)( sensor_scans & 0xFF );
            resp[ 5 ] = (uint8_t)( ( sensor_scans >> 8 ) & 0xFF );
            resp[ 6 ] = (uint8_t)( ( sensor_scans >> 16 ) & 0xFF );
            resp[ 7 ] = (uint8_t)( ( sensor_scans >> 24 ) & 0xFF );
            resp[ 8 ] = settings_sensor_mode;
            resp[ 9 ] = (uint8_t)hid_kbd_leds;
            break;
        }
        case 0x3B:                                  /* GET_LEDSTATS: frames u32, i2c errors u32 */
        {
            uint32_t f = leds_frames_sent( );
            uint32_t e = leds_error_count( );
            resp[ 2 ] = (uint8_t)( f & 0xFF );
            resp[ 3 ] = (uint8_t)( ( f >> 8 ) & 0xFF );
            resp[ 4 ] = (uint8_t)( ( f >> 16 ) & 0xFF );
            resp[ 5 ] = (uint8_t)( ( f >> 24 ) & 0xFF );
            resp[ 6 ] = (uint8_t)( e & 0xFF );
            resp[ 7 ] = (uint8_t)( ( e >> 8 ) & 0xFF );
            resp[ 8 ] = (uint8_t)( ( e >> 16 ) & 0xFF );
            resp[ 9 ] = (uint8_t)( ( e >> 24 ) & 0xFF );
            break;
        }
        case 0x39:                                  /* GET_SENSOR_MODE: 0=precise,1=balanced,2=quiet */
        {
            resp[ 2 ] = settings_sensor_mode;
            break;
        }
        case 0x3A:                                  /* SET_SENSOR_MODE: req[1]=mode (RAM only; 0x35 saves) */
        {
            uint8_t mode = req[ 1 ];
            if( mode > 2u )
            {
                resp[ 1 ] = 2;
                break;
            }
            settings_sensor_mode = mode;
            keys_reset_state( );
            break;
        }
        case 0x40:                                  /* GET_LIGHTING */
        {
            resp[ 2 ] = settings_light_effect;
            resp[ 3 ] = settings_light_brightness;
            resp[ 4 ] = settings_light_speed;
            resp[ 5 ] = settings_light_c1[ 0 ];
            resp[ 6 ] = settings_light_c1[ 1 ];
            resp[ 7 ] = settings_light_c1[ 2 ];
            resp[ 8 ] = settings_light_c2[ 0 ];
            resp[ 9 ] = settings_light_c2[ 1 ];
            resp[ 10 ] = settings_light_c2[ 2 ];
            resp[ 11 ] = (uint8_t)SETTINGS_LIGHT_EFFECTS;
            resp[ 12 ] = settings_light_flags;
            break;
        }
        case 0x41:                                  /* SET_LIGHTING (RAM; deferred save by lighting_tick) */
        {
            if( req[ 1 ] >= (uint8_t)SETTINGS_LIGHT_EFFECTS ) { resp[ 1 ] = 4; break; }
            if( req[ 2 ] > 100u || req[ 3 ] > 100u ) { resp[ 1 ] = 4; break; }
            settings_light_effect = req[ 1 ];
            settings_light_brightness = req[ 2 ];
            settings_light_speed = req[ 3 ];
            settings_light_c1[ 0 ] = req[ 4 ];
            settings_light_c1[ 1 ] = req[ 5 ];
            settings_light_c1[ 2 ] = req[ 6 ];
            settings_light_c2[ 0 ] = req[ 7 ];
            settings_light_c2[ 1 ] = req[ 8 ];
            settings_light_c2[ 2 ] = req[ 9 ];
            lighting_notify_changed( );
            break;
        }
        case 0x42:                                  /* GET_LIGHT_PERKEY: [first,count] -> count x RGB */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count > 20u ) count = 20u;
            if( (uint16_t)first + count > SETTINGS_KEYS ) count = (uint8_t)( SETTINGS_KEYS - first );
            for( i = 0; i < count; i++ )
            {
                resp[ 2 + 3u * i ] = settings_light_perkey[ first + i ][ 0 ];
                resp[ 3 + 3u * i ] = settings_light_perkey[ first + i ][ 1 ];
                resp[ 4 + 3u * i ] = settings_light_perkey[ first + i ][ 2 ];
            }
            break;
        }
        case 0x43:                                  /* SET_LIGHT_PERKEY: [first,count,pad, count x RGB] */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count > 20u ) { resp[ 1 ] = 4; break; }
            if( (uint16_t)first + count > SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            for( i = 0; i < count; i++ )
            {
                settings_light_perkey[ first + i ][ 0 ] = req[ 4 + 3u * i ];
                settings_light_perkey[ first + i ][ 1 ] = req[ 5 + 3u * i ];
                settings_light_perkey[ first + i ][ 2 ] = req[ 6 + 3u * i ];
            }
            lighting_notify_changed( );
            break;
        }
        case 0x44:                                  /* GET_TRIGGER: [first,count] -> count x 5 bytes */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count > 12u ) count = 12u;
            if( (uint16_t)first + count > SETTINGS_KEYS ) count = (uint8_t)( SETTINGS_KEYS - first );
            for( i = 0; i < count; i++ )
            {
                uint8_t k = (uint8_t)( first + i );
                resp[ 2 + 5u * i ] = settings_key_mode[ k ];
                resp[ 3 + 5u * i ] = settings_rt_down[ k ];
                resp[ 4 + 5u * i ] = settings_rt_up[ k ];
                resp[ 5 + 5u * i ] = settings_dz_top[ k ];
                resp[ 6 + 5u * i ] = settings_dz_bottom[ k ];
            }
            break;
        }
        case 0x45:                                  /* SET_TRIGGER: [first,count,pad, count x 5 bytes] */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count < 1u || count > 12u ) { resp[ 1 ] = 4; break; }
            if( (uint16_t)first + count > SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            for( i = 0; i < count; i++ )
            {
                uint8_t mode = req[ 4 + 5u * i ];
                uint8_t rtd = req[ 5 + 5u * i ];
                uint8_t rtu = req[ 6 + 5u * i ];
                if( mode > 2u || rtd < 1u || rtu < 1u ) { resp[ 1 ] = 4; break; }
            }
            if( resp[ 1 ] != 0 ) break;
            for( i = 0; i < count; i++ )
            {
                uint8_t k = (uint8_t)( first + i );
                settings_key_mode[ k ] = req[ 4 + 5u * i ];
                settings_rt_down[ k ] = req[ 5 + 5u * i ];
                settings_rt_up[ k ] = req[ 6 + 5u * i ];
                settings_dz_top[ k ] = req[ 7 + 5u * i ];
                settings_dz_bottom[ k ] = req[ 8 + 5u * i ];
            }
            break;
        }
        case 0x46:                                  /* FULLCAL_START */
        {
            keys_full_cal_start( );
            break;
        }
        case 0x47:                                  /* FULLCAL_FINISH: apply + save */
        {
            int n = keys_full_cal_finish( );
            if( settings_save( ) != 0 )
            {
                resp[ 1 ] = 3;
            }
            else
            {
                resp[ 2 ] = (uint8_t)n;
            }
            break;
        }
        case 0x48:                                  /* GET_FULLCAL */
        {
            uint8_t mask[ 10 ];
            keys_full_cal_mask( mask );
            resp[ 2 ] = (uint8_t)( keys_full_cal_active( ) ? 1 : 0 );
            resp[ 3 ] = (uint8_t)keys_full_cal_count( );
            memcpy( resp + 4, mask, 10 );
            break;
        }
        case 0x49:                                  /* SET_LIGHT_FLAGS: indicator/profile-flash bits */
        {
            if( ( req[ 1 ] & (uint8_t)~SETTINGS_LIGHT_FLAG_MASK ) != 0u ) { resp[ 1 ] = 4; break; }
            settings_light_flags = req[ 1 ];
            lighting_notify_changed( );
            break;
        }
        case 0x4A:                                  /* GET_ADV2: extended per-key advanced config */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i, s;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count > 3u ) count = 3u;
            if( (uint16_t)first + count > SETTINGS_KEYS ) count = (uint8_t)( SETTINGS_KEYS - first );
            for( i = 0; i < count; i++ )
            {
                uint8_t k = (uint8_t)( first + i );
                uint8_t *p = resp + 2 + 16u * i;
                for( s = 0; s < SETTINGS_DKS_STAGES; s++ )
                {
                    p[ s ] = settings_adv_dks_thr[ k ][ s ];
                    p[ 4u + 2u * s ] = settings_adv_dks_key[ k ][ s ][ 0 ];
                    p[ 5u + 2u * s ] = settings_adv_dks_key[ k ][ s ][ 1 ];
                }
                p[ 12 ] = settings_adv_tap2[ k ][ 0 ];
                p[ 13 ] = settings_adv_tap2[ k ][ 1 ];
                p[ 14 ] = settings_adv_tap3[ k ][ 0 ];
                p[ 15 ] = settings_adv_tap3[ k ][ 1 ];
            }
            break;
        }
        case 0x4B:                                  /* SET_ADV2: extended per-key advanced config */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i, s;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count < 1u || count > 3u ) { resp[ 1 ] = 4; break; }
            if( (uint16_t)first + count > SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            for( i = 0; i < count; i++ )
            {
                const uint8_t *p = req + 4 + 16u * i;
                for( s = 0; s < SETTINGS_DKS_STAGES; s++ )
                {
                    if( p[ s ] > SETTINGS_DKS_THR_MAX ) { resp[ 1 ] = 4; break; }
                }
                if( resp[ 1 ] != 0 ) break;
            }
            if( resp[ 1 ] != 0 ) break;
            for( i = 0; i < count; i++ )
            {
                uint8_t k = (uint8_t)( first + i );
                const uint8_t *p = req + 4 + 16u * i;
                for( s = 0; s < SETTINGS_DKS_STAGES; s++ )
                {
                    settings_adv_dks_thr[ k ][ s ] = p[ s ];
                    settings_adv_dks_key[ k ][ s ][ 0 ] = p[ 4u + 2u * s ];
                    settings_adv_dks_key[ k ][ s ][ 1 ] = p[ 5u + 2u * s ];
                }
                settings_adv_tap2[ k ][ 0 ] = p[ 12 ];
                settings_adv_tap2[ k ][ 1 ] = p[ 13 ];
                settings_adv_tap3[ k ][ 0 ] = p[ 14 ];
                settings_adv_tap3[ k ][ 1 ] = p[ 15 ];
            }
            break;
        }
        case 0x4C:                                  /* GET_COMBO: chord table chunk */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_COMBOS ) { resp[ 1 ] = 4; break; }
            if( count > 7u ) count = 7u;
            if( (uint16_t)first + count > SETTINGS_COMBOS ) count = (uint8_t)( SETTINGS_COMBOS - first );
            for( i = 0; i < count; i++ )
            {
                memcpy( resp + 2 + 8u * i, &settings_combos[ first + i ], 8u );
            }
            break;
        }
        case 0x4D:                                  /* SET_COMBO: chord table chunk */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i, s;
            if( first >= (uint8_t)SETTINGS_COMBOS ) { resp[ 1 ] = 4; break; }
            if( count < 1u || count > 7u ) { resp[ 1 ] = 4; break; }
            if( (uint16_t)first + count > SETTINGS_COMBOS ) { resp[ 1 ] = 4; break; }
            for( i = 0; i < count; i++ )
            {
                const uint8_t *p = req + 4 + 8u * i;
                for( s = 0; s < SETTINGS_COMBO_KEYS; s++ )
                {
                    if( p[ s ] >= (uint8_t)SETTINGS_KEYS && p[ s ] != 0xFFu ) { resp[ 1 ] = 4; break; }
                }
                if( p[ 7 ] > SETTINGS_COMBO_WINDOW_MAX ) { resp[ 1 ] = 4; break; }
                if( resp[ 1 ] != 0 ) break;
            }
            if( resp[ 1 ] != 0 ) break;
            for( i = 0; i < count; i++ )
            {
                memcpy( &settings_combos[ first + i ], req + 4 + 8u * i, 8u );
            }
            break;
        }
        case 0x4E:                                  /* GET_KEY_CURVE: [first,count] -> count x preset id */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count > 20u ) count = 20u;
            if( (uint16_t)first + count > SETTINGS_KEYS ) count = (uint8_t)( SETTINGS_KEYS - first );
            for( i = 0; i < count; i++ )
            {
                resp[ 2 + i ] = settings_key_curve[ first + i ];
            }
            break;
        }
        case 0x4F:                                  /* SET_KEY_CURVE: [first,count,pad, count x preset id] */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count < 1u || count > 20u ) { resp[ 1 ] = 4; break; }
            if( (uint16_t)first + count > SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            for( i = 0; i < count; i++ )
            {
                if( req[ 4 + i ] >= SETTINGS_CURVE_COUNT ) { resp[ 1 ] = 4; break; }
            }
            if( resp[ 1 ] != 0 ) break;
            for( i = 0; i < count; i++ )
            {
                settings_key_curve[ first + i ] = req[ 4 + i ];
            }
            break;
        }
        case 0x51:                                  /* GET_AXES: all virtual axis configs */
        {
            uint8_t i;
            axis_cfg_t c;
            for( i = 0; i < (uint8_t)AXES_COUNT; i++ )
            {
                if( axes_get_config( i, &c ) != 0 ) { resp[ 1 ] = 4; break; }
                memcpy( resp + 2 + sizeof( axis_cfg_t ) * i, &c, sizeof( axis_cfg_t ) );
            }
            break;
        }
        case 0x52:                                  /* SET_AXIS: [index, 10-byte config] RAM only */
        {
            axis_cfg_t c;
            uint8_t index = req[ 1 ];
            if( index >= (uint8_t)AXES_COUNT ) { resp[ 1 ] = 4; break; }
            memcpy( &c, req + 2, sizeof( axis_cfg_t ) );
            if( axes_set_config( index, &c ) != 0 ) resp[ 1 ] = 4;
            break;
        }
        case 0x53:                                  /* SAVE_AXES: write J75A blob to flash */
        {
            if( axes_save( ) != 0 ) resp[ 1 ] = 3;
            break;
        }
        case 0x50:                                  /* LIVE_SET: host live colours chunk */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            if( first >= (uint8_t)SETTINGS_KEYS || count == 0 || count > 20u ||
                (uint16_t)first + count > SETTINGS_KEYS )
            {
                resp[ 1 ] = 4;
                break;
            }
            lighting_live_set( first, count, req + 3 );
            break;
        }
        case 0x54:                                  /* GET_ADV */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count > 8u ) count = 8u;
            if( (uint16_t)first + count > SETTINGS_KEYS ) count = (uint8_t)( SETTINGS_KEYS - first );
            for( i = 0; i < count; i++ )
            {
                uint8_t k = (uint8_t)( first + i );
                uint8_t *p = resp + 2 + 7u * i;
                p[ 0 ] = settings_adv_type[ k ];
                p[ 1 ] = settings_adv_partner[ k ];
                p[ 2 ] = settings_adv_mode[ k ];
                p[ 3 ] = settings_adv_hold[ k ][ 0 ];
                p[ 4 ] = settings_adv_hold[ k ][ 1 ];
                p[ 5 ] = settings_adv_hold[ k ][ 2 ];
                p[ 6 ] = settings_adv_time[ k ];
            }
            break;
        }
        case 0x55:                                  /* SET_ADV */
        {
            uint8_t first = req[ 1 ];
            uint8_t count = req[ 2 ];
            uint8_t i;
            if( first >= (uint8_t)SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            if( count < 1u || count > 8u ) { resp[ 1 ] = 4; break; }
            if( (uint16_t)first + count > SETTINGS_KEYS ) { resp[ 1 ] = 4; break; }
            for( i = 0; i < count; i++ )
            {
                const uint8_t *p = req + 4 + 7u * i;
                if( p[ 0 ] >= SETTINGS_ADV_COUNT || p[ 2 ] > 2u || p[ 6 ] == 0u ) { resp[ 1 ] = 4; break; }
                if( p[ 1 ] >= (uint8_t)SETTINGS_KEYS && p[ 1 ] != 0xFFu ) { resp[ 1 ] = 4; break; }
                if( p[ 1 ] == first + i ) { resp[ 1 ] = 4; break; }
            }
            if( resp[ 1 ] != 0 ) break;
            for( i = 0; i < count; i++ )
            {
                uint8_t k = (uint8_t)( first + i );
                const uint8_t *p = req + 4 + 7u * i;
                settings_adv_type[ k ] = p[ 0 ];
                settings_adv_partner[ k ] = p[ 1 ];
                settings_adv_mode[ k ] = p[ 2 ];
                settings_adv_hold[ k ][ 0 ] = p[ 3 ];
                settings_adv_hold[ k ][ 1 ] = p[ 4 ];
                settings_adv_hold[ k ][ 2 ] = p[ 5 ];
                settings_adv_time[ k ] = p[ 6 ];
            }
            break;
        }
        case 0x56:                                  /* MACRO_GET_CHUNK: [slot, off_lo, off_hi, len] -> raw macro_def bytes */
        {
            uint8_t slot = req[ 1 ];
            uint16_t off = (uint16_t)( req[ 2 ] | ( (uint16_t)req[ 3 ] << 8 ) );
            uint8_t len = req[ 4 ];
            const uint8_t *raw;
            if( slot >= MACROS_SLOTS || len == 0u || len > 60u || off > (uint16_t)MACRO_DEF_SIZE ||
                (uint32_t)off + len > (uint32_t)MACRO_DEF_SIZE )
            {
                resp[ 1 ] = 4;
                break;
            }
            raw = macros_slot_raw( slot );
            memcpy( resp + 2, raw + off, len );
            break;
        }
        case 0x57:                                  /* MACRO_SET_CHUNK: [slot, off_lo, off_hi, len, data...] (RAM only, max 59) */
        {
            uint8_t slot = req[ 1 ];
            uint16_t off = (uint16_t)( req[ 2 ] | ( (uint16_t)req[ 3 ] << 8 ) );
            uint8_t len = req[ 4 ];
            if( slot >= MACROS_SLOTS || len == 0u || len > 59u || off > (uint16_t)MACRO_DEF_SIZE ||
                (uint32_t)off + len > (uint32_t)MACRO_DEF_SIZE ||
                macros_chunk_write( slot, off, req + 5, len ) != 0 )
            {
                resp[ 1 ] = 4;
            }
            break;
        }
        case 0x58:                                  /* MACRO_SAVE: validate all slots + write blob to flash */
        {
            if( macros_validate_all( ) != 0 ) resp[ 1 ] = 4;
            else if( macros_save( ) != 0 ) resp[ 1 ] = 3;
            break;
        }
        case 0x59:                                  /* MACRO_PLAY_ONCE: [slot] preview/test */
        {
            uint8_t slot = req[ 1 ];
            if( slot >= MACROS_SLOTS || macros_slot_raw( slot )[ 0 ] == 0u ) resp[ 1 ] = 4;
            else macros_once( slot );
            break;
        }
        case 0x5A:                                  /* MACRO_STOP: stop all macro playback */
        {
            macros_stop_all( );
            break;
        }
        case 0x5B:                                  /* MACRO_CAPS: capabilities */
        {
            resp[ 2 ] = (uint8_t)MACROS_SLOTS;
            resp[ 3 ] = (uint8_t)MACROS_MAX_STEPS;
            resp[ 4 ] = (uint8_t)( MACRO_DEF_SIZE & 0xFF );
            resp[ 5 ] = (uint8_t)( ( MACRO_DEF_SIZE >> 8 ) & 0xFF );
            resp[ 6 ] = (uint8_t)MACROS_NAME_LEN;
            break;
        }
        case 0x5C:                                  /* GET_PROFILE: slot info */
        {
            uint8_t slot = req[ 1 ];
            uint8_t act = 0, valid = 0;
            if( slot >= (uint8_t)PROFILES_COUNT || profiles_info( slot, &act, &valid, resp + 4 ) != 0 )
            {
                resp[ 1 ] = 4;
                break;
            }
            resp[ 2 ] = act;
            resp[ 3 ] = valid;
            break;
        }
        case 0x5D:                                  /* PROFILE_SWITCH: load slot + make active */
        {
            uint8_t slot = req[ 1 ];
            int rc;
            if( slot >= (uint8_t)PROFILES_COUNT ) { resp[ 1 ] = 4; break; }
            rc = profiles_switch( slot );
            if( rc == -1 ) resp[ 1 ] = 4;
            else if( rc == -2 ) resp[ 1 ] = 5;
            else if( rc != 0 ) resp[ 1 ] = 6;
            else resp[ 2 ] = profiles_active_slot( );
            break;
        }
        case 0x5E:                                  /* PROFILE_STORE: snapshot RAM settings into slot */
        {
            uint8_t slot = req[ 1 ];
            if( slot >= (uint8_t)PROFILES_COUNT ) { resp[ 1 ] = 4; break; }
            if( profiles_store( slot ) != 0 ) resp[ 1 ] = 6;
            else resp[ 2 ] = slot;
            break;
        }
        case 0x5F:                                  /* PROFILE_RENAME: set slot name (16 bytes) */
        {
            uint8_t slot = req[ 1 ];
            if( slot >= (uint8_t)PROFILES_COUNT ) { resp[ 1 ] = 4; break; }
            if( profiles_rename( slot, req + 2 ) != 0 ) resp[ 1 ] = 6;
            else resp[ 2 ] = slot;
            break;
        }
        case 0x63:                                  /* PROFILE_CLEAR: invalidate non-active slot */
        {
            uint8_t slot = req[ 1 ];
            if( slot >= (uint8_t)PROFILES_COUNT || slot == profiles_active_slot( ) ) { resp[ 1 ] = 4; break; }
            if( profiles_clear( slot ) != 0 ) resp[ 1 ] = 6;
            else resp[ 2 ] = slot;
            break;
        }
        case 0x64:                                  /* WRITE_FLASH_PAGE: chunked backup restore page write */
        {
            uint32_t addr = (uint32_t)req[ 1 ] | ( (uint32_t)req[ 2 ] << 8 ) |
                            ( (uint32_t)req[ 3 ] << 16 ) | ( (uint32_t)req[ 4 ] << 24 );
            uint16_t off = (uint16_t)req[ 5 ] | ( (uint16_t)req[ 6 ] << 8 );
            uint8_t len = req[ 7 ];
            if( len < 1u || len > PROTO_FLASH_MAX_DATA || off >= PROTO_FLASH_PAGE ||
                (uint32_t)off + len > PROTO_FLASH_PAGE ||
                ( addr & ( PROTO_FLASH_PAGE - 1u ) ) != 0u ||
                addr < BOARD_SETTINGS_FLASH_ADDR || addr > BOARD_AXES_FLASH_ADDR )
            {
                resp[ 1 ] = 4;
                break;
            }
            if( off == 0u )
            {
                memset( proto_flash_page, 0xFF, sizeof( proto_flash_page ) );
                proto_flash_addr = addr;
                proto_flash_len = 0;
            }
            else if( addr != proto_flash_addr || off != proto_flash_len )
            {
                resp[ 1 ] = 4;
                break;
            }
            memcpy( proto_flash_page + off, req + 8, len );
            proto_flash_len = (uint16_t)( off + len );
            if( proto_flash_len == PROTO_FLASH_PAGE )
            {
                if( api_flash_write( proto_flash_addr, proto_flash_page, PROTO_FLASH_PAGE ) != 0 ||
                    memcmp( (const void *)proto_flash_addr, proto_flash_page, PROTO_FLASH_PAGE ) != 0 )
                {
                    resp[ 1 ] = 3;
                }
                proto_flash_len = 0;
            }
            break;
        }
        case 0x65:                                  /* OTA_BEGIN: start staged raw-code upload */
        {
            uint32_t size = (uint32_t)req[ 1 ] | ( (uint32_t)req[ 2 ] << 8 ) |
                            ( (uint32_t)req[ 3 ] << 16 ) | ( (uint32_t)req[ 4 ] << 24 );
            uint32_t crc = (uint32_t)req[ 5 ] | ( (uint32_t)req[ 6 ] << 8 ) |
                           ( (uint32_t)req[ 7 ] << 16 ) | ( (uint32_t)req[ 8 ] << 24 );
            uint32_t max_size = 0;
            uint8_t max_chunk = 0;
            int st = ota_begin( size, crc, &max_size, &max_chunk );
            resp[ 1 ] = (uint8_t)st;
            if( st == 0 )
            {
                resp[ 2 ] = (uint8_t)max_size;
                resp[ 3 ] = (uint8_t)( max_size >> 8 );
                resp[ 4 ] = (uint8_t)( max_size >> 16 );
                resp[ 5 ] = (uint8_t)( max_size >> 24 );
                resp[ 6 ] = max_chunk;
            }
            break;
        }
        case 0x66:                                  /* OTA_DATA: sequential staged image chunk */
        {
            uint32_t offset = (uint32_t)req[ 1 ] | ( (uint32_t)req[ 2 ] << 8 ) |
                              ( (uint32_t)req[ 3 ] << 16 ) | ( (uint32_t)req[ 4 ] << 24 );
            uint8_t len = req[ 5 ];
            uint32_t received = 0;
            int st = ota_data( offset, req + 6, len, &received );
            resp[ 1 ] = (uint8_t)st;
            resp[ 2 ] = (uint8_t)received;
            resp[ 3 ] = (uint8_t)( received >> 8 );
            resp[ 4 ] = (uint8_t)( received >> 16 );
            resp[ 5 ] = (uint8_t)( received >> 24 );
            break;
        }
        case 0x67:                                  /* OTA_FINISH: validate staged image + RAM apply */
        {
            uint32_t pages = 0;
            int st = ota_finish_prepare( &pages );
            if( st != 0 )
            {
                resp[ 1 ] = (uint8_t)st;
                ota_abort( );
                break;
            }
            if( bootflag_write_bit0( 1 ) != 0 || bootflag_get( ) != 1 )
            {
                resp[ 1 ] = 3;
                ota_abort( );
                break;
            }
            resp[ 2 ] = (uint8_t)pages;
            resp[ 3 ] = (uint8_t)( pages >> 8 );
            resp[ 4 ] = (uint8_t)( pages >> 16 );
            resp[ 5 ] = (uint8_t)( pages >> 24 );
            send_resp( resp );
            api_time_delay_ms( 20 );
            irq_disable( );
            ota_apply_ram( pages << 8 );             /* never returns */
            break;
        }
        case 0x68:                                  /* GET_USB_POLL: active polling mode + bIntervals */
        {
            uint8_t mode = api_usb_poll_mode( );
            uint16_t hz = api_usb_poll_hz( mode );
            resp[ 2 ] = mode;
            resp[ 3 ] = api_usb_hs_binterval( );
            resp[ 4 ] = api_usb_fs_binterval( );
            resp[ 5 ] = (uint8_t)( hz & 0xFF );
            resp[ 6 ] = (uint8_t)( hz >> 8 );
            break;
        }
        case 0x69:                                  /* SET_USB_POLL: save mode + reset to re-enumerate */
        {
            uint8_t mode = req[ 1 ];
            if( mode >= 6u )
            {
                resp[ 1 ] = 4;
                break;
            }
            uint8_t old = settings_usb_poll_rate;
            if( mode != old )
            {
                settings_usb_poll_rate = mode;
                if( settings_save( ) != 0 )
                {
                    settings_usb_poll_rate = old;
                    resp[ 1 ] = 3;
                    break;
                }
            }
            resp[ 2 ] = mode;
            if( mode != api_usb_poll_mode( ) )
            {
                /* app is enumerated now, so clear the trial flag before self-reset; otherwise
                 * changing polling mode within the first second would land in Upgrader */
                if( bootflag_write_bit0( 0 ) != 0 )
                {
                    resp[ 1 ] = 3;
                    break;
                }
                send_resp( resp );
                api_time_delay_ms( 20 );
                api_system_reset( );
            }
            break;
        }
        case 0x6A:                                  /* INJECT_GAMEPAD: report id 6 on EP4 */
        {
            uint8_t rep[ 5 ];
            int tries;
            rep[ 0 ] = 6u;
            rep[ 1 ] = req[ 1 ];
            rep[ 2 ] = req[ 2 ];
            rep[ 3 ] = req[ 3 ];
            rep[ 4 ] = req[ 4 ];
            for( tries = 0; tries < 400; tries++ )
            {
                if( hid_ext_send( rep, 5 ) == 0 ) break;
                api_time_delay_us( 50 );
            }
            if( tries >= 400 ) resp[ 1 ] = 3;
            break;
        }
        case 0x60:                                  /* INJECT_KBD: full injected keyboard state */
        {
            keys_inject_kbd( req[ 1 ], req + 2 );
            break;
        }
        case 0x61:                                  /* INJECT_CONSUMER / SYSTEM */
        {
            uint16_t c = (uint16_t)( req[ 1 ] | ( req[ 2 ] << 8 ) );
            uint16_t s = (uint16_t)( req[ 3 ] | ( req[ 4 ] << 8 ) );
            keys_inject_consumer( c, s );
            break;
        }
        case 0x62:                                  /* INJECT_MOUSE */
        {
            keys_inject_mouse( req[ 1 ], (int8_t)req[ 2 ], (int8_t)req[ 3 ], (int8_t)req[ 4 ] );
            break;
        }
        case 0x35:                                  /* SAVE_SETTINGS */
        {
            if( settings_save( ) != 0 ) resp[ 1 ] = 3;
            break;
        }
        case 0x36:                                  /* RESET_SETTINGS: stock defaults + save */
        {
            settings_defaults( );
            keys_reset_state( );
            if( settings_save( ) != 0 ) resp[ 1 ] = 3;
            break;
        }
        case 0x37:                                  /* RECALIBRATE: restart baseline calibration */
        {
            keys_recalibrate( );
            break;
        }
        case 0xFD:                                  /* REBOOT */
        {
            send_resp( resp );
            api_time_delay_ms( 20 );
            api_system_reset( );
            break;
        }
        case 0xFE:                                  /* ENTER_BOOT -> native Upgrader */
        {
            send_resp( resp );
            api_time_delay_ms( 20 );
            bootflag_write_bit0( 1 );
            api_time_delay_ms( 5 );
            api_system_reset( );
            break;
        }
        default:
        {
            resp[ 1 ] = 1;                          /* unknown command */
            break;
        }
    }
    send_resp( resp );
}
