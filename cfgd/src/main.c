/* cfgd - local HTTP config server + web panel + JSON API for custom HID devices.
 *
 * Usage: cfgd [--port N] [--bind ADDR] [--profile PATH|ID] [--web DIR] [--no-open] [--help]
 * Serves the embedded web panel from ./web (auto-opens the default browser) and exposes a
 * profile-driven JSON API for mini-scripts (see README.md).
 */
#include "browser.h"
#include "http.h"
#ifdef _WIN32
#include "webview_win.h"
#endif
#include "json.h"
#include "profile.h"
#include "proto.h"
#include "mouse.h"
#include "macros.h"
#include "lua_engine.h"
#include "util.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <process.h>
#else
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif

#define CFGD_VERSION "0.3"

typedef struct
{
    profile_t profile;
    char profile_path[ 1024 ];
    char port[ 16 ];
    char bind[ 64 ];
    char url[ 128 ];
    char web_dir[ 1024 ];
    char scripts_dir[ 1024 ];
    int has_web_override;
    int no_open;
    volatile int stop;
} app_t;

static volatile int g_stop = 0;
char g_last_req[ 300 ];
char g_api_token[ 65 ];

#ifdef _WIN32
NTSTATUS WINAPI BCryptGenRandom( void *hAlg, unsigned char *buf, unsigned long len, unsigned long flags );
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 0x00000002u
#endif

static int token_valid( const char *s )
{
    size_t n = s ? strlen( s ) : 0;
    if( n != 32 ) return 0;
    for( size_t i = 0; i < n; i++ )
    {
        char c = s[ i ];
        if( !( ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) ) ) return 0;
    }
    return 1;
}

static void token_generate( char out[ 33 ] )
{
    unsigned char b[ 16 ];
    int ok = 0;
#ifdef _WIN32
    ok = ( BCryptGenRandom( NULL, b, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG ) == 0 );
#else
    FILE *f = fopen( "/dev/urandom", "rb" );
    if( f ) { ok = ( fread( b, 1, 16, f ) == 16 ); fclose( f ); }
#endif
    if( !ok )
    {
#ifdef _WIN32
        unsigned long long seed = now_ms( ) ^ ( (unsigned long long)_getpid( ) << 32 ) ^ 0x9E3779B97F4A7C15ULL;
#else
        unsigned long long seed = now_ms( ) ^ ( (unsigned long long)getpid( ) << 32 ) ^ 0x9E3779B97F4A7C15ULL;
#endif
        for( int i = 0; i < 16; i++ )
        {
            seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
            b[ i ] = (unsigned char)( seed >> 24 );
        }
    }
    static const char hex[] = "0123456789abcdef";
    for( int i = 0; i < 16; i++ )
    {
        out[ i * 2 ] = hex[ b[ i ] >> 4 ];
        out[ i * 2 + 1 ] = hex[ b[ i ] & 15 ];
    }
    out[ 32 ] = 0;
}

static void token_load_or_create( char *path_out, size_t path_sz )
{
    char dir[ 900 ];
    if( get_exe_dir( dir, sizeof( dir ) ) != 0 ) snprintf( dir, sizeof( dir ), "." );
    snprintf( path_out, path_sz, "%s/token.txt", dir );
    size_t len = 0;
    char *saved = read_file( path_out, &len );
    if( saved )
    {
        while( len > 0 && ( saved[ len - 1 ] == '\n' || saved[ len - 1 ] == '\r' || saved[ len - 1 ] == ' ' ) ) saved[ --len ] = 0;
        if( token_valid( saved ) )
        {
            snprintf( g_api_token, sizeof( g_api_token ), "%s", saved );
            free( saved );
            return;
        }
        free( saved );
    }
    char tok[ 33 ];
    token_generate( tok );
    snprintf( g_api_token, sizeof( g_api_token ), "%s", tok );
    char content[ 40 ];
    int n = snprintf( content, sizeof( content ), "%s\n", tok );
    write_file( path_out, content, (size_t)n );
}

#ifdef _WIN32
static LONG WINAPI crash_filter( EXCEPTION_POINTERS *ep )
{
    FILE *f = fopen( "cfgd_crash.log", "w" );
    if( f )
    {
        HMODULE base = GetModuleHandleW( NULL );
        fprintf( f, "code=0x%08lx addr=%p base=%p last_req=%s\n",
                 (unsigned long)ep->ExceptionRecord->ExceptionCode,
                 ep->ExceptionRecord->ExceptionAddress, (void *)base, g_last_req );
        void *frames[ 48 ];
        USHORT (WINAPI *rtl_capture)( ULONG, ULONG, void **, ULONG * ) =
            (USHORT (WINAPI *)( ULONG, ULONG, void **, ULONG * ))(void *)GetProcAddress(
                GetModuleHandleW( L"kernel32.dll" ), "RtlCaptureStackBackTrace" );
        USHORT n = rtl_capture ? rtl_capture( 0, 48, frames, NULL ) : 0;
        for( USHORT i = 0; i < n; i++ )
        {
            fprintf( f, "%p rel=%llx\n", frames[ i ],
                     (unsigned long long)( (char *)frames[ i ] - (char *)base ) );
        }
        fclose( f );
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
static BOOL WINAPI ctrl_handler( DWORD type )
{
    (void)type;
    g_stop = 1;
    return TRUE;
}
#else
static void sig_handler( int sig )
{
    (void)sig;
    g_stop = 1;
}
#endif

/* ---------- small helpers ---------- */

static const jval_t *body_json( http_req_t *r )
{
    if( r->body_len == 0 ) return json_parse( "{}" );
    return json_parse( r->body );
}

static const char *proto_err_text( int rc )
{
    switch( rc )
    {
        case 0: return "ok";
        case -1: return "device not found";
        case -2: return "device timeout";
        case -3: return "device write failed";
        case -4: return "bad arguments";
        case -5: return "device returned error status";
        case -6: return "echo mismatch";
        default: return "device error";
    }
}

static void reply_proto_fail( http_req_t *r, int rc )
{
    int status = 502;
    if( rc == -1 ) status = 404;
    else if( rc == -4 ) status = 400;
    http_reply_error( r, status, proto_err_text( rc ) );
}

static void check_single_payload( http_req_t *r, const jval_t *j, const char *key, uint8_t *out, int *n, int maxn )
{
    const jval_t *v = j_get( j, key );
    if( !v || j_type( v ) == J_NULL )
    {
        *n = 0;
        return;
    }
    if( j_type( v ) != J_STR )
    {
        *n = -1;
        return;
    }
    int k = hex2bytes( j_str( v, "" ), out, maxn );
    *n = k;
}

/* ---------- API handlers ---------- */

static void api_profile( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    http_reply_json( r, 200, app->profile.raw ? app->profile.raw : "{}" );
}

static void api_status( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    dev_status_t st;
    proto_status( pf, &st );
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"server\":\"cfgd " CFGD_VERSION "\",\"profile\":{\"id\":" );
    sb_put_json_str( &j, pf->id );
    sb_puts( &j, ",\"name\":" );
    sb_put_json_str( &j, pf->name );
    sb_puts( &j, ",\"description\":" );
    sb_put_json_str( &j, pf->description );
    sb_puts( &j, "},\"device\":{\"state\":" );
    sb_put_json_str( &j, st.state_name );
    sb_printf( &j, ",\"connected\":%s,\"product\":", st.connected ? "true" : "false" );
    sb_put_json_str( &j, st.product );
    sb_puts( &j, ",\"info_ok\":" );
    sb_puts( &j, st.info_ok ? "true" : "false" );
    sb_puts( &j, ",\"info\":" );
    sb_put_json_str( &j, st.info );
    if( st.has_bootflag && st.bootflag >= 0 )
    {
        sb_printf( &j, ",\"has_bootflag\":true,\"bootflag\":%d", st.bootflag );
    }
    else
    {
        sb_puts( &j, ",\"has_bootflag\":false,\"bootflag\":null" );
    }
    sb_puts( &j, "},\"related\":{\"upgrader\":{\"pid\":" );
    char pidbuf[ 16 ];
    snprintf( pidbuf, sizeof( pidbuf ), "0x%04X", pf->upgrader_pid );
    sb_put_json_str( &j, pidbuf );
    sb_puts( &j, ",\"name\":" );
    sb_put_json_str( &j, pf->upgrader_name );
    sb_puts( &j, "},\"stock\":{\"pid\":" );
    snprintf( pidbuf, sizeof( pidbuf ), "0x%04X", pf->stock_pid );
    sb_put_json_str( &j, pidbuf );
    sb_puts( &j, ",\"name\":" );
    sb_put_json_str( &j, pf->stock_name );
    sb_puts( &j, "}},\"endpoints\":[\"/api/status\",\"/api/info\",\"/api/profile\",\"/api/ping\","
                 "\"/api/read\",\"/api/raw\",\"/api/reboot\",\"/api/enter_boot\","
                 "\"/api/keys/state\",\"/api/keys/config\",\"/api/keys/calibrate\",\"/api/keys/reset\","
                 "\"/api/keys/save\",\"/api/keymap\",\"/api/macros\",\"/api/macro\"," 
                 "\"/api/macro/play\",\"/api/macro/stop\"],"
                 "\"auth\":\"header X-CFGD-Token: <token> or ?token=<token> (token.txt next to cfgd.exe)\"}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_info( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    char info[ 128 ];
    int bf = -1;
    int rc = proto_get_info( pf, info, sizeof( info ), &bf );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"info\":" );
    sb_put_json_str( &j, info );
    if( bf >= 0 ) sb_printf( &j, ",\"bootflag\":%d}", bf );
    else sb_puts( &j, ",\"bootflag\":null}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_ping( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j )
    {
        http_reply_error( r, 400, "invalid JSON body" );
        return;
    }
    uint8_t data[ 512 ];
    int n = 0;
    if( j_get( j, "data" ) )
    {
        check_single_payload( r, j, "data", data, &n, (int)sizeof( data ) );
        if( n < 0 )
        {
            json_free( (jval_t *)j );
            http_reply_error( r, 400, "'data' must be a hex string" );
            return;
        }
    }
    else
    {
        static const uint8_t def[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77 };
        memcpy( data, def, sizeof( def ) );
        n = (int)sizeof( def );
    }
    json_free( (jval_t *)j );
    uint8_t out[ 512 ];
    int out_n = 0;
    int rc = proto_ping( pf, data, n, out, &out_n );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    char hex[ 1025 ];
    bytes2hex( out, out_n, hex );
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"len\":%d,\"data\":\"%s\"}", out_n, hex );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_read( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j )
    {
        http_reply_error( r, 400, "invalid JSON body" );
        return;
    }
    uint32_t addr = 0;
    const jval_t *ja = j_get( j, "addr" );
    if( j_type( ja ) == J_STR )
    {
        if( parse_u32( j_str( ja, "" ), &addr ) != 0 )
        {
            json_free( (jval_t *)j );
            http_reply_error( r, 400, "bad 'addr'" );
            return;
        }
    }
    else if( j_type( ja ) == J_NUM )
    {
        addr = (uint32_t)j_int( ja, 0 );
    }
    else
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "missing 'addr'" );
        return;
    }
    int len = (int)j_int( j_get( j, "len" ), 16 );
    json_free( (jval_t *)j );
    if( len < 1 || len > pf->read_max )
    {
        char msg[ 96 ];
        snprintf( msg, sizeof( msg ), "'len' must be 1..%d", pf->read_max );
        http_reply_error( r, 400, msg );
        return;
    }
    uint8_t data[ 512 ];
    int got = 0;
    int rc = proto_read( pf, addr, len, data, &got );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    char hex[ 1025 ];
    bytes2hex( data, got, hex );
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"addr\":\"0x%08X\",\"len\":%d,\"data\":\"%s\"}", addr, got, hex );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_raw( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j )
    {
        http_reply_error( r, 400, "invalid JSON body" );
        return;
    }
    const jval_t *jc = j_get( j, "cmd" );
    if( !jc )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "missing 'cmd'" );
        return;
    }
    uint32_t cmd = 0;
    if( j_type( jc ) == J_STR )
    {
        if( parse_u32( j_str( jc, "" ), &cmd ) != 0 || cmd > 255 )
        {
            json_free( (jval_t *)j );
            http_reply_error( r, 400, "bad 'cmd'" );
            return;
        }
    }
    else
    {
        long long c = j_int( jc, -1 );
        if( c < 0 || c > 255 )
        {
            json_free( (jval_t *)j );
            http_reply_error( r, 400, "bad 'cmd'" );
            return;
        }
        cmd = (uint32_t)c;
    }
    uint8_t args[ 512 ];
    int args_n = 0;
    check_single_payload( r, j, "data", args, &args_n, (int)sizeof( args ) );
    json_free( (jval_t *)j );
    if( args_n < 0 || args_n > pf->report_size - 1 )
    {
        http_reply_error( r, 400, "'data' must be a hex string (fits in one report)" );
        return;
    }
    uint8_t resp[ 512 ];
    int rc = proto_xfer( pf, (uint8_t)cmd, args, args_n, resp, pf->report_size );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    char hex[ 1025 ];
    bytes2hex( resp, pf->report_size, hex );
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"cmd\":%u,\"reply\":\"%s\"}", (unsigned)cmd, hex );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_enter_boot( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int rc = proto_enter_boot( &app->profile );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    http_reply_json( r, 200, "{\"ok\":true,\"note\":\"device resets into native Upgrader (trial flag set)\"}" );
}

static void api_reboot( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int rc = proto_reboot( &app->profile );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    http_reply_json( r, 200, "{\"ok\":true,\"note\":\"device resets\"}" );
}

/* ---------- sensor / key engine / keymap API ---------- */

static int qparam( const char *query, const char *key, char *out, size_t out_sz )
{
    size_t klen = strlen( key );
    const char *p = query;
    while( p && *p )
    {
        const char *amp = strchr( p, '&' );
        size_t len = amp ? (size_t)( amp - p ) : strlen( p );
        if( len > klen && strncmp( p, key, klen ) == 0 && p[ klen ] == '=' )
        {
            size_t vlen = len - klen - 1;
            if( vlen >= out_sz ) vlen = out_sz - 1;
            memcpy( out, p + klen + 1, vlen );
            out[ vlen ] = '\0';
            return 0;
        }
        p = amp ? amp + 1 : NULL;
    }
    return -1;
}

