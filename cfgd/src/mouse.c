/* cfgd - MCHOSE A7 Ultra mouse driver (vendor HID feature reports).
 *
 * Wire protocol (all payload bytes XOR 0xFF, on the FF01:0001 collection):
 *   feature report 0x11: 20-byte payload = [cmd, args (19 bytes)]
 *   feature report 0x12: 64-byte payload = [cmd, args (63 bytes)]
 * Read reply arrives in the same feature report: [report_id, ~cmd, data^0xFF...].
 * Write ACKs arrive as input report 0x13 ([0xE5, cmd, ...] after XOR); we do not
 * need to read them, a short settle delay before read-back is enough.
 */
#include "mouse.h"
#include "hid.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RID_SMALL 0x11
#define RID_BIG   0x12
#define PAY_SMALL 20
#define PAY_BIG   64

typedef struct
{
    uint16_t pid;
    char paths[ 20 ][ 512 ];
    int n;
} collect_t;

static int collect_cb( const hid_info_t *info, void *user )
{
    collect_t *c = (collect_t *)user;
    if( info->vid != MOUSE_VID || info->pid != c->pid ) return 1;
    if( c->n >= 20 ) return 1;
    /* On Windows keep only the vendor ff01 collection if usage page is known */
    if( info->usage_page != 0 && info->usage_page != 0xFF01 && info->usage_page != 0xFF0B ) return 1;
    snprintf( c->paths[ c->n ], 512, "%s", info->path );
    c->n++;
    return 1;
}

/* ---- low-level feature transfers ---- */

/* Dongle (2.4G, PID 0x1020/0x1021) proxies feature reports to the mouse over RF:
 * the first GetFeature after SetFeature can return the stale echo of our own request
 * (or zeros) while the real reply is still in flight.  The dongle emits input report
 * 0x13 ([0x13, 0x1A, ~cmd, ...] on the wire) when the mouse has answered, so wait for
 * it before polling the feature report, and ignore an unchanged echo. */
static int g_is_dongle = 0;

/* Wait for the device's E5 ACK on input report 0x13.  For flash-writing commands
 * (0x55 macro data, 0x52/0x57 settings, ...) the ACK is sent only after the write
 * has completed, which can take 200-400 ms (wired or over the 2.4G dongle). */
static int wait_ack( hid_dev_t *dev, uint8_t cmd, int timeout_ms )
{
    uint8_t t[ 512 ];
    uint64_t t0 = now_ms( );
    while( now_ms( ) - t0 < (uint64_t)timeout_ms )
    {
        int n = hid_read_timeout( dev, t, (int)sizeof( t ), 10 );
        if( n >= 3 && t[ 0 ] == 0x13 && (uint8_t)( t[ 1 ] ^ 0xFF ) == 0xE5 && (uint8_t)( t[ 2 ] ^ 0xFF ) == cmd )
        {
            sleep_ms( 2 );
            return 1;
        }
    }
    return 0;
}

static int feat_read( hid_dev_t *dev, uint8_t rid, int size, const uint8_t *order, int order_len, uint8_t *out )
{
    uint8_t buf[ 70 ];
    int len = 1 + size;
    memset( buf, 0xFF, sizeof( buf ) );
    buf[ 0 ] = rid;
    for( int i = 0; i < order_len && i < size; i++ ) buf[ 1 + i ] = (uint8_t)( order[ i ] ^ 0xFF );
    if( hid_set_feature( dev, buf, len ) != 0 ) return -1;
    wait_ack( dev, order[ 0 ], g_is_dongle ? 600 : 40 );
    uint64_t t0 = now_ms( );
    while( now_ms( ) - t0 < 700 )
    {
        uint8_t r[ 70 ];
        memset( r, 0, sizeof( r ) );
        r[ 0 ] = rid;
        if( hid_get_feature( dev, r, len ) == 0 )
        {
            if( ((~r[ 1 ]) & 0xFF) == order[ 0 ] && memcmp( r, buf, (size_t)len ) != 0 )
            {
                int n = size - 1;
                for( int i = 0; i < n; i++ ) out[ i ] = (uint8_t)( r[ 2 + i ] ^ 0xFF );
                return n;
            }
        }
        sleep_ms( 2 );
    }
    return -2;
}

