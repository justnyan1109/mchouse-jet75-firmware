#include "proto.h"
#include "hid.h"
#include "util.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
static CRITICAL_SECTION g_proto_cs;
static volatile LONG g_proto_cs_init;
static void proto_lock( void )
{
    if( InterlockedCompareExchange( &g_proto_cs_init, 1, 0 ) == 0 )
    {
        InitializeCriticalSection( &g_proto_cs );
        InterlockedExchange( &g_proto_cs_init, 2 );
    }
    else
    {
        while( g_proto_cs_init != 2 ) Sleep( 0 );
    }
    EnterCriticalSection( &g_proto_cs );
}
static void proto_unlock( void ) { LeaveCriticalSection( &g_proto_cs ); }
#else
#include <pthread.h>
static pthread_mutex_t g_proto_mtx = PTHREAD_MUTEX_INITIALIZER;
static void proto_lock( void ) { pthread_mutex_lock( &g_proto_mtx ); }
static void proto_unlock( void ) { pthread_mutex_unlock( &g_proto_mtx ); }
#endif

#define XFER_TIMEOUT_MS 900

/* device path cache: avoids a full SetupAPI enumeration on every request (Lua frames do
 * 8 requests per frame at 25 fps); invalidated automatically when open fails */
static int c_vid = -1, c_pid = -1, c_page = -1;
static char c_path[ 600 ];

static int resolve_path( const profile_t *pf, int use_cache, char *out, size_t out_sz )
{
    if( use_cache && c_vid == (int)pf->vid && c_pid == (int)pf->pid &&
        c_page == (int)pf->usage_page && c_path[ 0 ] )
    {
        snprintf( out, out_sz, "%s", c_path );
        return 0;
    }
    hid_info_t info;
    if( hid_find( pf->vid, pf->pid, pf->usage_page, &info ) != 0 )
    {
        if( hid_find( pf->vid, pf->pid, 0, &info ) != 0 )
        {
            return -1;
        }
    }
    c_vid = pf->vid;
    c_pid = pf->pid;
    c_page = pf->usage_page;
    snprintf( c_path, sizeof( c_path ), "%s", info.path );
    snprintf( out, out_sz, "%s", info.path );
    return 0;
}

static int proto_xfer_raw( const profile_t *pf, uint8_t cmd, const uint8_t *args, int args_len,
                           uint8_t *resp, int resp_len )
{
    char path[ 600 ];
    if( resolve_path( pf, 1, path, sizeof( path ) ) != 0 )
    {
        return -1;
    }
    hid_dev_t *dev = hid_open( path, pf->report_size );
    if( !dev )
    {
        /* path may be stale after replug: re-enumerate once and retry */
        c_path[ 0 ] = 0;
        if( resolve_path( pf, 0, path, sizeof( path ) ) != 0 ) return -1;
        dev = hid_open( path, pf->report_size );
        if( !dev ) return -1;
    }
    uint8_t req[ 512 ];
    if( pf->report_size > (int)sizeof( req ) )
    {
        hid_close( dev );
        return -4;
    }
    memset( req, 0, (size_t)pf->report_size );
    req[ 0 ] = cmd;
    if( args_len > 0 )
    {
        if( args_len > pf->report_size - 1 ) args_len = pf->report_size - 1;
        memcpy( req + 1, args, (size_t)args_len );
    }
    if( hid_write( dev, req, pf->report_size ) < 0 )
    {
        hid_close( dev );
        return -3;
    }
    uint8_t buf[ 512 ];
    uint64_t t0 = now_ms( );
    int rc = -2;
    for( ;; )
    {
        uint64_t elapsed = now_ms( ) - t0;
        if( elapsed >= XFER_TIMEOUT_MS ) break;
        int n = hid_read_timeout( dev, buf, pf->report_size, (int)( XFER_TIMEOUT_MS - elapsed ) );
        if( n < 0 )
        {
            rc = -2;
            break;
        }
        if( n == 0 ) continue;
        if( buf[ 0 ] == (uint8_t)( cmd | 0x80 ) )
        {
            if( resp )
            {
                int c = n < resp_len ? n : resp_len;
                memcpy( resp, buf, (size_t)c );
                if( c < resp_len ) memset( resp + c, 0, (size_t)( resp_len - c ) );
            }
            rc = 0;
            break;
        }
        /* stale/unrelated report: keep waiting */
    }
    hid_close( dev );
    return rc;
}