static void api_keys_state( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    uint16_t depths[ 80 ];
    uint16_t values[ 80 ];
    int rc = proto_get_u16_array( pf, pf->cmd_get_depth, depths, 80 );
    if( rc == 0 ) rc = proto_get_u16_array( pf, pf->cmd_get_sensor, values, 80 );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    int calibrated = 0, settings_ok = 0, mode = 0, leds = 0;
    uint32_t scans = 0;
    proto_get_key_state( pf, &calibrated, &settings_ok, &scans, &mode, &leds );
    sb_t j;
    sb_init( &j );
    sb_printf( &j, "{\"ok\":true,\"calibrated\":%s,\"settings_ok\":%s,\"mode\":%d,\"leds\":%d,\"scans\":%u,\"depths\":[",
               calibrated ? "true" : "false", settings_ok ? "true" : "false", mode, leds, (unsigned)scans );
    for( int i = 0; i < 80; i++ ) sb_printf( &j, "%s%u", i ? "," : "", (unsigned)depths[ i ] );
    sb_puts( &j, "],\"values\":[" );
    for( int i = 0; i < 80; i++ ) sb_printf( &j, "%s%u", i ? "," : "", (unsigned)values[ i ] );
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_keys_config_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    uint16_t acts[ 80 ], rels[ 80 ], ranges[ 80 ];
    uint8_t trg[ 80 * 5 ], adv[ 80 * 7 ], adv2[ 80 * 16 ], curves[ 80 ];
    int rc = proto_get_keycfg( pf, 0, 80, acts, rels, ranges );
    if( rc == 0 ) rc = proto_get_trigger( pf, trg );
    if( rc == 0 ) rc = proto_get_adv( pf, adv );
    if( rc == 0 ) rc = proto_get_adv2( pf, adv2 );
    if( rc == 0 ) rc = proto_get_key_curves( pf, curves );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"defaults\":{\"act\":416,\"rel\":149,\"range\":1850,\"curve\":0,\"mode\":0,\"rt_down\":30,\"rt_up\":30,\"dz_top\":0,\"dz_bottom\":0},\"keys\":[" );
    for( int i = 0; i < 80; i++ )
    {
        const uint8_t *t = trg + i * 5;
        const uint8_t *a = adv + i * 7;
        const uint8_t *e = adv2 + i * 16;
        sb_printf( &j,
                   "%s{\"index\":%d,\"act\":%u,\"rel\":%u,\"range\":%u,\"curve\":%u,\"mode\":%u,\"rt_down\":%u,\"rt_up\":%u,\"dz_top\":%u,\"dz_bottom\":%u,"
                   "\"adv_type\":%u,\"adv_partner\":%u,\"adv_mode\":%u,\"adv_hold\":[%u,%u],\"adv_time\":%u,"
                   "\"adv_dks_thr\":[%u,%u,%u,%u],"
                   "\"adv_dks_actions\":[[%u,%u],[%u,%u],[%u,%u],[%u,%u]],"
                   "\"adv_tap2\":[%u,%u],\"adv_tap3\":[%u,%u]}",
                   i ? "," : "", i,
                   (unsigned)acts[ i ], (unsigned)rels[ i ], (unsigned)ranges[ i ], curves[ i ],
                   t[ 0 ], t[ 1 ], t[ 2 ], t[ 3 ], t[ 4 ],
                   a[ 0 ], a[ 1 ], a[ 2 ], a[ 4 ], a[ 5 ], (unsigned)a[ 6 ] * 10u,
                   e[ 0 ], e[ 1 ], e[ 2 ], e[ 3 ],
                   e[ 4 ], e[ 5 ], e[ 6 ], e[ 7 ], e[ 8 ], e[ 9 ], e[ 10 ], e[ 11 ],
                   e[ 12 ], e[ 13 ], e[ 14 ], e[ 15 ] );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_keys_config_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j )
    {
        http_reply_error( r, 400, "invalid JSON body" );
        return;
    }
    /* accept {"index":N,"act":..,"rel":..,"range":..} or {"items":[{...},...]} */
    const jval_t *items = j_get( j, "items" );
    int n = items ? j_len( items ) : 1;
    if( n < 1 || n > 80 )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "nothing to update" );
        return;
    }
    uint8_t all_trg[ 80 * 5 ], all_adv[ 80 * 7 ], all_adv2[ 80 * 16 ];
    int trg_loaded = 0, adv_loaded = 0, adv2_loaded = 0;
    int need_adv = 0, need_adv2 = 0;
    for( int k = 0; k < n; k++ )
    {
        const jval_t *it = items ? j_at( items, k ) : j;
        if( j_get( it, "adv_type" ) || j_get( it, "adv_partner" ) || j_get( it, "adv_mode" ) ||
            j_get( it, "adv_hold" ) || j_get( it, "adv_time" ) ) need_adv = 1;
        if( j_get( it, "adv_dks_thr" ) || j_get( it, "adv_dks_actions" ) ||
            j_get( it, "adv_tap2" ) || j_get( it, "adv_tap3" ) ) need_adv2 = 1;
    }
    int rc = 0;
    for( int k = 0; k < n && rc == 0; k++ )
    {
        const jval_t *it = items ? j_at( items, k ) : j;
        int index = (int)j_int( j_get( it, "index" ), k );
        if( index < 0 || index > 79 )
        {
            rc = -4;
            break;
        }
        uint16_t cur_act = 416, cur_rel = 149, cur_range = 1850;
        int has_trig = j_get( it, "mode" ) || j_get( it, "rt_down" ) || j_get( it, "rt_up" ) ||
                       j_get( it, "dz_top" ) || j_get( it, "dz_bottom" );
        int has_adv = j_get( it, "adv_type" ) || j_get( it, "adv_partner" ) || j_get( it, "adv_mode" ) ||
                      j_get( it, "adv_hold" ) || j_get( it, "adv_time" );
        int has_adv2 = j_get( it, "adv_dks_thr" ) || j_get( it, "adv_dks_actions" ) ||
                       j_get( it, "adv_tap2" ) || j_get( it, "adv_tap3" );
        rc = proto_get_keycfg( pf, index, 1, &cur_act, &cur_rel, &cur_range );
        if( rc != 0 ) break;
        if( j_get( it, "act" ) ) cur_act = (uint16_t)j_int( j_get( it, "act" ), cur_act );
        if( j_get( it, "rel" ) ) cur_rel = (uint16_t)j_int( j_get( it, "rel" ), cur_rel );
        if( j_get( it, "range" ) ) cur_range = (uint16_t)j_int( j_get( it, "range" ), cur_range );
        rc = proto_set_keycfg_one( pf, index, cur_act, cur_rel, cur_range );
        if( rc != 0 ) break;
        if( has_trig )
        {
            if( !trg_loaded ) { rc = proto_get_trigger( pf, all_trg ); if( rc != 0 ) break; trg_loaded = 1; }
            uint8_t *t = all_trg + index * 5;
            if( j_get( it, "mode" ) ) t[ 0 ] = (uint8_t)j_int( j_get( it, "mode" ), t[ 0 ] );
            if( j_get( it, "rt_down" ) ) t[ 1 ] = (uint8_t)j_int( j_get( it, "rt_down" ), t[ 1 ] );
            if( j_get( it, "rt_up" ) ) t[ 2 ] = (uint8_t)j_int( j_get( it, "rt_up" ), t[ 2 ] );
            if( j_get( it, "dz_top" ) ) t[ 3 ] = (uint8_t)j_int( j_get( it, "dz_top" ), t[ 3 ] );
            if( j_get( it, "dz_bottom" ) ) t[ 4 ] = (uint8_t)j_int( j_get( it, "dz_bottom" ), t[ 4 ] );
            rc = proto_set_trigger_one( pf, index, t[ 0 ], t[ 1 ], t[ 2 ], t[ 3 ], t[ 4 ] );
            if( rc != 0 ) break;
        }
        if( has_adv )
        {
            if( !adv_loaded ) { if( need_adv ) { rc = proto_get_adv( pf, all_adv ); if( rc != 0 ) break; adv_loaded = 1; } }
            uint8_t *a = all_adv + index * 7;
            if( j_get( it, "adv_type" ) ) a[ 0 ] = (uint8_t)j_int( j_get( it, "adv_type" ), a[ 0 ] );
            if( j_get( it, "adv_partner" ) ) a[ 1 ] = (uint8_t)j_int( j_get( it, "adv_partner" ), a[ 1 ] );
            if( j_get( it, "adv_mode" ) ) a[ 2 ] = (uint8_t)j_int( j_get( it, "adv_mode" ), a[ 2 ] );
            const jval_t *ah = j_get( it, "adv_hold" );
            if( ah && j_type( ah ) == J_ARR && j_len( ah ) >= 2 )
            {
                a[ 3 ] = 0x10;
                a[ 4 ] = (uint8_t)j_int( j_at( ah, 0 ), 0 );
                a[ 5 ] = (uint8_t)j_int( j_at( ah, 1 ), 0 );
            }
            if( j_get( it, "adv_time" ) )
            {
                long long ms = j_int( j_get( it, "adv_time" ), 200 );
                long long u = ( ms + 5 ) / 10;
                if( u < 1 ) u = 1;
                if( u > 255 ) u = 255;
                a[ 6 ] = (uint8_t)u;
            }
            rc = proto_set_adv_chunk( pf, index, a, 1 );
            if( rc != 0 ) break;
        }
        if( has_adv2 )
        {
            if( !adv2_loaded ) { if( need_adv2 ) { rc = proto_get_adv2( pf, all_adv2 ); if( rc != 0 ) break; adv2_loaded = 1; } }
            uint8_t *e = all_adv2 + index * 16;
            const jval_t *dt = j_get( it, "adv_dks_thr" );
            if( dt && j_type( dt ) == J_ARR )
            {
                int m = j_len( dt );
                if( m > 4 ) m = 4;
                for( int s = 0; s < m; s++ )
                {
                    long long v = j_int( j_at( dt, s ), e[ s ] );
                    if( v < 0 ) v = 0;
                    if( v > 40 ) v = 40;
                    e[ s ] = (uint8_t)v;
                }
            }
            const jval_t *da = j_get( it, "adv_dks_actions" );
            if( da && j_type( da ) == J_ARR )
            {
                int m = j_len( da );
                if( m > 4 ) m = 4;
                for( int s = 0; s < m; s++ )
                {
                    const jval_t *pair = j_at( da, s );
                    if( !pair || j_type( pair ) != J_ARR || j_len( pair ) < 2 ) continue;
                    long long md = j_int( j_at( pair, 0 ), 0 );
                    long long us = j_int( j_at( pair, 1 ), 0 );
                    if( md < 0 ) md = 0; if( md > 255 ) md = 255;
                    if( us < 0 ) us = 0; if( us > 255 ) us = 255;
                    e[ 4 + 2 * s ] = (uint8_t)md;
                    e[ 5 + 2 * s ] = (uint8_t)us;
                }
            }
            const jval_t *tp = j_get( it, "adv_tap2" );
            if( tp && j_type( tp ) == J_ARR && j_len( tp ) >= 2 )
            {
                e[ 12 ] = (uint8_t)j_int( j_at( tp, 0 ), 0 );
                e[ 13 ] = (uint8_t)j_int( j_at( tp, 1 ), 0 );
            }
            tp = j_get( it, "adv_tap3" );
            if( tp && j_type( tp ) == J_ARR && j_len( tp ) >= 2 )
            {
                e[ 14 ] = (uint8_t)j_int( j_at( tp, 0 ), 0 );
                e[ 15 ] = (uint8_t)j_int( j_at( tp, 1 ), 0 );
            }
            rc = proto_set_adv2_chunk( pf, index, e, 1 );
            if( rc != 0 ) break;
        }
        if( j_get( it, "curve" ) )
        {
            long long cv = j_int( j_get( it, "curve" ), 0 );
            if( cv < 0 || cv > 3 ) { rc = -4; break; }
            uint8_t c = (uint8_t)cv;
            rc = proto_set_key_curve_chunk( pf, index, &c, 1 );
            if( rc != 0 ) break;
        }
    }
    json_free( (jval_t *)j );
    if( rc == 0 ) rc = proto_cmd_save( pf );
    if( rc != 0 )
    {
        reply_proto_fail( r, rc );
        return;
    }
    http_reply_json( r, 200, "{\"ok\":true,\"saved\":true}" );
}

static void api_keys_calibrate( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int rc = proto_cmd_recalibrate( &app->profile );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true,\"note\":\"baseline calibration restarted (keep keys released ~10 ms)\"}" );
}

static void api_keys_reset( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int rc = proto_cmd_reset( &app->profile );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true,\"note\":\"stock defaults restored and saved\"}" );
}

/* ---------- guided full-travel calibration ---------- */
static void api_fullcal_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int active = 0, done = 0;
    uint8_t mask[ 10 ];
    int rc = proto_fullcal_status( &app->profile, &active, &done, mask );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t j;
    sb_init( &j );
    sb_printf( &j, "{\"ok\":true,\"active\":%s,\"done\":%d,\"keys\":[", active ? "true" : "false", done );
    for( int i = 0; i < 80; i++ )
    {
        int on = ( mask[ i >> 3 ] >> ( i & 7 ) ) & 1;
        sb_printf( &j, "%s%d", i ? "," : "", on );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_fullcal_start( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int rc = proto_fullcal_start( &app->profile );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true,\"active\":true}" );
}

static void api_fullcal_finish( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int calibrated = 0;
    int rc = proto_fullcal_finish( &app->profile, &calibrated );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"calibrated\":%d,\"saved\":true}", calibrated );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_keymap_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    char ls[ 16 ];
    int layer = 0;
    if( qparam( r->query, "layer", ls, sizeof( ls ) ) == 0 )
    {
        uint32_t v = 0;
        if( parse_u32( ls, &v ) != 0 || v > 3 )
        {
            http_reply_error( r, 400, "bad 'layer' (0..3)" );
            return;
        }
        layer = (int)v;
    }
    uint8_t map[ 80 * 3 ];
    int rc = proto_get_keymap( pf, layer, map );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t j;
    sb_init( &j );
    sb_printf( &j, "{\"ok\":true,\"layer\":%d,\"actions\":[", layer );
    for( int i = 0; i < 80; i++ )
    {
        sb_printf( &j, "%s[%u,%u,%u]", i ? "," : "", map[ i * 3 ], map[ i * 3 + 1 ], map[ i * 3 + 2 ] );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_keymap_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j )
    {
        http_reply_error( r, 400, "invalid JSON body" );
        return;
    }
    int layer = (int)j_int( j_get( j, "layer" ), 0 );
    int first = (int)j_int( j_get( j, "first" ), 0 );
    const jval_t *acts = j_get( j, "actions" );
    int n = j_len( acts );
    if( layer < 0 || layer > 3 || first < 0 || n < 1 || first + n > 80 )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "bad layer/first/actions" );
        return;
    }
    uint8_t buf[ 80 * 3 ];
    for( int i = 0; i < n; i++ )
    {
        const jval_t *a = j_at( acts, i );
        buf[ i * 3 + 0 ] = (uint8_t)j_int( j_at( a, 0 ), 0 );
        buf[ i * 3 + 1 ] = (uint8_t)j_int( j_at( a, 1 ), 0 );
        buf[ i * 3 + 2 ] = (uint8_t)j_int( j_at( a, 2 ), 0 );
    }
    int rc = 0;
    for( int pos = 0; pos < n && rc == 0; pos += 20 )
    {
        int c = n - pos;
        if( c > 20 ) c = 20;
        rc = proto_set_keymap_chunk( pf, layer, first + pos, buf + pos * 3, c );
    }
    json_free( (jval_t *)j );
    if( rc == 0 ) rc = proto_cmd_save( pf );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true,\"saved\":true}" );
}