static int feat_write( hid_dev_t *dev, uint8_t rid, int size, uint8_t cmd, const uint8_t *fields, int nfields, int settle_ms )
{
    uint8_t buf[ 70 ];
    int len = 1 + size;
    memset( buf, 0xFF, sizeof( buf ) );
    buf[ 0 ] = rid;
    buf[ 1 ] = (uint8_t)( cmd ^ 0xFF );
    for( int i = 0; i < nfields && i < size - 1; i++ ) buf[ 2 + i ] = (uint8_t)( fields[ i ] ^ 0xFF );
    if( hid_set_feature( dev, buf, len ) != 0 ) return -1;
    wait_ack( dev, cmd, 2000 );
    if( settle_ms > 0 ) sleep_ms( settle_ms );
    return 0;
}

static int read_version( hid_dev_t *dev, uint8_t sub, char *out, size_t out_sz )
{
    uint8_t order[ 2 ] = { 0x04, sub };
    uint8_t d[ 32 ];
    int n = feat_read( dev, RID_SMALL, PAY_SMALL, order, 2, d );
    if( n < 2 ) return -1;
    int len = d[ 0 ];
    if( len < 1 || len > 30 || len > n - 1 ) return -1;
    for( int i = 0; i < len; i++ )
    {
        unsigned char c = d[ 1 + i ];
        if( c < 0x20 || c > 0x7E ) return -1;
    }
    int cp = len < (int)out_sz - 1 ? len : (int)out_sz - 1;
    memcpy( out, d + 1, (size_t)cp );
    out[ cp ] = 0;
    return 0;
}

static int read_all_raw( hid_dev_t *dev, uint8_t out[ 63 ] )
{
    /* Invalidate the cached 0x67 reply buffer with command 0x68 (profile name). */
    uint8_t ignore[ 63 ];
    uint8_t o68[ 2 ] = { 0x68, 0x00 };
    feat_read( dev, RID_BIG, PAY_BIG, o68, 2, ignore );
    uint8_t o67[ 1 ] = { 0x67 };
    int n = feat_read( dev, RID_BIG, PAY_BIG, o67, 1, out );
    return n == 63 ? 0 : -1;
}

static void parse_cfg( const uint8_t raw[ 63 ], mouse_cfg_t *c )
{
    memset( c, 0, sizeof( *c ) );
    memcpy( c->raw, raw, 63 );
    c->profile = raw[ 0 ];
    c->usb_rate_index = raw[ 1 ] >> 4;
    c->usb_dpi_index = raw[ 1 ] & 0x0F;
    c->g_rate_index = raw[ 2 ] >> 4;
    c->g_dpi_index = raw[ 2 ] & 0x0F;
    c->active_dpi_index = raw[ 3 ];
    for( int i = 0; i < MOUSE_STAGES; i++ )
        c->dpi[ i ] = (uint16_t)( raw[ 4 + 2 * i ] | ( raw[ 5 + 2 * i ] << 8 ) );
    c->dpi_count = raw[ 16 ];
    c->sensor_raw = raw[ 17 ];
    c->lod_index = raw[ 17 ] & 0x03;
    c->ripple = ( raw[ 17 ] >> 2 ) & 1;
    c->angle_snap = ( raw[ 17 ] >> 3 ) & 1;
    c->motion_sync = ( raw[ 17 ] >> 4 ) & 1;
    {
        int gm = ( raw[ 17 ] >> 6 ) & 0x03;
        c->game_mode = ( gm == 2 ) ? 2 : ( ( gm == 3 ) ? 3 : 1 );
    }
    c->debounce = raw[ 18 ];
    c->sleep_min = raw[ 19 ];
    for( int i = 0; i < 6; i++ )
    {
        int o = 20 + 4 * i;
        c->buttons[ i ].index = raw[ o ] >> 4;
        c->buttons[ i ].type = raw[ o ] & 0x0F;
        c->buttons[ i ].value = ( (uint32_t)raw[ o + 1 ] << 16 ) | ( (uint32_t)raw[ o + 2 ] << 8 ) | raw[ o + 3 ];
    }
    c->rotate_val = (int8_t)raw[ 49 ];
    c->val = raw[ 50 ];
    for( int i = 0; i < MOUSE_STAGES; i++ )
        c->dpi_y[ i ] = (uint16_t)( raw[ 51 + 2 * i ] | ( raw[ 52 + 2 * i ] << 8 ) );
}