int proto_xfer( const profile_t *pf, uint8_t cmd, const uint8_t *args, int args_len,
                uint8_t *resp, int resp_len )
{
    proto_lock( );
    int rc = proto_xfer_raw( pf, cmd, args, args_len, resp, resp_len );
    proto_unlock( );
    return rc;
}

static int simple_cmd( const profile_t *pf, uint8_t cmd )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, cmd, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_info( const profile_t *pf, char *out, size_t out_sz, int *bootflag )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_get_info, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( out && out_sz > 0 )
    {
        size_t i = 0;
        for( ; i + 1 < out_sz && i < (size_t)( pf->report_size - 2 ); i++ )
        {
            char c = (char)resp[ 2 + i ];
            if( c == '\0' ) break;
            out[ i ] = c;
        }
        out[ i ] = '\0';
    }
    if( bootflag )
    {
        *bootflag = -1;
        if( out )
        {
            const char *p = strstr( out, "bf=" );
            if( p && ( p[ 3 ] == '0' || p[ 3 ] == '1' ) )
            {
                *bootflag = p[ 3 ] - '0';
            }
        }
    }
    return 0;
}

int proto_ping( const profile_t *pf, const uint8_t *data, int n, uint8_t *out, int *out_n )
{
    /* cfgd-v1 PING: request byte 1 is reserved, payload is request bytes 2..; reply echoes it at 2.. */
    int maxn = pf->report_size - 2;
    if( maxn > pf->ping_max ) maxn = pf->ping_max;
    if( n < 0 ) n = 0;
    if( n > maxn ) n = maxn;
    uint8_t args[ 512 ];
    if( n + 1 > (int)sizeof( args ) ) n = (int)sizeof( args ) - 1;
    args[ 0 ] = 0;
    if( n > 0 && data ) memcpy( args + 1, data, (size_t)n );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_ping, args, n + 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( out_n ) *out_n = n;
    for( int i = 0; i < n; i++ )
    {
        if( resp[ 2 + i ] != args[ 1 + i ] )
        {
            if( out ) memcpy( out, resp + 2, (size_t)n );
            return -6; /* echo mismatch */
        }
    }
    if( out && n > 0 ) memcpy( out, resp + 2, (size_t)n );
    return 0;
}

int proto_read( const profile_t *pf, uint32_t addr, int len, uint8_t *out, int *out_n )
{
    if( len < 1 || len > pf->read_max ) return -4;
    uint8_t args[ 5 ];
    args[ 0 ] = (uint8_t)( addr & 0xFF );
    args[ 1 ] = (uint8_t)( ( addr >> 8 ) & 0xFF );
    args[ 2 ] = (uint8_t)( ( addr >> 16 ) & 0xFF );
    args[ 3 ] = (uint8_t)( ( addr >> 24 ) & 0xFF );
    args[ 4 ] = (uint8_t)len;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_read, args, 5, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( out ) memcpy( out, resp + 2, (size_t)len );
    if( out_n ) *out_n = len;
    return 0;
}

int proto_enter_boot( const profile_t *pf )
{
    return simple_cmd( pf, pf->cmd_enter_boot );
}

int proto_reboot( const profile_t *pf )
{
    return simple_cmd( pf, pf->cmd_reboot );
}

int proto_get_profile( const profile_t *pf, int slot, int *active, int *valid, uint8_t name[ 16 ] )
{
    if( slot < 0 || slot > 7 ) return -4;
    uint8_t args[ 1 ];
    args[ 0 ] = (uint8_t)slot;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_get_profile, args, 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( active ) *active = (int)resp[ 2 ];
    if( valid ) *valid = (int)resp[ 3 ];
    if( name ) memcpy( name, resp + 4, 16 );
    return 0;
}

int proto_profile_switch( const profile_t *pf, int slot, int *active )
{
    if( slot < 0 || slot > 7 ) return -4;
    uint8_t args[ 1 ];
    args[ 0 ] = (uint8_t)slot;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_profile_switch, args, 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( active ) *active = (int)resp[ 2 ];
    return 0;
}