/* ---------- Lua lighting scripts API ---------- */
static int script_name_ok( const char *name )
{
    if( !name || !name[ 0 ] || strlen( name ) > 48 ) return 0;
    for( const char *p = name; *p; p++ )
    {
        char c = *p;
        if( !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) ||
               ( c >= '0' && c <= '9' ) || c == '_' || c == '-' ) ) return 0;
    }
    return 1;
}

static int cmp_str( const void *a, const void *b )
{
    return strcmp( *(const char * const *)a, *(const char * const *)b );
}

static void api_scripts_list( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    char *names[ 128 ];
    int n = 0;
#ifdef _WIN32
    char pat[ 1200 ];
    snprintf( pat, sizeof( pat ), "%s\\*.lua", app->scripts_dir );
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA( pat, &fd );
    if( h != INVALID_HANDLE_VALUE )
    {
        do
        {
            if( fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ) continue;
            char nm[ 64 ];
            snprintf( nm, sizeof( nm ), "%s", fd.cFileName );
            char *dot = strrchr( nm, '.' );
            if( dot ) *dot = 0;
            if( script_name_ok( nm ) && n < 128 ) names[ n++ ] = _strdup( nm );
        } while( FindNextFileA( h, &fd ) );
        FindClose( h );
    }
#else
    char dirp[ 1200 ];
    snprintf( dirp, sizeof( dirp ), "%s", app->scripts_dir );
    DIR *d = opendir( dirp );
    if( d )
    {
        struct dirent *de;
        while( ( de = readdir( d ) ) != NULL )
        {
            size_t l = strlen( de->d_name );
            if( l < 5 || strcmp( de->d_name + l - 4, ".lua" ) != 0 ) continue;
            char nm[ 64 ];
            snprintf( nm, sizeof( nm ), "%.*s", (int)( l - 4 ), de->d_name );
            if( script_name_ok( nm ) && n < 128 ) names[ n++ ] = strdup( nm );
        }
        closedir( d );
    }
#endif
    if( n > 1 ) qsort( names, (size_t)n, sizeof( names[ 0 ] ), cmp_str );
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"scripts\":[" );
    for( int i = 0; i < n; i++ )
    {
        if( i ) sb_puts( &j, "," );
        sb_put_json_str( &j, names[ i ] );
        free( names[ i ] );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_script_file_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    char name[ 80 ];
    if( qparam( r->query, "name", name, sizeof( name ) ) != 0 || !script_name_ok( name ) )
    {
        http_reply_error( r, 400, "bad 'name'" );
        return;
    }
    char path[ 1300 ];
    snprintf( path, sizeof( path ), "%s/%s.lua", app->scripts_dir, name );
    size_t len = 0;
    char *src = read_file( path, &len );
    if( !src ) { http_reply_error( r, 404, "script not found" ); return; }
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"name\":" );
    sb_put_json_str( &j, name );
    sb_puts( &j, ",\"source\":" );
    sb_put_json_str( &j, src );
    sb_puts( &j, "}" );
    free( src );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_script_file_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    const char *name = j_str( j_get( j, "name" ), "" );
    const char *src = j_str( j_get( j, "source" ), NULL );
    if( !script_name_ok( name ) || !src )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "need 'name' ([a-zA-Z0-9_-]) and 'source'" );
        return;
    }
    size_t len = strlen( src );
    if( len > 256 * 1024 )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "script too large (max 256 KB)" );
        return;
    }
#ifdef _WIN32
    _mkdir( app->scripts_dir );
#else
    mkdir( app->scripts_dir, 0755 );