static int read_profile_name( hid_dev_t *dev, int slot, char *out, size_t out_sz )
{
    uint8_t order[ 2 ] = { 0x68, (uint8_t)slot };
    uint8_t d[ 63 ];
    int n = feat_read( dev, RID_BIG, PAY_BIG, order, 2, d );
    if( n < 2 ) return -1;
    int len = 0;
    while( len < n - 1 && len < (int)out_sz - 1 && d[ 1 + len ] != 0 ) len++;
    memcpy( out, d + 1, (size_t)len );
    out[ len ] = 0;
    return 0;
}

static int read_macro_name_dev( hid_dev_t *dev, int button, char *out, size_t out_sz )
{
    uint8_t order[ 2 ] = { 0x63, (uint8_t)button };
    uint8_t d[ 63 ];
    int n = feat_read( dev, RID_BIG, PAY_BIG, order, 2, d );
    if( n < 2 ) return -1;
    int len = d[ 1 ];
    if( len > n - 2 ) len = n - 2;
    if( len < 0 ) len = 0;
    if( len > (int)out_sz - 1 ) len = (int)out_sz - 1;
    memcpy( out, d + 2, (size_t)len );
    out[ len ] = 0;
    return 0;
}

static int read_devinfo( hid_dev_t *dev, mouse_info_t *out )
{
    uint8_t order[ 1 ] = { 0x06 };
    uint8_t d[ 19 ];
    int n = feat_read( dev, RID_SMALL, PAY_SMALL, order, 1, d );
    if( n < 11 ) return -1;
    if( d[ 0 ] == 0 && d[ 1 ] == 0 && d[ 9 ] == 0 && d[ 10 ] == 0 ) return -1;
    out->has_devinfo = 1;
    out->battery = d[ 9 ];
    out->charging = d[ 10 ] != 0;
    out->connect_mode = d[ 8 ] & 0x07;
    return 0;
}

/* ---- open a responsive mouse (wired first, then 8K / 1K dongles) ---- */

static const uint16_t g_pid_order[ 3 ] = { MOUSE_PID_WIRED, MOUSE_PID_DONGLE8, MOUSE_PID_DONGLE1 };

static hid_dev_t *open_mouse( uint16_t *pid_out )
{
    for( int pi = 0; pi < 3; pi++ )
    {
        collect_t c;
        memset( &c, 0, sizeof( c ) );
        c.pid = g_pid_order[ pi ];
        hid_enumerate( collect_cb, &c );
        for( int k = 0; k < c.n; k++ )
        {
            hid_dev_t *dev = hid_open( c.paths[ k ], 64 );
            if( !dev ) continue;
            g_is_dongle = ( c.pid != MOUSE_PID_WIRED );
            char ver[ 32 ];
            int ok = 0;
            if( read_version( dev, 0x00, ver, sizeof( ver ) ) == 0 && ver[ 0 ] ) ok = 1;
            else if( read_version( dev, 0xAA, ver, sizeof( ver ) ) == 0 && ver[ 0 ] ) ok = 1;
            if( ok )
            {
                uint8_t raw[ 63 ];
                if( read_all_raw( dev, raw ) == 0 && raw[ 16 ] >= 1 && raw[ 16 ] <= 6 &&
                    ( raw[ 4 ] | raw[ 5 ] ) != 0 )
                {
                    if( pid_out ) *pid_out = c.pid;
                    return dev;
                }
            }
            hid_close( dev );
        }
    }
    return NULL;
}

int mouse_get_info( mouse_info_t *out )
{
    memset( out, 0, sizeof( *out ) );
    out->battery = -1;
    uint16_t pid = 0;
    hid_dev_t *dev = open_mouse( &pid );
    if( !dev ) return -1;
    out->present = 1;
    out->pid = pid;
    snprintf( out->kind, sizeof( out->kind ), "%s",
              pid == MOUSE_PID_WIRED ? "wired" : ( pid == MOUSE_PID_DONGLE8 ? "dongle8k" : "dongle1k" ) );
    if( read_version( dev, 0x00, out->version, sizeof( out->version ) ) != 0 || !out->version[ 0 ] )
    {
        if( read_version( dev, 0xAA, out->version, sizeof( out->version ) ) != 0 ) out->version[ 0 ] = 0;
    }
    read_devinfo( dev, out );
    uint8_t raw[ 63 ];
    if( read_all_raw( dev, raw ) != 0 )
    {
        hid_close( dev );
        memset( out, 0, sizeof( *out ) );
        out->battery = -1;
        return -1;
    }
    parse_cfg( raw, &out->cfg );
    for( int i = 0; i < 3; i++ ) read_profile_name( dev, i, out->profile_names[ i ], sizeof( out->profile_names[ i ] ) );
    for( int i = 0; i < 6; i++ )
        if( out->cfg.buttons[ i ].type == 4 )
            read_macro_name_dev( dev, i, out->macro_names[ i ], sizeof( out->macro_names[ i ] ) );
    hid_close( dev );
    return 0;
}