int proto_profile_store( const profile_t *pf, int slot )
{
    if( slot < 0 || slot > 7 ) return -4;
    uint8_t args[ 1 ];
    args[ 0 ] = (uint8_t)slot;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_profile_store, args, 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_profile_rename( const profile_t *pf, int slot, const uint8_t name[ 16 ] )
{
    if( slot < 0 || slot > 7 ) return -4;
    uint8_t args[ 17 ];
    args[ 0 ] = (uint8_t)slot;
    memcpy( args + 1, name, 16 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_profile_rename, args, 17, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_profile_clear( const profile_t *pf, int slot )
{
    if( slot < 0 || slot > 7 ) return -4;
    uint8_t args[ 1 ];
    args[ 0 ] = (uint8_t)slot;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_profile_clear, args, 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_cmd_save( const profile_t *pf )
{
    return simple_cmd( pf, pf->cmd_save );
}

int proto_cmd_reset( const profile_t *pf )
{
    return simple_cmd( pf, pf->cmd_reset );
}

int proto_cmd_recalibrate( const profile_t *pf )
{
    return simple_cmd( pf, pf->cmd_recalibrate );
}

/* Read count u16 values via one of the 24-per-report array commands (sensor/depth/base/raw). */
int proto_get_u16_array( const profile_t *pf, uint8_t cmd, uint16_t *out, int count )
{
    int first = 0;
    while( first < count )
    {
        int n = count - first;
        if( n > 24 ) n = 24;
        uint8_t args[ 2 ];
        args[ 0 ] = (uint8_t)( first & 0xFF );
        args[ 1 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, cmd, args, 2, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        for( int i = 0; i < n; i++ )
        {
            out[ first + i ] = (uint16_t)( resp[ 2 + 2 * i ] | ( resp[ 3 + 2 * i ] << 8 ) );
        }
        first += n;
    }
    return 0;
}

int proto_get_key_state( const profile_t *pf, int *calibrated, int *settings_ok, uint32_t *scans, int *mode, int *leds )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_keystate, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( calibrated ) *calibrated = resp[ 2 ] ? 1 : 0;
    if( settings_ok ) *settings_ok = resp[ 3 ] ? 1 : 0;
    if( scans ) *scans = (uint32_t)resp[ 4 ] | ( (uint32_t)resp[ 5 ] << 8 ) |
                         ( (uint32_t)resp[ 6 ] << 16 ) | ( (uint32_t)resp[ 7 ] << 24 );
    if( mode ) *mode = resp[ 8 ];
    if( leds ) *leds = resp[ 9 ];
    return 0;
}

int proto_set_sensor_mode( const profile_t *pf, int mode )
{
    if( mode < 0 || mode > 2 ) return -4;
    uint8_t args[ 1 ];
    args[ 0 ] = (uint8_t)mode;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_mode, args, 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_keycfg( const profile_t *pf, int first, int count, uint16_t *acts, uint16_t *rels, uint16_t *ranges )
{
    int pos = 0;
    while( pos < count )
    {
        int n = count - pos;
        if( n > 10 ) n = 10;
        if( first + pos + n > 255 ) return -4;
        uint8_t args[ 2 ];
        args[ 0 ] = (uint8_t)( first + pos );
        args[ 1 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_get_keycfg, args, 2, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        for( int i = 0; i < n; i++ )
        {
            const uint8_t *p = &resp[ 2 + 6 * i ];
            if( acts ) acts[ pos + i ] = (uint16_t)( p[ 0 ] | ( p[ 1 ] << 8 ) );
            if( rels ) rels[ pos + i ] = (uint16_t)( p[ 2 ] | ( p[ 3 ] << 8 ) );
            if( ranges ) ranges[ pos + i ] = (uint16_t)( p[ 4 ] | ( p[ 5 ] << 8 ) );
        }
        pos += n;
    }
    return 0;
}

int proto_set_keycfg_one( const profile_t *pf, int index, uint16_t act, uint16_t rel, uint16_t range )
{
    if( index < 0 || index > 255 ) return -4;
    /* cfgd-v1 SET_KEYCFG layout: req[1]=first, req[2]=count, req[3]=pad, req[4..]=6-byte records */
    uint8_t args[ 9 ];
    args[ 0 ] = (uint8_t)index;
    args[ 1 ] = 1;
    args[ 2 ] = 0;
    args[ 3 ] = (uint8_t)( act & 0xFF );
    args[ 4 ] = (uint8_t)( act >> 8 );
    args[ 5 ] = (uint8_t)( rel & 0xFF );
    args[ 6 ] = (uint8_t)( rel >> 8 );
    args[ 7 ] = (uint8_t)( range & 0xFF );
    args[ 8 ] = (uint8_t)( range >> 8 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_keycfg, args, 9, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_keymap( const profile_t *pf, int layer, uint8_t *out80x3 )
{
    if( layer < 0 || layer > 3 ) return -4;
    int pos = 0;
    while( pos < 80 )
    {
        int n = 80 - pos;
        if( n > 20 ) n = 20;
        uint8_t args[ 3 ];
        args[ 0 ] = (uint8_t)layer;
        args[ 1 ] = (uint8_t)pos;
        args[ 2 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_get_keymap, args, 3, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        for( int i = 0; i < n; i++ )
        {
            out80x3[ ( pos + i ) * 3 + 0 ] = resp[ 2 + 3 * i ];
            out80x3[ ( pos + i ) * 3 + 1 ] = resp[ 3 + 3 * i ];
            out80x3[ ( pos + i ) * 3 + 2 ] = resp[ 4 + 3 * i ];
        }
        pos += n;
    }
    return 0;
}

int proto_set_keymap_chunk( const profile_t *pf, int layer, int first, const uint8_t *acts3, int count )
{
    if( layer < 0 || layer > 3 || first < 0 || count < 1 || count > 20 || first + count > 80 ) return -4;
    uint8_t args[ 64 ];
    args[ 0 ] = (uint8_t)layer;
    args[ 1 ] = (uint8_t)first;
    args[ 2 ] = (uint8_t)count;
    memcpy( args + 3, acts3, (size_t)count * 3 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_keymap, args, 3 + count * 3, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_lighting( const profile_t *pf, lighting_cfg_t *out )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_get_lighting, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    memset( out, 0, sizeof( *out ) );
    out->effect = resp[ 2 ];
    out->brightness = resp[ 3 ];
    out->speed = resp[ 4 ];
    out->color1[ 0 ] = resp[ 5 ]; out->color1[ 1 ] = resp[ 6 ]; out->color1[ 2 ] = resp[ 7 ];
    out->color2[ 0 ] = resp[ 8 ]; out->color2[ 1 ] = resp[ 9 ]; out->color2[ 2 ] = resp[ 10 ];
    out->effects_count = resp[ 11 ];
    out->flags = resp[ 12 ] & 0x03;
    return 0;
}

int proto_set_light_flags( const profile_t *pf, int flags )
{
    if( flags < 0 || flags > 3 ) return -4;
    uint8_t args[ 1 ];
    args[ 0 ] = (uint8_t)flags;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_light_flags, args, 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_set_lighting( const profile_t *pf, const lighting_cfg_t *cfg )
{
    uint8_t args[ 10 ];
    args[ 0 ] = (uint8_t)cfg->effect;
    args[ 1 ] = (uint8_t)cfg->brightness;
    args[ 2 ] = (uint8_t)cfg->speed;
    args[ 3 ] = cfg->color1[ 0 ]; args[ 4 ] = cfg->color1[ 1 ]; args[ 5 ] = cfg->color1[ 2 ];
    args[ 6 ] = cfg->color2[ 0 ]; args[ 7 ] = cfg->color2[ 1 ]; args[ 8 ] = cfg->color2[ 2 ];
    args[ 9 ] = 0;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_lighting, args, 10, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_perkey( const profile_t *pf, uint8_t *out80x3 )
{
    int pos = 0;
    while( pos < 80 )
    {
        int n = 80 - pos;
        if( n > 20 ) n = 20;
        uint8_t args[ 2 ];
        args[ 0 ] = (uint8_t)pos;
        args[ 1 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_get_perkey, args, 2, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        memcpy( out80x3 + pos * 3, resp + 2, (size_t)n * 3 );
        pos += n;
    }
    return 0;
}

int proto_set_perkey_chunk( const profile_t *pf, int first, const uint8_t *rgb, int count )
{
    if( first < 0 || count < 1 || count > 20 || first + count > 80 ) return -4;
    uint8_t args[ 64 ];
    args[ 0 ] = (uint8_t)first;
    args[ 1 ] = (uint8_t)count;
    args[ 2 ] = 0;
    memcpy( args + 3, rgb, (size_t)count * 3 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_perkey, args, 3 + count * 3, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_trigger( const profile_t *pf, uint8_t *out80x5 )
{
    int pos = 0;
    while( pos < 80 )
    {
        int n = 80 - pos;
        if( n > 12 ) n = 12;
        uint8_t args[ 2 ];
        args[ 0 ] = (uint8_t)pos;
        args[ 1 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_get_trigger, args, 2, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        memcpy( out80x5 + pos * 5, resp + 2, (size_t)n * 5 );
        pos += n;
    }
    return 0;
}

int proto_set_trigger_one( const profile_t *pf, int index, int mode, int rt_down, int rt_up, int dz_top, int dz_bottom )
{
    if( index < 0 || index > 79 ) return -4;
    if( mode < 0 || mode > 2 ) return -4;
    if( rt_down < 1 || rt_down > 255 || rt_up < 1 || rt_up > 255 ) return -4;
    if( dz_top < 0 || dz_top > 255 || dz_bottom < 0 || dz_bottom > 255 ) return -4;
    uint8_t args[ 8 ];
    args[ 0 ] = (uint8_t)index;
    args[ 1 ] = 1;
    args[ 2 ] = 0;
    args[ 3 ] = (uint8_t)mode;
    args[ 4 ] = (uint8_t)rt_down;
    args[ 5 ] = (uint8_t)rt_up;
    args[ 6 ] = (uint8_t)dz_top;
    args[ 7 ] = (uint8_t)dz_bottom;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_trigger, args, 8, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_adv( const profile_t *pf, uint8_t *out80x7 )
{
    int pos = 0;
    while( pos < 80 )
    {
        int n = 80 - pos;
        if( n > 8 ) n = 8;
        uint8_t args[ 2 ];
        args[ 0 ] = (uint8_t)pos;
        args[ 1 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_get_adv, args, 2, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        memcpy( out80x7 + pos * 7, resp + 2, (size_t)n * 7 );
        pos += n;
    }
    return 0;
}

int proto_set_adv_chunk( const profile_t *pf, int first, const uint8_t *recs7, int count )
{
    if( first < 0 || count < 1 || count > 8 || first + count > 80 ) return -4;
    uint8_t args[ 64 ];
    args[ 0 ] = (uint8_t)first;
    args[ 1 ] = (uint8_t)count;
    args[ 2 ] = 0;
    memcpy( args + 3, recs7, (size_t)count * 7 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_adv, args, 3 + count * 7, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_adv2( const profile_t *pf, uint8_t *out80x16 )
{
    int pos = 0;
    while( pos < 80 )
    {
        int n = 80 - pos;
        if( n > 3 ) n = 3;
        uint8_t args[ 2 ];
        args[ 0 ] = (uint8_t)pos;
        args[ 1 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_get_adv2, args, 2, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        memcpy( out80x16 + pos * 16, resp + 2, (size_t)n * 16 );
        pos += n;
    }
    return 0;
}

int proto_set_adv2_chunk( const profile_t *pf, int first, const uint8_t *recs16, int count )
{
    if( first < 0 || count < 1 || count > 3 || first + count > 80 ) return -4;
    uint8_t args[ 64 ];
    args[ 0 ] = (uint8_t)first;
    args[ 1 ] = (uint8_t)count;
    args[ 2 ] = 0;
    memcpy( args + 3, recs16, (size_t)count * 16 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_adv2, args, 3 + count * 16, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_combos( const profile_t *pf, uint8_t *out16x8 )
{
    int pos = 0;
    while( pos < 16 )
    {
        int n = 16 - pos;
        if( n > 7 ) n = 7;
        uint8_t args[ 2 ];
        args[ 0 ] = (uint8_t)pos;
        args[ 1 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_get_combo, args, 2, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        memcpy( out16x8 + pos * 8, resp + 2, (size_t)n * 8 );
        pos += n;
    }
    return 0;
}

int proto_set_combo_chunk( const profile_t *pf, int first, const uint8_t *recs8, int count )
{
    if( first < 0 || count < 1 || count > 7 || first + count > 16 ) return -4;
    uint8_t args[ 64 ];
    args[ 0 ] = (uint8_t)first;
    args[ 1 ] = (uint8_t)count;
    args[ 2 ] = 0;
    memcpy( args + 3, recs8, (size_t)count * 8 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_combo, args, 3 + count * 8, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_key_curves( const profile_t *pf, uint8_t *out80 )
{
    int pos = 0;
    while( pos < 80 )
    {
        int n = 80 - pos;
        if( n > 20 ) n = 20;
        uint8_t args[ 2 ];
        args[ 0 ] = (uint8_t)pos;
        args[ 1 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_get_key_curve, args, 2, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        memcpy( out80 + pos, resp + 2, (size_t)n );
        pos += n;
    }
    return 0;
}

int proto_set_key_curve_chunk( const profile_t *pf, int first, const uint8_t *curves, int count )
{
    if( first < 0 || count < 1 || count > 20 || first + count > 80 ) return -4;
    for( int i = 0; i < count; i++ )
    {
        if( curves[ i ] > 3 ) return -4;
    }
    uint8_t args[ 64 ];
    args[ 0 ] = (uint8_t)first;
    args[ 1 ] = (uint8_t)count;
    args[ 2 ] = 0;
    memcpy( args + 3, curves, (size_t)count );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_key_curve, args, 3 + count, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_get_axes( const profile_t *pf, uint8_t *out40 )
{
    uint8_t resp[ 64 ];
    int rc = proto_xfer( pf, pf->cmd_get_axes, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    memcpy( out40, resp + 2, 40 );
    return 0;
}

int proto_set_axis( const profile_t *pf, int index, const uint8_t cfg10[ 10 ] )
{
    if( index < 0 || index > 3 ) return -4;
    uint8_t args[ 11 ];
    args[ 0 ] = (uint8_t)index;
    memcpy( args + 1, cfg10, 10 );
    uint8_t resp[ 64 ];
    int rc = proto_xfer( pf, pf->cmd_set_axis, args, 11, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_save_axes( const profile_t *pf )
{
    uint8_t resp[ 64 ];
    int rc = proto_xfer( pf, pf->cmd_save_axes, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_read_chunks( const profile_t *pf, uint32_t addr, uint8_t *out, int len )
{
    int pos = 0;
    while( pos < len )
    {
        int n = len - pos;
        if( n > pf->read_max ) n = pf->read_max;
        int got = 0;
        int rc = proto_read( pf, addr + (uint32_t)pos, n, out + pos, &got );
        if( rc != 0 ) return rc;
        if( got != n ) return -5;
        pos += n;
    }
    return 0;
}

int proto_write_flash_page( const profile_t *pf, uint32_t addr, const uint8_t page[ 256 ] )
{
    int off = 0;
    while( off < 256 )
    {
        int n = 256 - off;
        if( n > 56 ) n = 56;
        uint8_t args[ 7 + 56 ];
        args[ 0 ] = (uint8_t)( addr & 0xFF );
        args[ 1 ] = (uint8_t)( ( addr >> 8 ) & 0xFF );
        args[ 2 ] = (uint8_t)( ( addr >> 16 ) & 0xFF );
        args[ 3 ] = (uint8_t)( ( addr >> 24 ) & 0xFF );
        args[ 4 ] = (uint8_t)( off & 0xFF );
        args[ 5 ] = (uint8_t)( ( off >> 8 ) & 0xFF );
        args[ 6 ] = (uint8_t)n;
        memcpy( args + 7, page + off, (size_t)n );
        uint8_t resp[ 64 ];
        int rc = proto_xfer( pf, pf->cmd_write_flash_page, args, 7 + n, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return resp[ 1 ] == 3 ? -6 : -5;
        off += n;
    }
    return 0;
}

int proto_ota_begin( const profile_t *pf, uint32_t size, uint32_t crc, uint32_t *max_size, uint8_t *max_chunk )
{
    uint8_t args[ 8 ];
    args[ 0 ] = (uint8_t)( size & 0xFF );
    args[ 1 ] = (uint8_t)( ( size >> 8 ) & 0xFF );
    args[ 2 ] = (uint8_t)( ( size >> 16 ) & 0xFF );
    args[ 3 ] = (uint8_t)( ( size >> 24 ) & 0xFF );
    args[ 4 ] = (uint8_t)( crc & 0xFF );
    args[ 5 ] = (uint8_t)( ( crc >> 8 ) & 0xFF );
    args[ 6 ] = (uint8_t)( ( crc >> 16 ) & 0xFF );
    args[ 7 ] = (uint8_t)( ( crc >> 24 ) & 0xFF );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_ota_begin, args, 8, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( max_size )
    {
        *max_size = (uint32_t)resp[ 2 ] | ( (uint32_t)resp[ 3 ] << 8 ) |
                    ( (uint32_t)resp[ 4 ] << 16 ) | ( (uint32_t)resp[ 5 ] << 24 );
    }
    if( max_chunk ) *max_chunk = resp[ 6 ];
    return 0;
}

int proto_ota_data( const profile_t *pf, uint32_t offset, const uint8_t *data, int len )
{
    if( len < 1 || len > 56 ) return -4;
    uint8_t args[ 5 + 56 ];
    args[ 0 ] = (uint8_t)( offset & 0xFF );
    args[ 1 ] = (uint8_t)( ( offset >> 8 ) & 0xFF );
    args[ 2 ] = (uint8_t)( ( offset >> 16 ) & 0xFF );
    args[ 3 ] = (uint8_t)( ( offset >> 24 ) & 0xFF );
    args[ 4 ] = (uint8_t)len;
    memcpy( args + 5, data, (size_t)len );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_ota_data, args, 5 + len, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    uint32_t received = (uint32_t)resp[ 2 ] | ( (uint32_t)resp[ 3 ] << 8 ) |
                        ( (uint32_t)resp[ 4 ] << 16 ) | ( (uint32_t)resp[ 5 ] << 24 );
    if( received != offset + (uint32_t)len ) return -5;
    return 0;
}

int proto_ota_finish( const profile_t *pf, uint32_t *pages )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_ota_finish, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( pages )
    {
        *pages = (uint32_t)resp[ 2 ] | ( (uint32_t)resp[ 3 ] << 8 ) |
                 ( (uint32_t)resp[ 4 ] << 16 ) | ( (uint32_t)resp[ 5 ] << 24 );
    }
    return 0;
}

int proto_get_usb_poll( const profile_t *pf, int *mode, int *hs_interval, int *fs_interval, int *hz )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_get_usb_poll, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( mode ) *mode = (int)resp[ 2 ];
    if( hs_interval ) *hs_interval = (int)resp[ 3 ];
    if( fs_interval ) *fs_interval = (int)resp[ 4 ];
    if( hz ) *hz = (int)resp[ 5 ] | ( (int)resp[ 6 ] << 8 );
    return 0;
}

int proto_set_usb_poll( const profile_t *pf, int mode )
{
    if( mode < 0 || mode > 5 ) return -4;
    uint8_t args[ 1 ];
    args[ 0 ] = (uint8_t)mode;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_set_usb_poll, args, 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return resp[ 1 ] == 4 ? -4 : -5;
    if( (int)resp[ 2 ] != mode ) return -5;
    return 0;
}

int proto_live_frame( const profile_t *pf, const uint8_t *rgb80x3 )
{
    for( int first = 0; first < 80; first += 20 )
    {
        uint8_t args[ 62 ];
        args[ 0 ] = (uint8_t)first;
        args[ 1 ] = 20;
        memcpy( args + 2, rgb80x3 + first * 3, 60 );
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_live_set, args, 62, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
    }
    return 0;
}

int proto_inject_kbd( const profile_t *pf, uint8_t mods, const uint8_t bitmap[ 16 ] )
{
    uint8_t args[ 17 ];
    args[ 0 ] = mods;
    memcpy( args + 1, bitmap, 16 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_inject_kbd, args, 17, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_inject_consumer( const profile_t *pf, uint16_t consumer, uint16_t system )
{
    uint8_t args[ 4 ];
    args[ 0 ] = (uint8_t)( consumer & 0xFF );
    args[ 1 ] = (uint8_t)( consumer >> 8 );
    args[ 2 ] = (uint8_t)( system & 0xFF );
    args[ 3 ] = (uint8_t)( system >> 8 );
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_inject_consumer, args, 4, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_inject_mouse( const profile_t *pf, uint8_t buttons, int dx, int dy, int wheel )
{
    if( dx > 127 ) dx = 127; else if( dx < -127 ) dx = -127;
    if( dy > 127 ) dy = 127; else if( dy < -127 ) dy = -127;
    if( wheel > 127 ) wheel = 127; else if( wheel < -127 ) wheel = -127;
    uint8_t args[ 4 ];
    args[ 0 ] = buttons;
    args[ 1 ] = (uint8_t)(int8_t)dx;
    args[ 2 ] = (uint8_t)(int8_t)dy;
    args[ 3 ] = (uint8_t)(int8_t)wheel;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_inject_mouse, args, 4, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_macro_caps( const profile_t *pf, int *slots, int *max_steps, int *def_size, int *name_len )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_macro_caps, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( slots ) *slots = resp[ 2 ];
    if( max_steps ) *max_steps = resp[ 3 ];
    if( def_size ) *def_size = resp[ 4 ] | ( resp[ 5 ] << 8 );
    if( name_len ) *name_len = resp[ 6 ];
    return 0;
}

int proto_macro_read_slot( const profile_t *pf, int slot, int def_size, uint8_t *out )
{
    if( slot < 0 || slot > 255 || def_size < 1 || def_size > 276 || !out ) return -4;
    for( int off = 0; off < def_size; )
    {
        int n = def_size - off;
        if( n > 60 ) n = 60;
        uint8_t args[ 4 ];
        args[ 0 ] = (uint8_t)slot;
        args[ 1 ] = (uint8_t)( off & 0xFF );
        args[ 2 ] = (uint8_t)( ( off >> 8 ) & 0xFF );
        args[ 3 ] = (uint8_t)n;
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_macro_get_chunk, args, 4, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        memcpy( out + off, resp + 2, (size_t)n );
        off += n;
    }
    return 0;
}

int proto_macro_write_slot( const profile_t *pf, int slot, int def_size, const uint8_t *raw )
{
    if( slot < 0 || slot > 255 || def_size < 1 || def_size > 276 || !raw ) return -4;
    for( int off = 0; off < def_size; )
    {
        int n = def_size - off;
        if( n > 59 ) n = 59;
        uint8_t args[ 64 ];
        args[ 0 ] = (uint8_t)slot;
        args[ 1 ] = (uint8_t)( off & 0xFF );
        args[ 2 ] = (uint8_t)( ( off >> 8 ) & 0xFF );
        args[ 3 ] = (uint8_t)n;
        memcpy( args + 4, raw + off, (size_t)n );
        uint8_t resp[ 512 ];
        int rc = proto_xfer( pf, pf->cmd_macro_set_chunk, args, 4 + n, resp, pf->report_size );
        if( rc != 0 ) return rc;
        if( resp[ 1 ] != 0 ) return -5;
        off += n;
    }
    return simple_cmd( pf, pf->cmd_macro_save );
}

int proto_macro_play( const profile_t *pf, int slot )
{
    if( slot < 0 || slot > 255 ) return -4;
    uint8_t args[ 1 ];
    args[ 0 ] = (uint8_t)slot;
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_macro_play, args, 1, resp, pf->report_size );
    if( rc != 0 ) return rc;
    return resp[ 1 ] == 0 ? 0 : -5;
}

int proto_macro_stop( const profile_t *pf )
{
    return simple_cmd( pf, pf->cmd_macro_stop );
}

int proto_fullcal_start( const profile_t *pf )
{
    return simple_cmd( pf, pf->cmd_fullcal_start );
}

int proto_fullcal_finish( const profile_t *pf, int *calibrated )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_fullcal_finish, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( calibrated ) *calibrated = resp[ 2 ];
    return 0;
}

int proto_fullcal_status( const profile_t *pf, int *active, int *done, uint8_t mask[ 10 ] )
{
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, pf->cmd_get_fullcal, NULL, 0, resp, pf->report_size );
    if( rc != 0 ) return rc;
    if( resp[ 1 ] != 0 ) return -5;
    if( active ) *active = resp[ 2 ] ? 1 : 0;
    if( done ) *done = resp[ 3 ];
    if( mask ) memcpy( mask, resp + 4, 10 );
    return 0;
}

void proto_status( const profile_t *pf, dev_status_t *st )
{
    memset( st, 0, sizeof( *st ) );
    st->state = DEV_STATE_DISCONNECTED;
    st->state_name = "disconnected";
    st->bootflag = -1;

    hid_info_t info;
    if( hid_find( pf->vid, pf->pid, pf->usage_page, &info ) == 0 ||
        hid_find( pf->vid, pf->pid, 0, &info ) == 0 )
    {
        st->state = DEV_STATE_CUSTOM;
        st->state_name = "custom";
        st->connected = 1;
        snprintf( st->product, sizeof( st->product ), "%s", info.product );
        int bf = -1;
        if( proto_get_info( pf, st->info, sizeof( st->info ), &bf ) == 0 )
        {
            st->info_ok = 1;
            if( bf >= 0 )
            {
                st->has_bootflag = 1;
                st->bootflag = bf;
            }
        }
        return;
    }
    if( pf->upgrader_pid && hid_find( pf->upgrader_vid, pf->upgrader_pid, 0, &info ) == 0 )
    {
        st->state = DEV_STATE_UPGRADER;
        st->state_name = "upgrader";
        snprintf( st->product, sizeof( st->product ), "%s", info.product[ 0 ] ? info.product : pf->upgrader_name );
        return;
    }
    if( pf->stock_pid && hid_find( pf->stock_vid, pf->stock_pid, 0, &info ) == 0 )
    {
        st->state = DEV_STATE_STOCK;
        st->state_name = "stock";
        snprintf( st->product, sizeof( st->product ), "%s", info.product[ 0 ] ? info.product : pf->stock_name );
        return;
    }
}