#endif
    char path[ 1300 ];
    snprintf( path, sizeof( path ), "%s/%s.lua", app->scripts_dir, name );
    int rc = write_file( path, src, len );
    json_free( (jval_t *)j );
    if( rc != 0 ) { http_reply_error( r, 500, "cannot write script file" ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_script_params( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    const char *name = j_str( j_get( j, "name" ), "" );
    if( !script_name_ok( name ) ) { json_free( (jval_t *)j ); http_reply_error( r, 400, "bad 'name'" ); return; }
    script_param_def_t defs[ SCRIPT_MAX_PARAMS ];
    char err[ 300];
    int n = lua_script_params( app->scripts_dir, name, defs, SCRIPT_MAX_PARAMS, err, sizeof( err ) );
    json_free( (jval_t *)j );
    if( n < 0 )
    {
        sb_t b; sb_init( &b );
        sb_puts( &b, "{\"ok\":false,\"error\":" ); sb_put_json_str( &b, err ); sb_puts( &b, "}" );
        http_reply_json( r, 200, b.p ); sb_free( &b );
        return;
    }
    sb_t b;
    sb_init( &b );
    sb_puts( &b, "{\"ok\":true,\"params\":[" );
    for( int i = 0; i < n; i++ )
    {
        if( i ) sb_puts( &b, "," );
        sb_puts( &b, "{\"name\":" ); sb_put_json_str( &b, defs[ i ].name );
        sb_puts( &b, ",\"label\":" ); sb_put_json_str( &b, defs[ i ].label );
        sb_printf( &b, ",\"min\":%g,\"max\":%g,\"def\":%g,\"step\":%g}",
                   defs[ i ].min, defs[ i ].max, defs[ i ].def, defs[ i ].step );
    }
    sb_puts( &b, "]}" );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_script_run( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    const char *name_j = j_str( j_get( j, "name" ), "" );
    if( !script_name_ok( name_j ) ) { json_free( (jval_t *)j ); http_reply_error( r, 400, "bad 'name'" ); return; }
    char name[ 64 ];
    snprintf( name, sizeof( name ), "%s", name_j );
    script_param_val_t vals[ SCRIPT_MAX_PARAMS ];
    int nvals = 0;
    const jval_t *p = j_get( j, "params" );
    if( p && j_type( p ) == J_OBJ )
    {
        int n = j_len( p );
        for( int i = 0; i < n && nvals < SCRIPT_MAX_PARAMS; i++ )
        {
            const char *k = j_key( p, i );
            if( !k ) continue;
            snprintf( vals[ nvals ].name, sizeof( vals[ nvals ].name ), "%s", k );
            vals[ nvals ].value = j_num( j_get( p, k ), 0.0 );
            nvals++;
        }
    }
    char err[ 400 ];
    int rc = lua_engine_start( &app->profile, app->scripts_dir, name, vals, nvals, err, sizeof( err ) );
    json_free( (jval_t *)j );
    if( rc != 0 )
    {
        sb_t b; sb_init( &b );
        sb_puts( &b, "{\"ok\":false,\"error\":" ); sb_put_json_str( &b, err ); sb_puts( &b, "}" );
        http_reply_json( r, 200, b.p ); sb_free( &b );
        return;
    }
    sb_t b;
    sb_init( &b );
    sb_puts( &b, "{\"ok\":true,\"running\":true,\"name\":" ); sb_put_json_str( &b, name ); sb_puts( &b, "}" );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_script_stop( http_req_t *r )
{
    lua_engine_stop( );
    http_reply_json( r, 200, "{\"ok\":true,\"running\":false}" );
}

static void api_script_status( http_req_t *r )
{
    char name[ 80 ], err[ 300 ];
    int running = 0;
    double fps = 0;
    lua_engine_status( name, sizeof( name ), &running, &fps, err, sizeof( err ) );
    sb_t b;
    sb_init( &b );
    sb_puts( &b, "{\"ok\":true,\"running\":" );
    sb_puts( &b, running ? "true" : "false" );
    sb_puts( &b, ",\"name\":" ); sb_put_json_str( &b, name );
    sb_puts( &b, ",\"fps\":" ); sb_printf( &b, "%g", fps );
    sb_puts( &b, ",\"error\":" ); sb_put_json_str( &b, err );
    sb_puts( &b, "}" );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

/* ---------- host HID injection API (keyboard / consumer / mouse) ---------- */
static void api_inject_kbd( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    uint8_t mods = (uint8_t)j_int( j_get( j, "mods" ), 0 );
    uint8_t bitmap[ 16 ];
    memset( bitmap, 0, sizeof( bitmap ) );
    const jval_t *keys = j_get( j, "keys" );
    if( keys && j_type( keys ) == J_ARR )
    {
        int n = j_len( keys );
        for( int i = 0; i < n; i++ )
        {
            int u = (int)j_int( j_at( keys, i ), -1 );
            if( u >= 1 && u < 128 ) bitmap[ u >> 3 ] |= (uint8_t)( 1u << ( u & 7 ) );
        }
    }
    json_free( (jval_t *)j );
    int rc = proto_inject_kbd( &app->profile, mods, bitmap );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_inject_consumer( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int usage = (int)j_int( j_get( j, "usage" ), 0 );
    int system = (int)j_int( j_get( j, "system" ), 0 );
    json_free( (jval_t *)j );
    int rc = proto_inject_consumer( &app->profile, (uint16_t)usage, (uint16_t)system );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_inject_mouse( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int buttons = (int)j_int( j_get( j, "buttons" ), -1 );
    int dx = (int)j_int( j_get( j, "dx" ), 0 );
    int dy = (int)j_int( j_get( j, "dy" ), 0 );
    int wheel = (int)j_int( j_get( j, "wheel" ), 0 );
    json_free( (jval_t *)j );
    int btn = buttons < 0 ? 0 : buttons;
    int rc = 0;
    int guard = 0;
    do
    {
        int sx = dx > 127 ? 127 : ( dx < -127 ? -127 : dx );
        int sy = dy > 127 ? 127 : ( dy < -127 ? -127 : dy );
        int sw = wheel > 127 ? 127 : ( wheel < -127 ? -127 : wheel );
        rc = proto_inject_mouse( &app->profile, (uint8_t)btn, sx, sy, sw );
        if( rc != 0 ) break;
        dx -= sx; dy -= sy; wheel -= sw;
        guard++;
    } while( guard < 200 && ( dx || dy || wheel ) );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

/* ---------- onboard keyboard macros API (8 slots, 32 steps, 276-byte packed defs) ---------- */
static int macro_get_caps( const profile_t *pf, int *slots, int *max_steps, int *def_size, int *name_len )
{
    int rc = proto_macro_caps( pf, slots, max_steps, def_size, name_len );
    if( rc != 0 ) return rc;
    if( *slots < 1 || *slots > 16 || *max_steps < 1 || *max_steps > CFGD_MACRO_MAX_STEPS ||
        *def_size != CFGD_MACRO_DEF_SIZE || *name_len < 1 || *name_len > CFGD_MACRO_NAME_LEN )
    {
        return -100;
    }
    return 0;
}

static void macro_reply_fail( http_req_t *r, int rc )
{
    if( rc == -100 ) http_reply_error( r, 502, "unsupported keyboard macro format" );
    else reply_proto_fail( r, rc );
}

static void api_macros_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    int slots = 0, max_steps = 0, def_size = 0, name_len = 0;
    int rc = macro_get_caps( pf, &slots, &max_steps, &def_size, &name_len );
    if( rc != 0 ) { macro_reply_fail( r, rc ); return; }
    uint8_t raw[ CFGD_MACRO_DEF_SIZE ];
    sb_t j;
    sb_init( &j );
    sb_printf( &j, "{\"ok\":true,\"caps\":{\"slots\":%d,\"max_steps\":%d,\"def_size\":%d,\"name_len\":%d},\"slots\":[",
               slots, max_steps, def_size, name_len );
    for( int slot = 0; slot < slots; slot++ )
    {
        rc = proto_macro_read_slot( pf, slot, def_size, raw );
        if( rc != 0 ) break;
        if( slot ) sb_puts( &j, "," );
        macro_append_slot_json( &j, slot, raw, max_steps, name_len );
    }
    if( rc != 0 )
    {
        sb_free( &j );
        macro_reply_fail( r, rc );
        return;
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_macro_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int slot = (int)j_int( j_get( j, "slot" ), -1 );
    const char *name = j_str( j_get( j, "name" ), "" );
    const jval_t *steps = j_get( j, "steps" );
    int slots = 0, max_steps = 0, def_size = 0, name_len = 0;
    int rc = 0;
    uint8_t raw[ CFGD_MACRO_DEF_SIZE ];
    char err[ 160 ];
    err[ 0 ] = 0;
    rc = macro_get_caps( pf, &slots, &max_steps, &def_size, &name_len );
    if( rc == 0 && ( slot < 0 || slot >= slots ) )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "bad 'slot'" );
        return;
    }
    if( rc == 0 &&
        macro_build_from_json( steps, name, max_steps, name_len, raw, err, sizeof( err ) ) != 0 )
    {
        json_free( (jval_t *)j );
        sb_t b;
        sb_init( &b );
        sb_puts( &b, "{\"ok\":false,\"error\":" );
        sb_put_json_str( &b, err[ 0 ] ? err : "bad macro" );
        sb_puts( &b, "}" );
        http_reply_json( r, 400, b.p );
        sb_free( &b );
        return;
    }
    json_free( (jval_t *)j );
    if( rc != 0 ) { macro_reply_fail( r, rc ); return; }
    rc = proto_macro_write_slot( pf, slot, def_size, raw );
    if( rc != 0 ) { macro_reply_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"saved\":true,\"slot\":%d}", slot );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_macro_play( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int slot = (int)j_int( j_get( j, "slot" ), -1 );
    json_free( (jval_t *)j );
    if( slot < 0 || slot > 255 ) { http_reply_error( r, 400, "bad 'slot'" ); return; }
    int rc = proto_macro_play( &app->profile, slot );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true,\"playing\":true}" );
}

static void api_macro_stop( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int rc = proto_macro_stop( &app->profile );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true,\"playing\":false}" );
}

/* ---------- keyboard combos / chords API (16 combos x 8-byte records) ---------- */
static void api_combos_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    uint8_t recs[ 16 * 8 ];
    int rc = proto_get_combos( pf, recs );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"count\":16,\"combos\":[" );
    for( int i = 0; i < 16; i++ )
    {
        const uint8_t *rec = recs + i * 8;
        if( i ) sb_puts( &j, "," );
        sb_printf( &j, "{\"index\":%d,\"keys\":[", i );
        int first = 1;
        for( int s = 0; s < 4; s++ )
        {
            if( rec[ s ] < 80 )
            {
                if( !first ) sb_puts( &j, "," );
                sb_printf( &j, "%u", (unsigned)rec[ s ] );
                first = 0;
            }
        }
        sb_printf( &j, "],\"action\":[%u,%u,%u],\"window_ms\":%u}",
                   rec[ 4 ], rec[ 5 ], rec[ 6 ], (unsigned)rec[ 7 ] * 10u );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_combo_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int index = (int)j_int( j_get( j, "index" ), -1 );
    const jval_t *keys = j_get( j, "keys" );
    const jval_t *act = j_get( j, "action" );
    long long wms = j_int( j_get( j, "window_ms" ), 0 );
    if( index < 0 || index > 15 )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "bad 'index' (0..15)" );
        return;
    }
    uint8_t rec[ 8 ];
    rec[ 0 ] = rec[ 1 ] = rec[ 2 ] = rec[ 3 ] = 0xFF;
    rec[ 4 ] = 0x10; rec[ 5 ] = 0; rec[ 6 ] = 0; rec[ 7 ] = 0;
    if( keys && j_type( keys ) != J_NULL )
    {
        if( j_type( keys ) != J_ARR || j_len( keys ) > 4 )
        {
            json_free( (jval_t *)j );
            http_reply_error( r, 400, "'keys' must be an array of up to 4 scan indices 0..79" );
            return;
        }
        int n = j_len( keys );
        for( int s = 0; s < n; s++ )
        {
            long long k = j_int( j_at( keys, s ), -1 );
            if( k < 0 || k > 79 )
            {
                json_free( (jval_t *)j );
                http_reply_error( r, 400, "bad key index in 'keys' (0..79)" );
                return;
            }
            for( int p = 0; p < s; p++ )
            {
                if( rec[ p ] == (uint8_t)k )
                {
                    json_free( (jval_t *)j );
                    http_reply_error( r, 400, "duplicate key in combo" );
                    return;
                }
            }
            rec[ s ] = (uint8_t)k;
        }
    }
    if( act && j_type( act ) != J_NULL )
    {
        if( j_type( act ) != J_ARR || j_len( act ) < 3 )
        {
            json_free( (jval_t *)j );
            http_reply_error( r, 400, "'action' must be [type,a,b]" );
            return;
        }
        rec[ 4 ] = (uint8_t)j_int( j_at( act, 0 ), 0x10 );
        rec[ 5 ] = (uint8_t)j_int( j_at( act, 1 ), 0 );
        rec[ 6 ] = (uint8_t)j_int( j_at( act, 2 ), 0 );
    }
    json_free( (jval_t *)j );
    long long wu = ( wms + 5 ) / 10;
    if( wu < 0 ) wu = 0;
    if( wu > 25 ) wu = 25;
    rec[ 7 ] = (uint8_t)wu;
    int nkeys = 0;
    for( int s = 0; s < 4; s++ ) if( rec[ s ] < 80 ) nkeys++;
    int act_ok = ( ( rec[ 4 ] == 0x10 || rec[ 4 ] == 0x30 || rec[ 4 ] == 0x40 ) &&
                   ( rec[ 5 ] | rec[ 6 ] ) != 0 );
    if( wu > 0 && ( nkeys < 2 || !act_ok ) )
    {
        http_reply_error( r, 400, "enabled combo needs 2..4 keys and a keyboard/media/system action" );
        return;
    }
    if( !act_ok && rec[ 4 ] != 0x10 )
    {
        rec[ 4 ] = 0x10; rec[ 5 ] = 0; rec[ 6 ] = 0;
    }
    int rc = proto_set_combo_chunk( pf, index, rec, 1 );
    if( rc == 0 ) rc = proto_cmd_save( pf );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"saved\":true,\"index\":%d}", index );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

/* ---------- mouse API (MCHOSE A7 Ultra, independent HID device) ---------- */

static const char *RATES_8K[] = { "125", "500", "1000", "2000", "4000", "8000" };
static const char *RATES_1K[] = { "125", "500", "1000" };

static const char **mouse_rates( const char *kind, int *count )
{
    if( strcmp( kind, "dongle1k" ) == 0 ) { *count = 3; return RATES_1K; }
    *count = 6;
    return RATES_8K;
}

static void mouse_fail( http_req_t *r, int rc )
{
    if( rc == -2 ) http_reply_error( r, 503, "mouse not found" );
    else if( rc == -3 || rc == -4 ) http_reply_error( r, 504, "mouse did not apply the change (read-back mismatch)" );
    else http_reply_error( r, 500, "mouse HID transfer failed" );
}

static void append_mouse_json( sb_t *j, const mouse_info_t *m )
{
    const mouse_cfg_t *c = &m->cfg;
    char hex[ 130 ];
    sb_puts( j, "{\"ok\":true,\"connected\":true,\"device\":{" );
    sb_printf( j, "\"pid\":%u,\"pid_hex\":\"0x%04x\",\"kind\":\"%s\",\"name\":\"MCHOSE A7 Ultra\",\"version\":\"%s\",",
               (unsigned)m->pid, (unsigned)m->pid, m->kind, m->version );
    sb_printf( j, "\"battery\":%d,\"charging\":%s,\"has_devinfo\":%s,\"connect_mode\":%d,\"rates\":[",
               m->battery, m->charging ? "true" : "false", m->has_devinfo ? "true" : "false", m->connect_mode );
    int nr = 0;
    const char **rates = mouse_rates( m->kind, &nr );
    for( int i = 0; i < nr; i++ ) sb_printf( j, "%s\"%s\"", i ? "," : "", rates[ i ] );
    sb_puts( j, "]},\"profile\":" );
    sb_printf( j, "%u,\"profile_names\":[", (unsigned)c->profile );
    for( int i = 0; i < 3; i++ ) { if( i ) sb_putc( j, ',' ); sb_put_json_str( j, m->profile_names[ i ] ); }
    sb_puts( j, "],\"dpi\":{\"values\":[" );
    for( int i = 0; i < MOUSE_STAGES; i++ ) sb_printf( j, "%s%u", i ? "," : "", (unsigned)c->dpi[ i ] );
    sb_puts( j, "],\"values_y\":[" );
    for( int i = 0; i < MOUSE_STAGES; i++ ) sb_printf( j, "%s%u", i ? "," : "", (unsigned)c->dpi_y[ i ] );
    sb_printf( j, "],\"count\":%u,\"index\":%u,\"min\":200,\"max\":42000},",
               (unsigned)c->dpi_count, (unsigned)c->active_dpi_index );
    sb_printf( j,
        "\"performance\":{\"rate_index\":%u,\"lod_index\":%u,\"ripple\":%s,\"angle_snap\":%s,"
        "\"motion_sync\":%s,\"game_mode\":%u,\"debounce\":%u,\"sleep\":%u,\"rotate_deg\":%d},",
        (unsigned)c->usb_rate_index, (unsigned)c->lod_index,
        c->ripple ? "true" : "false", c->angle_snap ? "true" : "false", c->motion_sync ? "true" : "false",
        (unsigned)c->game_mode, (unsigned)c->debounce, (unsigned)c->sleep_min, (int)c->rotate_val * 4 );
    sb_puts( j, "\"buttons\":[" );
    for( int i = 0; i < 6; i++ )
    {
        sb_printf( j, "%s{\"index\":%d,\"type\":%u,\"value\":\"0x%06x\",\"macro_name\":", i ? "," : "", i,
                   (unsigned)c->buttons[ i ].type, (unsigned)c->buttons[ i ].value );
        sb_put_json_str( j, m->macro_names[ i ] );
        sb_putc( j, '}' );
    }
    sb_puts( j, "],\"raw\":\"" );
    bytes2hex( c->raw, 63, hex );
    sb_puts( j, hex );
    sb_puts( j, "\"}" );
}


/* ---------- mouse onboard macros: local cache + API ---------- */

typedef struct
{
    int valid;
    char name[ 64 ];
    int trigger;
    int nev;
    mouse_macro_ev_t ev[ MOUSE_MACRO_MAX_EV ];
} mouse_macro_def_t;

static mouse_macro_def_t g_macros[ 6 ];
static char g_macro_file[ 1024 ];
static int g_macros_loaded = 0;

static void exe_side_file( const char *name, char *out, size_t sz )
{
    char dir[ 900 ];
    if( get_exe_dir( dir, sizeof( dir ) ) != 0 ) snprintf( dir, sizeof( dir ), "." );
    snprintf( out, sz, "%s/%s", dir, name );
}

static void macro_events_json( sb_t *j, const mouse_macro_def_t *m )
{
    sb_putc( j, '[' );
    for( int i = 0; i < m->nev; i++ )
    {
        const mouse_macro_ev_t *e = &m->ev[ i ];
        if( i ) sb_putc( j, ',' );
        switch( e->kind )
        {
        case MOUSE_MEV_MOUSE:
            sb_printf( j, "{\"k\":\"mouse\",\"down\":%s,\"mask\":%u}", e->down ? "true" : "false", (unsigned)e->arg );
            break;
        case MOUSE_MEV_KEY:
            sb_printf( j, "{\"k\":\"key\",\"down\":%s,\"usage\":%u}", e->down ? "true" : "false", (unsigned)e->arg );
            break;
        case MOUSE_MEV_DELAY:
            sb_printf( j, "{\"k\":\"delay\",\"ms\":%u}", (unsigned)e->arg );
            break;
        case MOUSE_MEV_WHEEL:
            sb_printf( j, "{\"k\":\"wheel\",\"dir\":%d}", e->arg > 0 ? 1 : -1 );
            break;
        }
    }
    sb_putc( j, ']' );
}

static int macro_parse_event( const jval_t *eobj, mouse_macro_ev_t *e )
{
    const char *k = j_str( j_get( eobj, "k" ), "" );
    memset( e, 0, sizeof( *e ) );
    if( strcmp( k, "mouse" ) == 0 )
    {
        long long mask = j_int( j_get( eobj, "mask" ), 0 );
        if( mask < 1 || mask > 31 ) return -1;
        e->kind = MOUSE_MEV_MOUSE;
        e->down = (uint8_t)( j_bool( j_get( eobj, "down" ), 0 ) ? 1 : 0 );
        e->arg = (uint16_t)mask;
        return 0;
    }
    if( strcmp( k, "key" ) == 0 )
    {
        long long u = j_int( j_get( eobj, "usage" ), 0 );
        if( u < 1 || u > 0xFF ) return -1;
        e->kind = MOUSE_MEV_KEY;
        e->down = (uint8_t)( j_bool( j_get( eobj, "down" ), 0 ) ? 1 : 0 );
        e->arg = (uint16_t)u;
        return 0;
    }
    if( strcmp( k, "delay" ) == 0 )
    {
        long long ms = j_int( j_get( eobj, "ms" ), -1 );
        if( ms < 0 || ms > 65535 ) return -1;
        e->kind = MOUSE_MEV_DELAY;
        e->arg = (uint16_t)ms;
        return 0;
    }
    if( strcmp( k, "wheel" ) == 0 )
    {
        long long dir = j_int( j_get( eobj, "dir" ), 0 );
        if( dir == 0 ) return -1;
        e->kind = MOUSE_MEV_WHEEL;
        e->arg = (uint16_t)( dir > 0 ? 1 : 0 );
        return 0;
    }
    return -1;
}

static void macro_store_ensure( void )
{
    if( g_macros_loaded ) return;
    g_macros_loaded = 1;
    exe_side_file( "mouse_macros.json", g_macro_file, sizeof( g_macro_file ) );
    size_t len = 0;
    char *txt = read_file( g_macro_file, &len );
    if( !txt ) return;
    jval_t *root = json_parse( txt );
    free( txt );
    if( !root ) return;
    const jval_t *arr = j_get( root, "macros" );
    if( arr && j_type( arr ) == J_ARR )
    {
        for( int i = 0; i < j_len( arr ); i++ )
        {
            const jval_t *o = j_at( arr, i );
            int b = (int)j_int( j_get( o, "button" ), -1 );
            if( b < 0 || b > 5 ) continue;
            const jval_t *evs = j_get( o, "events" );
            if( !evs || j_type( evs ) != J_ARR ) continue;
            mouse_macro_def_t *m = &g_macros[ b ];
            memset( m, 0, sizeof( *m ) );
            snprintf( m->name, sizeof( m->name ), "%s", j_str( j_get( o, "name" ), "" ) );
            int tr = (int)j_int( j_get( o, "trigger" ), 0 );
            m->trigger = tr < 0 ? 0 : ( tr > 3 ? 3 : tr );
            int n = j_len( evs );
            if( n > MOUSE_MACRO_MAX_EV ) n = MOUSE_MACRO_MAX_EV;
            for( int k = 0; k < n && m->nev < MOUSE_MACRO_MAX_EV; k++ )
            {
                mouse_macro_ev_t e;
                if( macro_parse_event( j_at( evs, k ), &e ) != 0 ) continue;
                m->ev[ m->nev++ ] = e;
            }
            m->valid = m->nev > 0;
        }
    }
    json_free( root );
}

static void macro_store_save( void )
{
    exe_side_file( "mouse_macros.json", g_macro_file, sizeof( g_macro_file ) );
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"macros\":[" );
    int first = 1;
    for( int b = 0; b < 6; b++ )
    {
        const mouse_macro_def_t *m = &g_macros[ b ];
        if( !m->valid ) continue;
        if( !first ) sb_putc( &j, ',' );
        first = 0;
        sb_printf( &j, "{\"button\":%d,\"name\":", b );
        sb_put_json_str( &j, m->name );
        sb_printf( &j, ",\"trigger\":%d,\"events\":", m->trigger );
        macro_events_json( &j, m );
        sb_putc( &j, '}' );
    }
    sb_puts( &j, "]}\n" );
    write_file( g_macro_file, j.p, strlen( j.p ) );
    sb_free( &j );
}

static void api_mouse_macros_get( http_req_t *r )
{
    macro_store_ensure( );
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"macros\":[" );
    int first = 1;
    for( int b = 0; b < 6; b++ )
    {
        const mouse_macro_def_t *m = &g_macros[ b ];
        if( !m->valid ) continue;
        if( !first ) sb_putc( &j, ',' );
        first = 0;
        sb_printf( &j, "{\"button\":%d,\"name\":", b );
        sb_put_json_str( &j, m->name );
        sb_printf( &j, ",\"trigger\":%d,\"events\":", m->trigger );
        macro_events_json( &j, m );
        sb_putc( &j, '}' );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_mouse_macro_post( http_req_t *r )
{
    macro_store_ensure( );
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long button = j_int( j_get( j, "button" ), -1 );
    char name[ 64 ];
    snprintf( name, sizeof( name ), "%s", j_str( j_get( j, "name" ), "" ) );
    long long trigger = j_int( j_get( j, "trigger" ), 0 );
    int assign = j_bool( j_get( j, "assign" ), 1 );
    const jval_t *arr = j_get( j, "events" );
    mouse_macro_ev_t ev[ MOUSE_MACRO_MAX_EV ];
    int nev = 0, bad = 0;
    size_t nl = strlen( name );
    if( button < 0 || button > 5 ) bad = 1;
    if( nl < 1 || nl > 48 ) bad = 1;
    if( trigger < 0 || trigger > 3 ) bad = 1;
    if( !arr || j_type( arr ) != J_ARR ) bad = 1;
    else
    {
        int n = j_len( arr );
        if( n < 1 || n > MOUSE_MACRO_MAX_EV ) bad = 1;
        for( int i = 0; !bad && i < n; i++ )
            if( macro_parse_event( j_at( arr, i ), &ev[ nev++ ] ) != 0 ) bad = 1;
    }
    json_free( (jval_t *)j );
    if( bad )
    {
        http_reply_error( r, 400, "bad macro: button 0..5, name 1..48 bytes, trigger 0..3, 1..255 events "
                                  "(mouse{down,mask 1..31}, key{down,usage 1..255}, delay{ms 0..65535}, wheel{dir +-1})" );
        return;
    }
    int rc = mouse_set_macro( (int)button, name, (int)trigger, ev, nev, assign );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    mouse_macro_def_t *m = &g_macros[ button ];
    memset( m, 0, sizeof( *m ) );
    m->valid = 1;
    snprintf( m->name, sizeof( m->name ), "%s", name );
    m->trigger = (int)trigger;
    m->nev = nev;
    memcpy( m->ev, ev, sizeof( mouse_macro_ev_t ) * (size_t)nev );
    macro_store_save( );
    http_reply_json( r, 200, "{\"ok\":true}" );
}

/* ---------- Windows-only host combo: 2nd side button + wheel -> volume ---------- */
#ifdef _WIN32
static volatile LONG g_combo_enabled = 1;
static volatile LONG g_combo_installed = 0;
static volatile LONG g_combo_xdown = 0;
static volatile LONG g_combo_last = 0;
static HHOOK g_combo_hook = NULL;

static LRESULT CALLBACK combo_mouse_proc( int nCode, WPARAM wParam, LPARAM lParam )
{
    if( nCode == HC_ACTION )
    {
        const MSLLHOOKSTRUCT *ms = (const MSLLHOOKSTRUCT *)lParam;
        if( wParam == WM_XBUTTONDOWN || wParam == WM_XBUTTONUP )
        {
            if( HIWORD( ms->mouseData ) == XBUTTON1 )
                InterlockedExchange( &g_combo_xdown, (wParam == WM_XBUTTONDOWN) ? 1 : 0 );
        }
        else if( wParam == WM_MOUSEWHEEL )
        {
            if( InterlockedCompareExchange( &g_combo_enabled, 0, 0 ) && InterlockedCompareExchange( &g_combo_xdown, 0, 0 ) )
            {
                short delta = (short)HIWORD( ms->mouseData );
                if( delta != 0 )
                {
                    int repeats = ( delta > 0 ? delta : -delta ) / 120;
                    if( repeats < 1 ) repeats = 1;
                    if( repeats > 10 ) repeats = 10;
                    INPUT in;
                    memset( &in, 0, sizeof( in ) );
                    in.type = INPUT_KEYBOARD;
                    in.ki.wVk = ( delta > 0 ) ? VK_VOLUME_UP : VK_VOLUME_DOWN;
                    for( int i = 0; i < repeats; i++ )
                    {
                        in.ki.dwFlags = 0;
                        SendInput( 1, &in, sizeof( in ) );
                        in.ki.dwFlags = KEYEVENTF_KEYUP;
                        SendInput( 1, &in, sizeof( in ) );
                    }
                    InterlockedExchange( &g_combo_last, delta > 0 ? 1 : -1 );
                }
                return 1;   /* swallow the wheel event while the side button is held */
            }
        }
    }
    return CallNextHookEx( g_combo_hook, nCode, wParam, lParam );
}

static DWORD WINAPI combo_thread( LPVOID p )
{
    (void)p;
    HHOOK h = SetWindowsHookExW( WH_MOUSE_LL, combo_mouse_proc, GetModuleHandleW( NULL ), 0 );
    g_combo_hook = h;
    InterlockedExchange( &g_combo_installed, h ? 1 : 0 );
    MSG msg;
    while( GetMessageW( &msg, NULL, 0, 0 ) > 0 )
    {
        TranslateMessage( &msg );
        DispatchMessageW( &msg );
    }
    if( h ) UnhookWindowsHookEx( h );
    return 0;
}
#endif

static void combo_load( void )
{
#ifdef _WIN32
    char path[ 1024 ];
    exe_side_file( "mouse_combo.txt", path, sizeof( path ) );
    size_t len = 0;
    char *txt = read_file( path, &len );
    if( txt )
    {
        int en = ( txt[ 0 ] != '0' );
        free( txt );
        InterlockedExchange( &g_combo_enabled, en );
    }
#endif
}

static void combo_save( void )
{
#ifdef _WIN32
    char path[ 1024 ];
    exe_side_file( "mouse_combo.txt", path, sizeof( path ) );
    const char *v = InterlockedCompareExchange( &g_combo_enabled, 0, 0 ) ? "1\n" : "0\n";
    write_file( path, v, 2 );
#endif
}

static void combo_start( void )
{
#ifdef _WIN32
    HANDLE th = CreateThread( NULL, 0, combo_thread, NULL, 0, NULL );
    if( th ) CloseHandle( th );
#endif
}

static void api_mouse_combo_get( http_req_t *r )
{
    sb_t j;
    sb_init( &j );
#ifdef _WIN32
    sb_printf( &j, "{\"ok\":true,\"supported\":true,\"enabled\":%s,\"installed\":%s,\"xbutton_down\":%s,\"last\":%d}",
               InterlockedCompareExchange( &g_combo_enabled, 0, 0 ) ? "true" : "false",
               InterlockedCompareExchange( &g_combo_installed, 0, 0 ) ? "true" : "false",
               InterlockedCompareExchange( &g_combo_xdown, 0, 0 ) ? "true" : "false",
               (int)InterlockedCompareExchange( &g_combo_last, 0, 0 ) );
#else
    sb_puts( &j, "{\"ok\":true,\"supported\":false,\"enabled\":false,\"installed\":false,\"xbutton_down\":false,\"last\":0}" );
#endif
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_mouse_combo_post( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int en = j_bool( j_get( j, "enabled" ), 1 );
    json_free( (jval_t *)j );
#ifndef _WIN32
    http_reply_error( r, 501, "host combo hook is Windows-only" );
    return;
#else
    InterlockedExchange( &g_combo_enabled, en ? 1 : 0 );
    combo_save( );
    http_reply_json( r, 200, en ? "{\"ok\":true,\"enabled\":true}" : "{\"ok\":true,\"enabled\":false}" );
#endif
}

static void api_mouse_get( http_req_t *r )
{
    mouse_info_t m;
    if( mouse_get_info( &m ) != 0 )
    {
        http_reply_json( r, 200,
            "{\"ok\":true,\"connected\":false,\"device\":{\"vid\":\"0x5253\",\"pids\":[\"0x0011\",\"0x1020\",\"0x1021\"]}}" );
        return;
    }
    sb_t j;
    sb_init( &j );
    append_mouse_json( &j, &m );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static int mouse_parse_dpi_arr( const jval_t *arr, uint16_t out[ MOUSE_STAGES ] )
{
    if( !arr || j_type( arr ) != J_ARR || j_len( arr ) != MOUSE_STAGES ) return -1;
    for( int i = 0; i < MOUSE_STAGES; i++ )
    {
        long long v = j_int( j_at( arr, i ), -1 );
        if( v < 200 || v > 42000 ) return -1;
        out[ i ] = (uint16_t)v;
    }
    return 0;
}

static void api_mouse_dpi( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long count = j_int( j_get( j, "count" ), -1 );
    long long index = j_int( j_get( j, "index" ), -1 );
    uint16_t dpi[ MOUSE_STAGES ], dpi_y[ MOUSE_STAGES ];
    int bad = 0;
    if( count < 1 || count > MOUSE_STAGES || index < 0 || index >= count ) bad = 1;
    if( !bad && mouse_parse_dpi_arr( j_get( j, "values" ), dpi ) != 0 ) bad = 1;
    if( !bad )
    {
        const jval_t *vy = j_get( j, "values_y" );
        if( vy ) { if( mouse_parse_dpi_arr( vy, dpi_y ) != 0 ) bad = 1; }
        else memcpy( dpi_y, dpi, sizeof( dpi_y ) );
    }
    json_free( (jval_t *)j );
    if( bad ) { http_reply_error( r, 400, "bad DPI data: count 1..6, index < count, values 200..42000 (6 items)" ); return; }
    int rc = mouse_set_dpi( (int)index, (int)count, dpi, dpi_y );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_mouse_rate( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long index = j_int( j_get( j, "index" ), -1 );
    json_free( (jval_t *)j );
    mouse_info_t cur;
    if( mouse_get_info( &cur ) != 0 ) { mouse_fail( r, -2 ); return; }
    int nr = 0;
    mouse_rates( cur.kind, &nr );
    if( index < 0 || index >= nr ) { http_reply_error( r, 400, "bad rate index for this connection type" ); return; }
    int rc = mouse_set_rate( (int)index );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_mouse_flags( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    mouse_info_t cur;
    if( mouse_get_info( &cur ) != 0 ) { json_free( (jval_t *)j ); mouse_fail( r, -2 ); return; }
    const mouse_cfg_t *c = &cur.cfg;
    long long lod = j_int( j_get( j, "lod_index" ), c->lod_index );
    int ripple = j_bool( j_get( j, "ripple" ), c->ripple );
    int angle = j_bool( j_get( j, "angle_snap" ), c->angle_snap );
    int msync = j_bool( j_get( j, "motion_sync" ), c->motion_sync );
    long long gm = j_int( j_get( j, "game_mode" ), c->game_mode );
    json_free( (jval_t *)j );
    if( lod < 0 || lod > 2 ) { http_reply_error( r, 400, "bad lod_index (0..2)" ); return; }
    if( gm < 1 || gm > 3 ) { http_reply_error( r, 400, "bad game_mode (1=performance, 2=gaming, 3=extreme)" ); return; }
    int rc = mouse_set_flags( (int)lod, ripple, angle, msync, (int)gm );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_mouse_debounce( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long ms = j_int( j_get( j, "ms" ), -1 );
    json_free( (jval_t *)j );
    if( ms < 0 || ms > 20 ) { http_reply_error( r, 400, "bad ms (0..20)" ); return; }
    int rc = mouse_set_debounce( (int)ms );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_mouse_sleep( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long minutes = j_int( j_get( j, "minutes" ), -1 );
    json_free( (jval_t *)j );
    if( minutes < 0 || minutes > 60 ) { http_reply_error( r, 400, "bad minutes (0..60, 0 = never sleep)" ); return; }
    int rc = mouse_set_sleep( (int)minutes );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_mouse_button( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long index = j_int( j_get( j, "index" ), -1 );
    long long type = j_int( j_get( j, "type" ), -1 );
    uint32_t value = j_u32( j_get( j, "value" ), 0 );
    json_free( (jval_t *)j );
    if( index < 0 || index > 5 ) { http_reply_error( r, 400, "bad button index (0..5)" ); return; }
    if( type < 0 || type > 10 || type == 6 ) { http_reply_error( r, 400, "bad button type" ); return; }
    if( value > 0xFFFFFFu ) { http_reply_error( r, 400, "bad button value (24-bit)" ); return; }
    int rc = mouse_set_button( (int)index, (int)type, value );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_mouse_profile( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long slot = j_int( j_get( j, "slot" ), -1 );
    json_free( (jval_t *)j );
    if( slot < 0 || slot > 2 ) { http_reply_error( r, 400, "bad profile slot (0..2)" ); return; }
    int rc = mouse_switch_profile( (int)slot );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

static void api_mouse_profile_rename( http_req_t *r )
{
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long slot = j_int( j_get( j, "slot" ), -1 );
    const char *name = j_str( j_get( j, "name" ), "" );
    char buf[ 64 ];
    snprintf( buf, sizeof( buf ), "%s", name );
    json_free( (jval_t *)j );
    size_t len = strlen( buf );
    if( slot < 0 || slot > 2 ) { http_reply_error( r, 400, "bad profile slot (0..2)" ); return; }
    if( len < 1 || len > 40 ) { http_reply_error( r, 400, "bad name length (1..40 bytes UTF-8)" ); return; }
    int rc = mouse_rename_profile( (int)slot, buf );
    if( rc != 0 ) { mouse_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true}" );
}

/* ---------- profile slots API ---------- */

static void profile_name_cstr( const uint8_t in[ 16 ], char out[ 17 ] )
{
    int n = 16;
    while( n > 0 && in[ n - 1 ] == 0 ) n--;
    memcpy( out, in, (size_t)n );
    out[ n ] = '\0';
}

static void api_profiles_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"count\":8,\"slots\":[" );
    int active = 0;
    for( int slot = 0; slot < 8; slot++ )
    {
        int act = 0, valid = 0;
        uint8_t raw[ 16 ];
        int rc = proto_get_profile( pf, slot, &act, &valid, raw );
        if( rc != 0 )
        {
            sb_free( &j );
            reply_proto_fail( r, rc );
            return;
        }
        char nm[ 17 ];
        profile_name_cstr( raw, nm );
        if( slot ) sb_puts( &j, "," );
        sb_printf( &j, "{\"slot\":%d,\"active\":%s,\"valid\":%s,\"name\":",
                   slot, act == slot ? "true" : "false", valid ? "true" : "false" );
        sb_put_json_str( &j, nm );
        sb_puts( &j, "}" );
        if( act == slot ) active = slot;
    }
    sb_printf( &j, "],\"active\":%d}", active );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_profile_switch_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int slot = (int)j_int( j_get( j, "slot" ), -1 );
    json_free( (jval_t *)j );
    if( slot < 0 || slot > 7 ) { http_reply_error( r, 400, "bad 'slot' (0..7)" ); return; }
    int active = slot;
    int rc = proto_profile_switch( pf, slot, &active );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"active\":%d,\"saved\":true}", active );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_profile_store_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int slot = (int)j_int( j_get( j, "slot" ), -1 );
    json_free( (jval_t *)j );
    if( slot < 0 || slot > 7 ) { http_reply_error( r, 400, "bad 'slot' (0..7)" ); return; }
    int rc = proto_profile_store( pf, slot );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"slot\":%d,\"saved\":true}", slot );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_profile_rename_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int slot = (int)j_int( j_get( j, "slot" ), -1 );
    const char *name = j_str( j_get( j, "name" ), "" );
    size_t len = strlen( name );
    if( slot < 0 || slot > 7 || len > 16 )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "bad 'slot' (0..7) or 'name' (max 16 UTF-8 bytes)" );
        return;
    }
    uint8_t nm[ 16 ];
    memset( nm, 0, sizeof( nm ) );
    memcpy( nm, name, len );
    json_free( (jval_t *)j );
    int rc = proto_profile_rename( pf, slot, nm );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_puts( &b, "{\"ok\":true,\"saved\":true}" );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_profile_clear_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int slot = (int)j_int( j_get( j, "slot" ), -1 );
    json_free( (jval_t *)j );
    if( slot < 0 || slot > 7 ) { http_reply_error( r, 400, "bad 'slot' (0..7)" ); return; }
    int rc = proto_profile_clear( pf, slot );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"slot\":%d}", slot );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

/* ---------- lighting API ---------- */

static int parse_rgb_array( const jval_t *v, uint8_t out[ 3 ] )
{
    if( !v || j_type( v ) != J_ARR || j_len( v ) < 3 ) return -1;
    for( int i = 0; i < 3; i++ )
    {
        long long x = j_int( j_at( v, i ), -1 );
        if( x < 0 || x > 255 ) return -1;
        out[ i ] = (uint8_t)x;
    }
    return 0;
}

static void append_lighting_json( sb_t *j, const lighting_cfg_t *c )
{
    sb_printf( j,
        "\"effect\":%d,\"brightness\":%d,\"speed\":%d,"
        "\"color1\":[%u,%u,%u],\"color2\":[%u,%u,%u],\"effects_count\":%d,\"flags\":%d",
        c->effect, c->brightness, c->speed,
        c->color1[ 0 ], c->color1[ 1 ], c->color1[ 2 ],
        c->color2[ 0 ], c->color2[ 1 ], c->color2[ 2 ], c->effects_count, c->flags );
}

static void api_lighting_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    lighting_cfg_t c;
    int rc = proto_get_lighting( &app->profile, &c );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t j;
    sb_init( &j );
    sb_printf( &j, "{\"ok\":true," );
    append_lighting_json( &j, &c );
    sb_puts( &j, ",\"saved\":\"deferred\"}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_lighting_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j )
    {
        http_reply_error( r, 400, "invalid JSON body" );
        return;
    }
    lighting_cfg_t c;
    int rc = proto_get_lighting( pf, &c );
    if( rc != 0 )
    {
        json_free( (jval_t *)j );
        reply_proto_fail( r, rc );
        return;
    }
    int maxeff = c.effects_count > 0 ? c.effects_count : 7;
    int flags_set = 0;
    const jval_t *v;
    if( ( v = j_get( j, "effect" ) ) != NULL )
    {
        long long e = j_int( v, -1 );
        if( e < 0 || e >= maxeff ) { json_free( (jval_t *)j ); http_reply_error( r, 400, "bad 'effect'" ); return; }
        c.effect = (int)e;
    }
    if( ( v = j_get( j, "brightness" ) ) != NULL )
    {
        long long b = j_int( v, -1 );
        if( b < 0 || b > 100 ) { json_free( (jval_t *)j ); http_reply_error( r, 400, "bad 'brightness' (0..100)" ); return; }
        c.brightness = (int)b;
    }
    if( ( v = j_get( j, "speed" ) ) != NULL )
    {
        long long s = j_int( v, -1 );
        if( s < 0 || s > 100 ) { json_free( (jval_t *)j ); http_reply_error( r, 400, "bad 'speed' (0..100)" ); return; }
        c.speed = (int)s;
    }
    if( ( v = j_get( j, "color1" ) ) != NULL )
    {
        if( parse_rgb_array( v, c.color1 ) != 0 ) { json_free( (jval_t *)j ); http_reply_error( r, 400, "bad 'color1' (array [r,g,b])" ); return; }
    }
    if( ( v = j_get( j, "color2" ) ) != NULL )
    {
        if( parse_rgb_array( v, c.color2 ) != 0 ) { json_free( (jval_t *)j ); http_reply_error( r, 400, "bad 'color2' (array [r,g,b])" ); return; }
    }
    if( ( v = j_get( j, "flags" ) ) != NULL )
    {
        long long f = j_int( v, -1 );
        if( f < 0 || f > 7 ) { json_free( (jval_t *)j ); http_reply_error( r, 400, "bad 'flags' (0..7 bits: 1 Caps, 2 Fn, 4 profile flash)" ); return; }
        c.flags = (int)f;
        flags_set = 1;
    }
    json_free( (jval_t *)j );
    rc = proto_set_lighting( pf, &c );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    if( flags_set )
    {
        rc = proto_set_light_flags( pf, c.flags );
        if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true," );
    append_lighting_json( &b, &c );
    sb_puts( &b, ",\"saved\":\"deferred\"}" );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_lighting_perkey_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    uint8_t buf[ 80 * 3 ];
    int rc = proto_get_perkey( &app->profile, buf );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"colors\":[" );
    for( int i = 0; i < 80; i++ )
    {
        sb_printf( &j, "%s[%u,%u,%u]", i ? "," : "",
                   buf[ i * 3 ], buf[ i * 3 + 1 ], buf[ i * 3 + 2 ] );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_lighting_perkey_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j )
    {
        http_reply_error( r, 400, "invalid JSON body" );
        return;
    }
    uint8_t colors[ 80 * 3 ];
    const jval_t *arr = j_get( j, "colors" );
    if( arr && j_type( arr ) == J_ARR && j_len( arr ) == 80 )
    {
        for( int i = 0; i < 80; i++ )
        {
            if( parse_rgb_array( j_at( arr, i ), colors + i * 3 ) != 0 )
            {
                json_free( (jval_t *)j );
                http_reply_error( r, 400, "bad 'colors' item (need 80 x [r,g,b])" );
                return;
            }
        }
        json_free( (jval_t *)j );
        int rc = 0;
        for( int pos = 0; pos < 80 && rc == 0; pos += 20 )
        {
            rc = proto_set_perkey_chunk( pf, pos, colors + pos * 3, 20 );
        }
        if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
        http_reply_json( r, 200, "{\"ok\":true,\"saved\":\"deferred\"}" );
        return;
    }
    int index = (int)j_int( j_get( j, "index" ), -1 );
    uint8_t rgb[ 3 ];
    if( index < 0 || index > 79 || parse_rgb_array( j_get( j, "color" ), rgb ) != 0 )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "need 'colors' (80 x [r,g,b]) or 'index' + 'color'" );
        return;
    }
    json_free( (jval_t *)j );
    int rc = proto_set_perkey_chunk( pf, index, rgb, 1 );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true,\"saved\":\"deferred\"}" );
}

static void api_keys_mode( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j )
    {
        http_reply_error( r, 400, "invalid JSON body" );
        return;
    }
    int mode = (int)j_int( j_get( j, "mode" ), -1 );
    json_free( (jval_t *)j );
    if( mode < 0 || mode > 2 )
    {
        http_reply_error( r, 400, "'mode' must be 0 (precise), 1 (balanced) or 2 (quiet)" );
        return;
    }
    int rc = proto_set_sensor_mode( pf, mode );
    if( rc == 0 ) rc = proto_cmd_save( pf );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"mode\":%d,\"saved\":true}", mode );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

static void api_keys_save( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    int rc = proto_cmd_save( &app->profile );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    http_reply_json( r, 200, "{\"ok\":true,\"saved\":true}" );
}

/* ---------- static web panel ---------- */

static int ends_with( const char *s, const char *suf )
{
    size_t a = strlen( s ), b = strlen( suf );
    return a >= b && strcmp( s + a - b, suf ) == 0;
}

static void handle_static( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    if( strcmp( r->method, "GET" ) != 0 )
    {
        http_reply_error( r, 405, "method not allowed" );
        return;
    }
    if( strncmp( r->path, "/api/", 5 ) == 0 )
    {
        http_reply_error( r, 404, "unknown API endpoint" );
        return;
    }
    const char *p = r->path;
    if( strcmp( p, "/" ) == 0 ) p = "/index.html";
    if( strstr( p, ".." ) || strchr( p, '\\' ) || strchr( p, '%' ) )
    {
        http_reply_error( r, 400, "bad path" );
        return;
    }
    char full[ 2048 ];
    if( app->has_web_override )
    {
        snprintf( full, sizeof( full ), "%s%s", app->web_dir, p );
        if( !path_exists( full ) )
        {
            http_reply_error( r, 404, "not found" );
            return;
        }
    }
    else
    {
        char rel[ 600 ];
        snprintf( rel, sizeof( rel ), "web%s", p );
        if( resolve_data_file( NULL, rel, full, sizeof( full ) ) != 0 )
        {
            http_reply_error( r, 404, "not found" );
            return;
        }
    }
    size_t len = 0;
    char *data = read_file( full, &len );
    if( !data )
    {
        http_reply_error( r, 404, "not found" );
        return;
    }
    const char *ct = "application/octet-stream";
    if( ends_with( full, ".html" ) ) ct = "text/html; charset=utf-8";
    else if( ends_with( full, ".js" ) ) ct = "application/javascript; charset=utf-8";
    else if( ends_with( full, ".css" ) ) ct = "text/css; charset=utf-8";
    else if( ends_with( full, ".json" ) ) ct = "application/json; charset=utf-8";
    else if( ends_with( full, ".svg" ) ) ct = "image/svg+xml";
    else if( ends_with( full, ".png" ) ) ct = "image/png";
    else if( ends_with( full, ".ico" ) ) ct = "image/x-icon";
    http_reply_bytes( r, 200, ct, data, len );
    free( data );
}

/* ---------- full backup / restore (J75B v1 binary, hex-wrapped JSON API) ---------- */

#define BACKUP_FILE_SIZE    0x9210u
#define BACKUP_PAYLOAD_LEN  0x9200u
#define BACKUP_HEADER_SIZE  16u
#define BACKUP_OFF_SLOTS    0x0010u
#define BACKUP_OFF_MACROS   0x8010u
#define BACKUP_OFF_META     0x9010u
#define BACKUP_OFF_AXES     0x9110u
#define BACKUP_SLOT_BYTES   0x1000u
#define BACKUP_NAME_OFF     10u

static uint16_t bk_rd16( const uint8_t *p ) { return (uint16_t)( p[ 0 ] | ( (uint16_t)p[ 1 ] << 8 ) ); }
static uint32_t bk_rd32( const uint8_t *p )
{
    return (uint32_t)p[ 0 ] | ( (uint32_t)p[ 1 ] << 8 ) | ( (uint32_t)p[ 2 ] << 16 ) | ( (uint32_t)p[ 3 ] << 24 );
}
static void bk_wr32( uint8_t *p, uint32_t v )
{
    p[ 0 ] = (uint8_t)v; p[ 1 ] = (uint8_t)( v >> 8 ); p[ 2 ] = (uint8_t)( v >> 16 ); p[ 3 ] = (uint8_t)( v >> 24 );
}
static uint32_t backup_crc32( const uint8_t *p, size_t len )
{
    uint32_t crc = 0xFFFFFFFFu;
    for( size_t i = 0; i < len; i++ )
    {
        crc ^= p[ i ];
        for( int b = 0; b < 8; b++ )
            crc = ( crc >> 1 ) ^ ( 0xEDB88320u & ( 0u - ( crc & 1u ) ) );
    }
    return ~crc;
}
static int backup_all_ff( const uint8_t *p, size_t n )
{
    for( size_t i = 0; i < n; i++ ) if( p[ i ] != 0xFFu ) return 0;
    return 1;
}
static uint32_t backup_slot_addr( int slot )
{
    if( slot == 0 ) return 0x08028000u;
    return 0x0802C000u + (uint32_t)( slot - 1 ) * BACKUP_SLOT_BYTES;
}
/* 1 = valid J75S v8 blob, 2 = empty (first page erased), 0 = invalid */
static int backup_slot_kind( const uint8_t *s )
{
    if( bk_rd32( s ) == 0x5335374Au && bk_rd16( s + 4 ) == 8u && bk_rd16( s + 6 ) == 4092u &&
        bk_rd32( s + 4088 ) == backup_crc32( s, 4088u ) ) return 1;
    if( backup_all_ff( s, 256u ) ) return 2;
    return 0;
}
/* 1 = valid J75M v1 blob, 2 = empty, 0 = invalid */
static int backup_macros_kind( const uint8_t *m )
{
    if( bk_rd32( m ) == 0x4D35374Au && bk_rd16( m + 4 ) == 1u && bk_rd16( m + 6 ) == 2220u &&
        bk_rd32( m + 2216 ) == backup_crc32( m, 2216u ) ) return 1;
    if( backup_all_ff( m, 256u ) ) return 2;
    return 0;
}
static int backup_meta_valid( const uint8_t *m )
{
    if( bk_rd32( m ) != 0x5035374Au || bk_rd16( m + 4 ) != 1u || bk_rd16( m + 6 ) != 142u ) return 0;
    if( m[ 8 ] >= 8u ) return 0;
    return bk_rd32( m + 138 ) == backup_crc32( m, 138u );
}
/* 1 = valid J75A v1 axe page, 2 = erased page, 0 = invalid */
static int backup_axes_kind( const uint8_t *a )
{
    if( backup_all_ff( a, 256u ) ) return 2;
    if( bk_rd32( a ) != 0x4135374Au || bk_rd16( a + 4 ) != 1u || bk_rd16( a + 6 ) != 52u ) return 0;
    if( bk_rd32( a + 48 ) != backup_crc32( a, 48u ) ) return 0;
    for( int i = 0; i < 4; i++ )
    {
        const uint8_t *c = a + 8 + i * 10;
        unsigned en = c[ 0 ], src = c[ 1 ], tgt = c[ 2 ], crv = c[ 3 ], inv = c[ 4 ], mx = c[ 5 ];
        unsigned dz = bk_rd16( c + 6 ), rng = bk_rd16( c + 8 );
        if( en > 1u || ( src >= 80u && src != 255u ) || tgt > 6u || crv > 3u || inv > 1u ) return 0;
        if( mx < 1u || mx > 127u || dz > 1600u || rng < 1u || rng > 1600u ) return 0;
        if( en && ( src >= 80u || rng <= dz ) ) return 0;
    }
    return 1;
}

static void backup_append_names( sb_t *j, const uint8_t *meta )
{
    sb_puts( j, "[" );
    for( int i = 0; i < 8; i++ )
    {
        char nm[ 17 ];
        memcpy( nm, meta + BACKUP_NAME_OFF + i * 16, 16 );
        nm[ 16 ] = 0;
        if( i ) sb_puts( j, "," );
        sb_put_json_str( j, nm );
    }
    sb_puts( j, "]" );
}

/* Validate all sections of a raw backup file/image, normalise erased slots/macros to 0xFF,
 * fill per-slot validity and active slot. Returns 0 on success. */
static int backup_validate_sections( uint8_t *raw, int *active_out, int slots[ 8 ], char *err, size_t err_sz )
{
    uint8_t *s0 = raw + BACKUP_OFF_SLOTS;
    int k = backup_slot_kind( s0 );
    if( k != 1 ) { snprintf( err, err_sz, "slot 0 is not a valid J75S v8 settings blob" ); return -1; }
    for( int i = 0; i < 8; i++ )
    {
        uint8_t *sl = raw + BACKUP_OFF_SLOTS + i * BACKUP_SLOT_BYTES;
        k = backup_slot_kind( sl );
        if( k == 0 ) { snprintf( err, err_sz, "slot %d is not a valid J75S v8 blob (or erased)", i ); return -1; }
        if( k == 2 ) memset( sl, 0xFF, BACKUP_SLOT_BYTES );
        slots[ i ] = ( k == 1 ) ? 1 : 0;
    }
    uint8_t *mac = raw + BACKUP_OFF_MACROS;
    k = backup_macros_kind( mac );
    if( k == 0 ) { snprintf( err, err_sz, "macro blob is not a valid J75M v1 blob (or erased)" ); return -1; }
    if( k == 2 ) memset( mac, 0xFF, BACKUP_SLOT_BYTES );
    uint8_t *meta = raw + BACKUP_OFF_META;
    if( !backup_meta_valid( meta ) ) { snprintf( err, err_sz, "profile metadata (J75P v1) is invalid" ); return -1; }
    int active = meta[ 8 ];
    if( active < 0 || active >= 8 || !slots[ active ] )
    {
        snprintf( err, err_sz, "active slot %d is empty or invalid", active );
        return -1;
    }
    k = backup_axes_kind( raw + BACKUP_OFF_AXES );
    if( k == 0 ) { snprintf( err, err_sz, "virtual axes page is not a valid J75A v1 blob (or erased)" ); return -1; }
    if( k == 2 ) memset( raw + BACKUP_OFF_AXES, 0xFF, 0x100u );
    *active_out = active;
    return 0;
}

static void api_backup_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    uint8_t *raw = (uint8_t *)malloc( BACKUP_FILE_SIZE );
    if( !raw ) { http_reply_error( r, 500, "out of memory" ); return; }
    memset( raw, 0xFF, BACKUP_FILE_SIZE );
    int rc = proto_read_chunks( pf, 0x08028000u, raw + BACKUP_OFF_SLOTS, BACKUP_SLOT_BYTES );
    for( int i = 1; i < 8 && rc == 0; i++ )
        rc = proto_read_chunks( pf, backup_slot_addr( i ), raw + BACKUP_OFF_SLOTS + i * BACKUP_SLOT_BYTES, BACKUP_SLOT_BYTES );
    if( rc == 0 ) rc = proto_read_chunks( pf, 0x0802A000u, raw + BACKUP_OFF_MACROS, BACKUP_SLOT_BYTES );
    if( rc == 0 ) rc = proto_read_chunks( pf, 0x0802B000u, raw + BACKUP_OFF_META, 0x100u );
    if( rc == 0 ) rc = proto_read_chunks( pf, 0x08033000u, raw + BACKUP_OFF_AXES, 0x100u );
    if( rc != 0 ) { free( raw ); reply_proto_fail( r, rc ); return; }
    int active = 0, slots[ 8 ];
    char err[ 160 ];
    if( backup_validate_sections( raw, &active, slots, err, sizeof( err ) ) != 0 )
    {
        free( raw );
        http_reply_error( r, 500, err );
        return;
    }
    memcpy( raw, "J75B", 4 );
    raw[ 4 ] = 1; raw[ 5 ] = 0;
    raw[ 6 ] = 0x10; raw[ 7 ] = 0;
    bk_wr32( raw + 8, BACKUP_PAYLOAD_LEN );
    uint32_t crc = backup_crc32( raw + BACKUP_HEADER_SIZE, BACKUP_PAYLOAD_LEN );
    bk_wr32( raw + 12, crc );
    char *hex = (char *)malloc( BACKUP_FILE_SIZE * 2u + 1u );
    if( !hex ) { free( raw ); http_reply_error( r, 500, "out of memory" ); return; }
    bytes2hex( raw, (int)BACKUP_FILE_SIZE, hex );
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"format\":\"J75B\",\"version\":1,\"header_size\":16,\"payload_len\":%u,"
                   "\"size\":%u,\"crc32\":%u,\"active\":%d,\"slots\":[",
               BACKUP_PAYLOAD_LEN, BACKUP_FILE_SIZE, crc, active );
    for( int i = 0; i < 8; i++ ) sb_printf( &b, "%s%s", i ? "," : "", slots[ i ] ? "true" : "false" );
    sb_puts( &b, "],\"names\":" );
    backup_append_names( &b, raw + BACKUP_OFF_META );
    sb_puts( &b, ",\"data\":\"" );
    sb_puts( &b, hex );
    sb_puts( &b, "\"}" );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
    free( hex );
    free( raw );
}