/* ---- writes (each one verifies the result by reading 0x67 back) ---- */

static int wait_raw( hid_dev_t *dev, int timeout_ms, int (*check)( const uint8_t *, const void * ), const void *arg )
{
    uint64_t t0 = now_ms( );
    uint8_t raw[ 63 ];
    do
    {
        if( read_all_raw( dev, raw ) == 0 && check( raw, arg ) ) return 0;
        sleep_ms( 50 );
    } while( now_ms( ) - t0 < (uint64_t)timeout_ms );
    return -4;
}

typedef struct { int stage, count; uint16_t dpi[ MOUSE_STAGES ], dpi_y[ MOUSE_STAGES ]; } dpi_chk_t;
static int chk_dpi( const uint8_t *raw, const void *arg )
{
    const dpi_chk_t *c = (const dpi_chk_t *)arg;
    if( ( raw[ 1 ] & 0x0F ) != c->stage || ( raw[ 2 ] & 0x0F ) != c->stage || raw[ 3 ] != c->stage ) return 0;
    if( raw[ 16 ] != c->count ) return 0;
    for( int i = 0; i < MOUSE_STAGES; i++ )
    {
        if( ( raw[ 4 + 2 * i ] | ( raw[ 5 + 2 * i ] << 8 ) ) != c->dpi[ i ] ) return 0;
        if( ( raw[ 51 + 2 * i ] | ( raw[ 52 + 2 * i ] << 8 ) ) != c->dpi_y[ i ] ) return 0;
    }
    return 1;
}

int mouse_set_dpi( int stage, int count, const uint16_t dpi[ MOUSE_STAGES ], const uint16_t dpi_y[ MOUSE_STAGES ] )
{
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    uint8_t f[ 29 ];
    memset( f, 0, sizeof( f ) );
    f[ 0 ] = (uint8_t)stage;
    f[ 1 ] = (uint8_t)stage;
    f[ 2 ] = (uint8_t)stage;
    for( int i = 0; i < MOUSE_STAGES; i++ )
    {
        f[ 3 + 2 * i ] = (uint8_t)( dpi[ i ] & 0xFF );
        f[ 4 + 2 * i ] = (uint8_t)( dpi[ i ] >> 8 );
    }
    f[ 15 ] = (uint8_t)count;
    f[ 16 ] = 255;
    for( int i = 0; i < MOUSE_STAGES; i++ )
    {
        f[ 17 + 2 * i ] = (uint8_t)( dpi_y[ i ] & 0xFF );
        f[ 18 + 2 * i ] = (uint8_t)( dpi_y[ i ] >> 8 );
    }
    int rc = feat_write( dev, RID_BIG, PAY_BIG, 0x40, f, (int)sizeof( f ), 40 );
    if( rc == 0 )
    {
        dpi_chk_t c;
        c.stage = stage; c.count = count;
        memcpy( c.dpi, dpi, sizeof( c.dpi ) );
        memcpy( c.dpi_y, dpi_y, sizeof( c.dpi_y ) );
        rc = wait_raw( dev, 1500, chk_dpi, &c );
    }
    hid_close( dev );
    return rc;
}

static int chk_rate( const uint8_t *raw, const void *arg ) { return ( raw[ 1 ] >> 4 ) == *(const int *)arg; }

int mouse_set_rate( int index )
{
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    uint8_t f[ 2 ] = { (uint8_t)index, 0 };
    int rc = feat_write( dev, RID_SMALL, PAY_SMALL, 0x41, f, 2, 40 );
    if( rc == 0 ) rc = wait_raw( dev, 1500, chk_rate, &index );
    hid_close( dev );
    return rc;
}

static int chk_byte17( const uint8_t *raw, const void *arg ) { return raw[ 17 ] == *(const uint8_t *)arg; }