static void api_restore_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    const char *hex = j_str( j_get( j, "data" ), NULL );
    if( !hex || strlen( hex ) != (size_t)BACKUP_FILE_SIZE * 2u )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "need 'data' hex string of a .j75bak file (37392 bytes)" );
        return;
    }
    uint8_t *raw = (uint8_t *)malloc( BACKUP_FILE_SIZE );
    if( !raw ) { json_free( (jval_t *)j ); http_reply_error( r, 500, "out of memory" ); return; }
    int n = hex2bytes( hex, raw, (int)BACKUP_FILE_SIZE );
    json_free( (jval_t *)j );
    char err[ 160 ];
    if( n != (int)BACKUP_FILE_SIZE ) { free( raw ); http_reply_error( r, 400, "bad backup hex length" ); return; }
    if( memcmp( raw, "J75B", 4 ) != 0 || bk_rd16( raw + 4 ) != 1u || bk_rd16( raw + 6 ) != 16u ||
        bk_rd32( raw + 8 ) != BACKUP_PAYLOAD_LEN ||
        bk_rd32( raw + 12 ) != backup_crc32( raw + BACKUP_HEADER_SIZE, BACKUP_PAYLOAD_LEN ) )
    {
        free( raw );
        http_reply_error( r, 400, "invalid J75B backup header/version/CRC" );
        return;
    }
    int active = 0, slots[ 8 ];
    if( backup_validate_sections( raw, &active, slots, err, sizeof( err ) ) != 0 )
    {
        free( raw );
        http_reply_error( r, 400, err );
        return;
    }
    int rc = 0;
    for( int i = 0; i < 8 && rc == 0; i++ )
    {
        uint32_t addr = backup_slot_addr( i );
        for( int p = 0; p < 16 && rc == 0; p++ )
            rc = proto_write_flash_page( pf, addr + (uint32_t)p * 256u,
                                         raw + BACKUP_OFF_SLOTS + i * BACKUP_SLOT_BYTES + p * 256u );
    }
    for( int p = 0; p < 16 && rc == 0; p++ )
        rc = proto_write_flash_page( pf, 0x0802A000u + (uint32_t)p * 256u, raw + BACKUP_OFF_MACROS + p * 256u );
    if( rc == 0 ) rc = proto_write_flash_page( pf, 0x08033000u, raw + BACKUP_OFF_AXES );
    if( rc == 0 ) rc = proto_write_flash_page( pf, 0x0802B000u, raw + BACKUP_OFF_META );
    if( rc != 0 ) { free( raw ); reply_proto_fail( r, rc ); return; }
    uint8_t *meta = raw + BACKUP_OFF_META;
    (void)proto_reboot( pf );
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"restored\":true,\"rebooted\":true,\"active\":%d,\"slots\":[", active );
    for( int i = 0; i < 8; i++ ) sb_printf( &b, "%s%s", i ? "," : "", slots[ i ] ? "true" : "false" );
    sb_puts( &b, "],\"names\":" );
    backup_append_names( &b, meta );
    sb_puts( &b, "}" );
    free( raw );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