int mouse_set_flags( int lod_index, int ripple, int angle_snap, int motion_sync, int game_mode )
{
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    uint8_t f[ 7 ];
    f[ 0 ] = (uint8_t)lod_index;
    f[ 1 ] = ripple ? 1 : 2;
    f[ 2 ] = angle_snap ? 1 : 2;
    f[ 3 ] = motion_sync ? 1 : 2;
    f[ 4 ] = 0;
    f[ 5 ] = 0;
    f[ 6 ] = (uint8_t)game_mode;
    int rc = feat_write( dev, RID_SMALL, PAY_SMALL, 0x42, f, 7, 40 );
    if( rc == 0 )
    {
        uint8_t expect = (uint8_t)( ( lod_index & 0x03 ) | ( ripple ? 0x04 : 0 ) | ( angle_snap ? 0x08 : 0 ) |
                                    ( motion_sync ? 0x10 : 0 ) | ( game_mode == 2 ? 0x80 : ( game_mode == 3 ? 0xC0 : 0 ) ) );
        rc = wait_raw( dev, 1500, chk_byte17, &expect );
    }
    hid_close( dev );
    return rc;
}

static int chk_byte18( const uint8_t *raw, const void *arg ) { return raw[ 18 ] == *(const uint8_t *)arg; }

int mouse_set_debounce( int ms )
{
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    uint8_t f[ 1 ] = { (uint8_t)ms };
    int rc = feat_write( dev, RID_SMALL, PAY_SMALL, 0x43, f, 1, 40 );
    if( rc == 0 ) rc = wait_raw( dev, 1500, chk_byte18, &f[ 0 ] );
    hid_close( dev );
    return rc;
}

static int chk_byte19( const uint8_t *raw, const void *arg ) { return raw[ 19 ] == *(const uint8_t *)arg; }

int mouse_set_sleep( int minutes )
{
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    uint8_t f[ 2 ] = { (uint8_t)( minutes > 0 ? 1 : 0 ), (uint8_t)minutes };
    int rc = feat_write( dev, RID_SMALL, PAY_SMALL, 0x0A, f, 2, 40 );
    if( rc == 0 ) rc = wait_raw( dev, 1500, chk_byte19, &f[ 1 ] );
    hid_close( dev );
    return rc;
}

typedef struct { int index, type; uint32_t value; } btn_chk_t;
static int chk_button( const uint8_t *raw, const void *arg )
{
    const btn_chk_t *c = (const btn_chk_t *)arg;
    int o = 20 + 4 * c->index;
    if( ( raw[ o ] >> 4 ) != c->index ) return 0;
    if( ( raw[ o ] & 0x0F ) != ( c->type & 0x0F ) ) return 0;
    uint32_t v = ( (uint32_t)raw[ o + 1 ] << 16 ) | ( (uint32_t)raw[ o + 2 ] << 8 ) | raw[ o + 3 ];
    return v == c->value;
}

int mouse_set_button( int index, int type, uint32_t value )
{
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    uint8_t f[ 6 ];
    f[ 0 ] = (uint8_t)index;
    f[ 1 ] = 0;
    f[ 2 ] = (uint8_t)type;
    f[ 3 ] = (uint8_t)( ( value >> 16 ) & 0xFF );
    f[ 4 ] = (uint8_t)( ( value >> 8 ) & 0xFF );
    f[ 5 ] = (uint8_t)( value & 0xFF );
    int rc = feat_write( dev, RID_BIG, PAY_BIG, 0x52, f, 6, 40 );
    if( rc == 0 )
    {
        btn_chk_t c = { index, type, value };
        rc = wait_raw( dev, 1500, chk_button, &c );
    }
    hid_close( dev );
    return rc;
}

int mouse_switch_profile( int slot )
{
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    uint8_t f[ 1 ] = { (uint8_t)slot };
    int rc = feat_write( dev, RID_SMALL, PAY_SMALL, 0x58, f, 1, 80 );
    if( rc == 0 )
    {
        /* wait until the profile really becomes active (up to ~2.5 s) */
        rc = -3;
        uint64_t t0 = now_ms( );
        while( now_ms( ) - t0 < 2500 )
        {
            uint8_t raw[ 63 ];
            if( read_all_raw( dev, raw ) == 0 && raw[ 0 ] == slot ) { rc = 0; break; }
            sleep_ms( 120 );
        }
    }
    hid_close( dev );
    return rc;
}