/* ---------- safe self-OTA over HID (J75O v1 package) ---------- */

#define OTA_STAGE_MAX 56320u   /* matches BOARD_OTA_STAGE_MAX in firmware/boards/jet75ii/board.h */

static void api_ota_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    const char *hex = j_str( j_get( j, "data" ), NULL );
    if( !hex )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "'data' must be a hex string of a .j75ota package" );
        return;
    }
    size_t hexlen = strlen( hex );
    if( hexlen < 32u || ( hexlen & 1u ) != 0u || hexlen / 2u > 16u + (size_t)OTA_STAGE_MAX )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "bad J75O package hex size" );
        return;
    }
    size_t total = hexlen / 2u;
    uint8_t *pkg = (uint8_t *)malloc( total );
    if( !pkg ) { json_free( (jval_t *)j ); http_reply_error( r, 500, "out of memory" ); return; }
    int n = hex2bytes( hex, pkg, (int)total );
    json_free( (jval_t *)j );
    if( n != (int)total ) { free( pkg ); http_reply_error( r, 400, "bad J75O package hex length" ); return; }
    if( total < 16u || memcmp( pkg, "J75O", 4 ) != 0 || bk_rd16( pkg + 4 ) != 1u || bk_rd16( pkg + 6 ) != 16u )
    {
        free( pkg );
        http_reply_error( r, 400, "not a valid J75O v1 package (.j75ota from build)" );
        return;
    }
    uint32_t raw_len = bk_rd32( pkg + 8 );
    uint32_t crc = bk_rd32( pkg + 12 );
    if( raw_len == 0u || raw_len > (uint32_t)OTA_STAGE_MAX || total != 16u + (size_t)raw_len )
    {
        free( pkg );
        http_reply_error( r, 400, "J75O raw size mismatch or exceeds OTA stage max" );
        return;
    }
    if( backup_crc32( pkg + 16, raw_len ) != crc )
    {
        free( pkg );
        http_reply_error( r, 400, "J75O CRC32 mismatch" );
        return;
    }
    uint32_t max_size = 0;
    uint8_t max_chunk = 56;
    int rc = proto_ota_begin( pf, raw_len, crc, &max_size, &max_chunk );
    if( rc != 0 ) { free( pkg ); reply_proto_fail( r, rc ); return; }
    if( raw_len > max_size || max_chunk == 0u )
    {
        free( pkg );
        http_reply_error( r, 400, "image exceeds device OTA staging limit" );
        return;
    }
    int chunk_size = max_chunk > 56u ? 56 : (int)max_chunk;
    uint32_t off = 0;
    int chunks = 0;
    while( off < raw_len )
    {
        int len = (int)( raw_len - off );
        if( len > chunk_size ) len = chunk_size;
        rc = proto_ota_data( pf, off, pkg + 16u + off, len );
        if( rc != 0 )
        {
            char msg[ 128 ];
            snprintf( msg, sizeof( msg ), "OTA_DATA failed at offset %u (rc %d); old firmware untouched",
                      (unsigned)off, rc );
            free( pkg );
            http_reply_error( r, 502, msg );
            return;
        }
        off += (uint32_t)len;
        chunks++;
    }
    free( pkg );
    uint32_t pages = 0;
    rc = proto_ota_finish( pf, &pages );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"accepted\":true,\"rebooting\":true,\"bytes\":%u,\"crc32\":%u,"
                   "\"chunks\":%d,\"pages\":%u}", raw_len, crc, chunks, pages );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