/* ---- onboard macros (feature 0x12: cmd 0x55 data packets, 0x53 name, 0x52 assign) ---- */

static int feat_write_wire( hid_dev_t *dev, uint8_t rid, const uint8_t *wire, int size, int settle_ms )
{
    uint8_t buf[ 70 ];
    if( size < 0 || size > 64 ) return -1;
    buf[ 0 ] = rid;
    memcpy( buf + 1, wire, (size_t)size );
    if( hid_set_feature( dev, buf, 1 + size ) != 0 ) return -1;
    wait_ack( dev, (uint8_t)( wire[ 0 ] ^ 0xFF ), 2000 );
    if( settle_ms > 0 ) sleep_ms( settle_ms );
    return 0;
}

static int macro_encode_event( uint8_t out[ 4 ], const mouse_macro_ev_t *e )
{
    switch( e->kind )
    {
    case MOUSE_MEV_MOUSE:
        out[ 0 ] = 0xFF;
        out[ 1 ] = e->down ? 0x77 : 0xF7;
        out[ 2 ] = (uint8_t)( ( e->arg & 0xFF ) ^ 0xFF );
        out[ 3 ] = 0x00;
        return 0;
    case MOUSE_MEV_KEY:
    {
        /* HUB builds key events as (usage<<8 ^ 0xFFFF): on the wire that is
         * [usage_lo ^ 0xFF, usage_hi ^ 0xFF] (little-endian usage, XORed). */
        out[ 0 ] = 0xFF;
        out[ 1 ] = e->down ? 0x7E : 0xFE;
        out[ 2 ] = (uint8_t)( ( e->arg & 0xFF ) ^ 0xFF );
        out[ 3 ] = (uint8_t)( ( ( e->arg >> 8 ) & 0xFF ) ^ 0xFF );
        return 0;
    }
    case MOUSE_MEV_DELAY:
        out[ 0 ] = 0xFF;
        out[ 1 ] = 0xF0;
        out[ 2 ] = (uint8_t)( ( e->arg & 0xFF ) ^ 0xFF );
        out[ 3 ] = (uint8_t)( ( ( e->arg >> 8 ) & 0xFF ) ^ 0xFF );
        return 0;
    case MOUSE_MEV_WHEEL:
        out[ 0 ] = 0xFF;
        out[ 1 ] = 0xFA;
        out[ 2 ] = ( e->arg > 0 ) ? 0xFE : 0x00;
        out[ 3 ] = 0x00;
        return 0;
    default:
        return -1;
    }
}

static int macro_send_wire( hid_dev_t *dev, const uint8_t *hdr, int hdr_len, const uint8_t *data, int data_len )
{
    uint8_t wire[ 64 ];
    memset( wire, 0xFF, sizeof( wire ) );
    for( int i = 0; i < hdr_len; i++ ) wire[ i ] = (uint8_t)( hdr[ i ] ^ 0xFF );
    if( data_len > 0 && hdr_len + data_len <= 64 ) memcpy( wire + hdr_len, data, (size_t)data_len );
    return feat_write_wire( dev, RID_BIG, wire, 64, 70 );
}

int mouse_get_macro_name( int button, char *out, size_t out_sz )
{
    if( button < 0 || button > 5 ) return -1;
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    int rc = read_macro_name_dev( dev, button, out, out_sz );
    hid_close( dev );
    return rc;
}