/* ---------- USB polling mode API (keyboard EP3/EP4 bInterval) ---------- */

static const struct
{
    uint16_t hz;
    const char *label;
} g_usb_poll_modes[ 6 ] = {
    { 8000, "8 kHz (125 ?s)" },
    { 4000, "4 kHz (250 ?s)" },
    { 2000, "2 kHz (500 ?s)" },
    { 1000, "1 kHz (1 ms)" },
    { 500,  "500 Hz (2 ms)" },
    { 250,  "250 Hz (4 ms)" },
};

static void api_usb_poll_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    int mode = 0, hs = 0, fs = 0, hz = 0;
    int rc = proto_get_usb_poll( pf, &mode, &hs, &fs, &hz );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t j;
    sb_init( &j );
    sb_printf( &j, "{\"ok\":true,\"mode\":%d,\"hs_interval\":%d,\"fs_interval\":%d,\"hz\":%d,\"modes\":[",
               mode, hs, fs, hz );
    for( int i = 0; i < 6; i++ )
    {
        if( i ) sb_puts( &j, "," );
        sb_printf( &j, "{\"mode\":%d,\"hz\":%u,\"label\":", i, (unsigned)g_usb_poll_modes[ i ].hz );
        sb_put_json_str( &j, g_usb_poll_modes[ i ].label );
        sb_puts( &j, "}" );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_usb_poll_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    long long mode = j_int( j_get( j, "mode" ), -1 );
    json_free( (jval_t *)j );
    if( mode < 0 || mode > 5 )
    {
        http_reply_error( r, 400, "'mode' must be an integer 0..5 (0=8 kHz, 5=250 Hz)" );
        return;
    }
    int rc = proto_set_usb_poll( pf, (int)mode );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"mode\":%d,\"hz\":%u}", (int)mode,
               (unsigned)g_usb_poll_modes[ mode ].hz );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

/* ---------- virtual analog axes API ---------- */

static void append_axis_json( sb_t *j, int index, const uint8_t *c )
{
    unsigned dz = (unsigned)c[ 6 ] | ( (unsigned)c[ 7 ] << 8 );
    unsigned rng = (unsigned)c[ 8 ] | ( (unsigned)c[ 9 ] << 8 );
    sb_printf( j,
        "{\"index\":%d,\"enabled\":%u,\"source\":%u,\"target\":%u,\"deadzone\":%u,"
        "\"range\":%u,\"curve\":%u,\"invert\":%u,\"max_output\":%u}",
        index, c[ 0 ], c[ 1 ], c[ 2 ], dz, rng, c[ 3 ], c[ 4 ], c[ 5 ] );
}

static void api_axes_get( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    uint8_t axes[ 40 ];
    int rc = proto_get_axes( pf, axes );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":true,\"count\":4,\"axes\":[" );
    for( int i = 0; i < 4; i++ )
    {
        if( i ) sb_puts( &j, "," );
        append_axis_json( &j, i, axes + i * 10 );
    }
    sb_puts( &j, "]}" );
    http_reply_json( r, 200, j.p );
    sb_free( &j );
}

static void api_axis_post( http_req_t *r )
{
    app_t *app = (app_t *)r->user;
    const profile_t *pf = &app->profile;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    int index = (int)j_int( j_get( j, "index" ), -1 );
    if( index < 0 || index > 3 )
    {
        json_free( (jval_t *)j );
        http_reply_error( r, 400, "bad 'index' (0..3)" );
        return;
    }
    uint8_t axes[ 40 ];
    int rc = proto_get_axes( pf, axes );
    if( rc != 0 ) { json_free( (jval_t *)j ); reply_proto_fail( r, rc ); return; }
    const uint8_t *cur = axes + index * 10;
    int en = cur[ 0 ], src = cur[ 1 ], tgt = cur[ 2 ], crv = cur[ 3 ], inv = cur[ 4 ], mx = cur[ 5 ];
    int dz = cur[ 6 ] | ( cur[ 7 ] << 8 );
    int rng = cur[ 8 ] | ( cur[ 9 ] << 8 );
    const char *err = NULL;
    const jval_t *v;
    if( ( v = j_get( j, "enabled" ) ) != NULL ) {
        long long x = j_int( v, -1 ); if( x < 0 || x > 1 ) err = "bad 'enabled' (0|1)"; else en = (int)x;
    }
    if( !err && ( v = j_get( j, "source" ) ) != NULL ) {
        long long x = j_int( v, -1 );
        if( ( x < 0 || x > 79 ) && x != 255 ) err = "bad 'source' (0..79 or 255)"; else src = (int)x;
    }
    if( !err && ( v = j_get( j, "target" ) ) != NULL ) {
        long long x = j_int( v, -1 ); if( x < 0 || x > 6 ) err = "bad 'target' (0..6: mouse X/Y/wheel, gamepad X/Y/Z/Rz)"; else tgt = (int)x;
    }
    if( !err && ( v = j_get( j, "deadzone" ) ) != NULL ) {
        long long x = j_int( v, -1 ); if( x < 0 || x > 1600 ) err = "bad 'deadzone' (0..1600 depth units)"; else dz = (int)x;
    }
    if( !err && ( v = j_get( j, "range" ) ) != NULL ) {
        long long x = j_int( v, -1 ); if( x < 1 || x > 1600 ) err = "bad 'range' (1..1600 depth units)"; else rng = (int)x;
    }
    if( !err && ( v = j_get( j, "curve" ) ) != NULL ) {
        long long x = j_int( v, -1 ); if( x < 0 || x > 3 ) err = "bad 'curve' (0..3)"; else crv = (int)x;
    }
    if( !err && ( v = j_get( j, "invert" ) ) != NULL ) {
        long long x = j_int( v, -1 ); if( x < 0 || x > 1 ) err = "bad 'invert' (0|1)"; else inv = (int)x;
    }
    if( !err && ( v = j_get( j, "max_output" ) ) != NULL ) {
        long long x = j_int( v, -1 ); if( x < 1 || x > 127 ) err = "bad 'max_output' (1..127)"; else mx = (int)x;
    }
    if( !err && en && ( src >= 80 || rng <= dz ) )
    {
        err = "enabled axis requires source 0..79 and range > deadzone";
    }
    json_free( (jval_t *)j );
    if( err ) { http_reply_error( r, 400, err ); return; }
    uint8_t c[ 10 ];
    c[ 0 ] = (uint8_t)en; c[ 1 ] = (uint8_t)src; c[ 2 ] = (uint8_t)tgt;
    c[ 3 ] = (uint8_t)crv; c[ 4 ] = (uint8_t)inv; c[ 5 ] = (uint8_t)mx;
    c[ 6 ] = (uint8_t)( dz & 0xFF ); c[ 7 ] = (uint8_t)( ( dz >> 8 ) & 0xFF );
    c[ 8 ] = (uint8_t)( rng & 0xFF ); c[ 9 ] = (uint8_t)( ( rng >> 8 ) & 0xFF );
    rc = proto_set_axis( pf, index, c );
    if( rc == 0 ) rc = proto_save_axes( pf );
    if( rc != 0 ) { reply_proto_fail( r, rc ); return; }
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"saved\":true,\"axis\":" );
    append_axis_json( &b, index, c );
    sb_puts( &b, "}" );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