int mouse_set_macro( int button, const char *name, int trigger,
                     const mouse_macro_ev_t *ev, int nev, int assign )
{
    if( button < 0 || button > 5 || nev < 1 || nev > MOUSE_MACRO_MAX_EV ) return -1;
    if( !name || !name[ 0 ] ) return -1;
    size_t nlen = strlen( name );
    if( nlen > 48 ) return -1;
    if( trigger < 0 || trigger > 3 ) return -1;
    uint8_t eb[ MOUSE_MACRO_MAX_EV * 4 ];
    for( int i = 0; i < nev; i++ )
        if( macro_encode_event( eb + 4 * i, &ev[ i ] ) != 0 ) return -1;
    int evbytes = nev * 4;
    uint16_t cond = trigger == 0 ? 0x2001 : ( trigger == 1 ? 0x4001 : ( trigger == 2 ? 0x0001 : 0x6001 ) );
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    int rc = 0;
    if( evbytes <= 52 )
    {
        uint8_t hdr[ 12 ] = { 0x55, (uint8_t)button, 0, 0, 0, 58, 1,
                              (uint8_t)( cond & 0xFF ), (uint8_t)( cond >> 8 ), 0, 0, (uint8_t)nev };
        rc = macro_send_wire( dev, hdr, 12, eb, evbytes );
    }
    else
    {
        int ma = 1, rem = evbytes - 52;
        while( rem > 0 ) { ma++; rem -= 58; }
        uint8_t hdr[ 12 ] = { 0x55, (uint8_t)button, 1, 0, 0, 58, 1,
                              (uint8_t)( cond & 0xFF ), (uint8_t)( cond >> 8 ), 0, 0, (uint8_t)nev };
        rc = macro_send_wire( dev, hdr, 12, eb, 52 );
        for( int ca = 0; rc == 0 && ca < ma - 1; ca++ )
        {
            int offset = 58 * ( ca + 1 );
            int last = ( ca == ma - 2 );
            uint8_t h6[ 6 ];
            h6[ 0 ] = 0x55;
            h6[ 1 ] = (uint8_t)button;
            h6[ 2 ] = last ? 0 : 1;
            h6[ 3 ] = (uint8_t)( offset & 0xFF );
            h6[ 4 ] = (uint8_t)( offset >> 8 );
            h6[ 5 ] = last ? (uint8_t)( evbytes - offset + 6 ) : 58;
            int start = 52 + 58 * ca;
            int len = evbytes - start;
            if( len > 58 ) len = 58;
            if( len < 0 ) len = 0;
            rc = macro_send_wire( dev, h6, 6, eb + start, len );
        }
    }
    if( rc == 0 )
    {
        uint8_t wire[ 64 ];
        memset( wire, 0xFF, sizeof( wire ) );
        wire[ 0 ] = (uint8_t)( 0x53 ^ 0xFF );
        wire[ 1 ] = (uint8_t)( button ^ 0xFF );
        wire[ 2 ] = (uint8_t)( nlen ^ 0xFF );
        for( size_t i = 0; i < nlen; i++ ) wire[ 3 + i ] = (uint8_t)( (uint8_t)name[ i ] ^ 0xFF );
        rc = feat_write_wire( dev, RID_BIG, wire, 64, 80 );
    }
    if( rc == 0 )
    {
        char back[ 64 ];
        if( read_macro_name_dev( dev, button, back, sizeof( back ) ) != 0 || strcmp( back, name ) != 0 ) rc = -4;
    }
    if( rc == 0 && assign )
    {
        /* The stock firmware assigns the button to its macro by itself when the macro
         * data / name is written (same as MCHOSE HUB).  Only issue 0x52 if it did not. */
        uint8_t raw[ 63 ];
        int need52 = 1;
        if( read_all_raw( dev, raw ) == 0 )
        {
            btn_chk_t cur = { button, 4, 0 };
            need52 = !chk_button( raw, &cur );
        }
        if( need52 )
        {
            uint8_t f[ 6 ] = { (uint8_t)button, 0, 4, 0, 0, 0 };
            rc = feat_write( dev, RID_BIG, PAY_BIG, 0x52, f, 6, 40 );
            if( rc == 0 )
            {
                btn_chk_t c = { button, 4, 0 };
                rc = wait_raw( dev, 1500, chk_button, &c );
            }
        }
    }
    hid_close( dev );
    return rc;
}

int mouse_rename_profile( int slot, const char *name )
{
    hid_dev_t *dev = open_mouse( NULL );
    if( !dev ) return -2;
    size_t n = strlen( name );
    if( n > 40 ) n = 40;
    uint8_t f[ 64 ];
    memset( f, 0, sizeof( f ) );
    f[ 0 ] = (uint8_t)slot;
    memcpy( f + 1, name, n );
    int rc = feat_write( dev, RID_BIG, PAY_BIG, 0x59, f, (int)( 1 + n ), 50 );
    if( rc == 0 )
    {
        rc = -4;
        uint64_t t0 = now_ms( );
        do
        {
            char cur[ 64 ];
            if( read_profile_name( dev, slot, cur, sizeof( cur ) ) == 0 && strcmp( cur, name ) == 0 ) { rc = 0; break; }
            sleep_ms( 60 );
        } while( now_ms( ) - t0 < 1500 );
    }
    hid_close( dev );
    return rc;
}