/* ---------- host-fed Lua metrics API ---------- */

static void api_script_host( http_req_t *r )
{
    static double audio = 0.0, cpu = 0.0, temp = 0.0;
    const jval_t *j = body_json( r );
    if( !j ) { http_reply_error( r, 400, "invalid JSON body" ); return; }
    const jval_t *v;
    const char *err = NULL;
    if( ( v = j_get( j, "audio" ) ) != NULL ) {
        double x = j_num( v, -1 ); if( x < 0 || x > 1 ) err = "bad 'audio' (0..1)"; else audio = x;
    }
    if( !err && ( v = j_get( j, "cpu" ) ) != NULL ) {
        double x = j_num( v, -1 ); if( x < 0 || x > 1 ) err = "bad 'cpu' (0..1)"; else cpu = x;
    }
    if( !err && ( v = j_get( j, "temp" ) ) != NULL ) {
        double x = j_num( v, -1 ); if( x < 0 || x > 1 ) err = "bad 'temp' (0..1)"; else temp = x;
    }
    json_free( (jval_t *)j );
    if( err ) { http_reply_error( r, 400, err ); return; }
    lua_engine_set_host( audio, cpu, temp );
    sb_t b;
    sb_init( &b );
    sb_printf( &b, "{\"ok\":true,\"audio\":%g,\"cpu\":%g,\"temp\":%g}", audio, cpu, temp );
    http_reply_json( r, 200, b.p );
    sb_free( &b );
}

/* ---------- main ---------- */

static void usage( const char *argv0 )
{
    printf( "cfgd " CFGD_VERSION " - local HTTP config server for custom HID devices\n"
            "Usage: %s [options]\n"
            "  --port N          TCP port on 127.0.0.1 (default 8756)\n"
            "  --bind ADDR       bind address (default 127.0.0.1)\n"
            "  --profile P       profile id (profiles/<id>.json) or path to profile JSON (default jet75ii)\n"
            "  --web DIR         serve web panel from DIR instead of the bundled ./web\n"
            "  --no-open         do not open the browser automatically\n"
            "  --help            show this help\n"
            "Environment: CFGD_NO_OPEN=1 same as --no-open, CFGD_PROFILE sets default profile.\n",
            argv0 );
}

static int resolve_profile_path( const char *arg, char *out, size_t out_sz )
{
    if( strchr( arg, '/' ) || strchr( arg, '\\' ) || ends_with( arg, ".json" ) )
    {
        if( path_exists( arg ) )
        {
            snprintf( out, out_sz, "%s", arg );
            return 0;
        }
        return -1;
    }
    char rel[ 600 ];
    snprintf( rel, sizeof( rel ), "profiles/%s.json", arg );
    return resolve_data_file( NULL, rel, out, out_sz );
}

int main( int argc, char **argv )
{
#ifdef _WIN32
    SetUnhandledExceptionFilter( crash_filter );
#endif
    app_t *app = (app_t *)calloc( 1, sizeof( app_t ) );
    if( !app )
    {
        fprintf( stderr, "cfgd: out of memory\n" );
        return 1;
    }
    int port = 8756;
    snprintf( app->bind, sizeof( app->bind ), "127.0.0.1" );
    const char *profile_arg = getenv( "CFGD_PROFILE" );
    if( !profile_arg || !profile_arg[ 0 ] ) profile_arg = "jet75ii";

    for( int i = 1; i < argc; i++ )
    {
        const char *a = argv[ i ];
        if( strcmp( a, "--help" ) == 0 || strcmp( a, "-h" ) == 0 )
        {
            usage( argv[ 0 ] );
            free( app );
            return 0;
        }
        else if( strcmp( a, "--port" ) == 0 && i + 1 < argc )
        {
            uint32_t v = 0;
            if( parse_u32( argv[ ++i ], &v ) != 0 || v == 0 || v > 65535 )
            {
                fprintf( stderr, "cfgd: bad --port\n" );
                free( app );
                return 2;
            }
            port = (int)v;
        }
        else if( strcmp( a, "--bind" ) == 0 && i + 1 < argc )
        {
            snprintf( app->bind, sizeof( app->bind ), "%s", argv[ ++i ] );
        }
        else if( strcmp( a, "--profile" ) == 0 && i + 1 < argc )
        {
            profile_arg = argv[ ++i ];
        }
        else if( strcmp( a, "--web" ) == 0 && i + 1 < argc )
        {
            snprintf( app->web_dir, sizeof( app->web_dir ), "%s", argv[ ++i ] );
            size_t n = strlen( app->web_dir );
            while( n > 1 && ( app->web_dir[ n - 1 ] == '/' || app->web_dir[ n - 1 ] == '\\' ) )
            {
                app->web_dir[ --n ] = '\0';
            }
            app->has_web_override = 1;
        }
        else if( strcmp( a, "--no-open" ) == 0 )
        {
            app->no_open = 1;
        }
        else
        {
            fprintf( stderr, "cfgd: unknown argument '%s' (try --help)\n", a );
            free( app );
            return 2;
        }
    }
    {
        const char *env_no = getenv( "CFGD_NO_OPEN" );
        if( env_no && env_no[ 0 ] && strcmp( env_no, "0" ) != 0 ) app->no_open = 1;
    }

    char err[ 256 ];
    if( resolve_profile_path( profile_arg, app->profile_path, sizeof( app->profile_path ) ) != 0 )
    {
        fprintf( stderr, "cfgd: profile '%s' not found (looked in profiles/)\n", profile_arg );
        free( app );
        return 2;
    }
    if( profile_load( app->profile_path, &app->profile, err, sizeof( err ) ) != 0 )
    {
        fprintf( stderr, "cfgd: %s\n", err );
        free( app );
        return 2;
    }
    if( !app->has_web_override )
    {
        char probe[ 1024 ];
        if( resolve_data_file( NULL, "web/index.html", probe, sizeof( probe ) ) != 0 )
        {
            fprintf( stderr, "cfgd: web panel not found (web/index.html next to cfgd or in CWD)\n" );
            profile_free( &app->profile );
            free( app );
            return 2;
        }
    }
    else
    {
        char probe[ 1200 ];
        snprintf( probe, sizeof( probe ), "%s/index.html", app->web_dir );
        if( !path_exists( probe ) )
        {
            fprintf( stderr, "cfgd: web panel not found in %s\n", app->web_dir );
            profile_free( &app->profile );
            free( app );
            return 2;
        }
    }

    char token_path[ 1024 ];
    token_load_or_create( token_path, sizeof( token_path ) );
    snprintf( app->url, sizeof( app->url ), "http://%s:%d/?token=%s",
              ( strcmp( app->bind, "0.0.0.0" ) == 0 ) ? "127.0.0.1" : app->bind, port, g_api_token );

    /* scripts directory next to the web panel */
    {
        char probe[ 1100 ];
        if( resolve_data_file( NULL, "scripts/rainbow_wave.lua", probe, sizeof( probe ) ) == 0 )
        {
            char *s1 = strrchr( probe, '/' );
            char *s2 = strrchr( probe, '\\' );
            char *s = ( s1 > s2 ) ? s1 : s2;
            if( s ) *s = 0;
            snprintf( app->scripts_dir, sizeof( app->scripts_dir ), "%s", probe );
        }
        else
        {
            snprintf( app->scripts_dir, sizeof( app->scripts_dir ), "scripts" );
        }
    }

    http_route_t routes[] = {
        { "GET",  "/api/profile",    api_profile },
        { "GET",  "/api/status",     api_status },
        { "GET",  "/api/info",       api_info },
        { "GET",  "/api/usb_poll",      api_usb_poll_get },
        { "POST", "/api/usb_poll",      api_usb_poll_post },
        { "POST", "/api/ping",       api_ping },
        { "POST", "/api/read",       api_read },
        { "POST", "/api/raw",        api_raw },
        { "POST", "/api/enter_boot", api_enter_boot },
        { "POST", "/api/reboot",     api_reboot },
        { "GET",  "/api/keys/state",  api_keys_state },
        { "GET",  "/api/keys/config", api_keys_config_get },
        { "POST", "/api/keys/config", api_keys_config_post },
        { "POST", "/api/keys/calibrate", api_keys_calibrate },
        { "GET",  "/api/keys/fullcal",  api_fullcal_get },
        { "POST", "/api/keys/fullcal/start",  api_fullcal_start },
        { "POST", "/api/keys/fullcal/finish", api_fullcal_finish },
        { "POST", "/api/keys/reset",  api_keys_reset },
        { "POST", "/api/keys/mode",   api_keys_mode },
        { "POST", "/api/keys/save",   api_keys_save },
        { "GET",  "/api/keymap",      api_keymap_get },
        { "POST", "/api/keymap",      api_keymap_post },
        { "GET",  "/api/lighting",    api_lighting_get },
        { "POST", "/api/lighting",    api_lighting_post },
        { "GET",  "/api/lighting/perkey",  api_lighting_perkey_get },
        { "POST", "/api/lighting/perkey",  api_lighting_perkey_post },
        { "GET",  "/api/scripts",           api_scripts_list },
        { "GET",  "/api/scripts/file",      api_script_file_get },
        { "POST", "/api/scripts/file",      api_script_file_post },
        { "POST", "/api/scripts/params",    api_script_params },
        { "POST", "/api/scripts/host",      api_script_host },
        { "POST", "/api/scripts/run",       api_script_run },
        { "POST", "/api/scripts/stop",      api_script_stop },
        { "GET",  "/api/scripts/status",    api_script_status },
        { "POST", "/api/inject/kbd",        api_inject_kbd },
        { "POST", "/api/inject/consumer",   api_inject_consumer },
        { "POST", "/api/inject/mouse",      api_inject_mouse },
        { "GET",  "/api/macros",            api_macros_get },
        { "POST", "/api/macro",             api_macro_post },
        { "POST", "/api/macro/play",        api_macro_play },
        { "POST", "/api/macro/stop",        api_macro_stop },
        { "GET",  "/api/profiles",          api_profiles_get },
        { "POST", "/api/profile/switch",    api_profile_switch_post },
        { "POST", "/api/profile/store",     api_profile_store_post },
        { "POST", "/api/profile/name",      api_profile_rename_post },
        { "POST", "/api/profile/clear",     api_profile_clear_post },
        { "GET",  "/api/combos",            api_combos_get },
        { "POST", "/api/combo",             api_combo_post },
        { "GET",  "/api/axes",              api_axes_get },
        { "POST", "/api/axis",              api_axis_post },
        { "GET",  "/api/backup",            api_backup_get },
        { "POST", "/api/restore",           api_restore_post },
        { "POST", "/api/ota",               api_ota_post },
        { "GET",  "/api/mouse",             api_mouse_get },
        { "POST", "/api/mouse/dpi",         api_mouse_dpi },
        { "POST", "/api/mouse/rate",        api_mouse_rate },
        { "POST", "/api/mouse/flags",       api_mouse_flags },
        { "POST", "/api/mouse/debounce",    api_mouse_debounce },
        { "POST", "/api/mouse/sleep",       api_mouse_sleep },
        { "POST", "/api/mouse/button",      api_mouse_button },
        { "POST", "/api/mouse/profile",     api_mouse_profile },
        { "POST", "/api/mouse/profile/rename", api_mouse_profile_rename },
        { "GET",  "/api/mouse/macros",     api_mouse_macros_get },
        { "POST", "/api/mouse/macro",      api_mouse_macro_post },
        { "GET",  "/api/mouse/combo",      api_mouse_combo_get },
        { "POST", "/api/mouse/combo",      api_mouse_combo_post },
        { "GET",  "*",               handle_static },
    };

    combo_load( );
    g_stop = 0;
#ifndef _WIN32
    signal( SIGPIPE, SIG_IGN );
    signal( SIGCHLD, SIG_IGN );
    struct sigaction sa;
    memset( &sa, 0, sizeof( sa ) );
    sa.sa_handler = sig_handler;
    sigaction( SIGINT, &sa, NULL );
    sigaction( SIGTERM, &sa, NULL );
#else
    SetConsoleCtrlHandler( ctrl_handler, TRUE );
#endif

    printf( "cfgd " CFGD_VERSION " - profile '%s' (%s)\n", app->profile.name, app->profile.id );
    printf( "cfgd: device %04X:%04X, upgrader %04X:%04X\n",
            app->profile.vid, app->profile.pid, app->profile.upgrader_vid, app->profile.upgrader_pid );
    printf( "cfgd: panel %s\n", app->url );
    printf( "cfgd: API token: %s (saved in %s)\n", g_api_token, token_path );
    fflush( stdout );

    /* No browser tab: on Windows the panel opens in an embedded WebView2 window (own native
     * window), on other platforms the server runs and the URL is printed for an external UI. */
    int n_routes = (int)( sizeof( routes ) / sizeof( routes[ 0 ] ) );
#ifdef _WIN32
    int rc = run_desktop_ui( app->url, app->bind, port, routes, n_routes, app, &g_stop );
#else
    int rc = http_run( app->bind, port, routes, n_routes, app, &g_stop );
#endif
    lua_engine_stop( );
    printf( "cfgd: stopped\n" );
    profile_free( &app->profile );
    free( app );
    return rc == 0 ? 0 : 1;
}
