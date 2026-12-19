/* cfgd - host-side Lua 5.4 scripting engine (live lighting + automation over HID).
 *
 * Unified script model (backward compatible with lighting-only scripts):
 *   optional handlers: init(ctx), tick(ctx), frame(ctx), on_press(ctx, key), on_release(ctx, key)
 *   - frame(ctx): draw live colours with ctx.set/fill/get; only changed 20-key chunks are sent
 *     (plus a low-rate keepalive), and scripts without frame send no live colour traffic at all;
 *   - tick(ctx): called every loop (~25 fps); on_press/on_release receive the key table;
 *   - init(ctx): called once after top-level; a script with only init is a one-shot script.
 *   Helpers: hsv(), mix(), clamp(), print() -> status log; injections inject_kbd/inject_mouse/
 *   inject_consumer; device actions macro_play(slot), macro_stop(), switch_profile(slot).
 * Memory is capped via a custom lua_Alloc; stop/status are mutex-protected. */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "lua_engine.h"
#include "proto.h"
#include "util.h"
#include "json.h"

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdarg.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

#define FRAME_MS        40          /* 25 fps */
#define MAX_SCRIPT_SIZE (256 * 1024)
#define FRAME_BUDGET    2500000     /* Lua instructions per frame before aborting */
#define LUA_MEM_LIMIT   (24u * 1024u * 1024u)
#define LOG_SIZE        2048

typedef struct
{
    lua_State *L;
    uint8_t buf[ 80 ][ 3 ];
    int budget;
    int set_calls;
} frame_ctx_t;

typedef struct
{
    frame_ctx_t *fc;
    size_t mem_used;
    size_t mem_limit;
    int check_stop;
} lua_env_t;

static const profile_t *g_pf;
static char g_scripts_dir[ 1024 ];
static char g_name[ 64 ];
static char g_error[ 256 ];
static script_param_val_t g_vals[ SCRIPT_MAX_PARAMS ];
static int g_nvals;
static volatile int g_running;
static volatile int g_stop;
static double g_fps;
static volatile int g_host_audio;
static volatile int g_host_cpu;
static volatile int g_host_temp;
static int g_thread_valid;
static char g_log[ LOG_SIZE ];
static int g_log_len;

#ifdef _WIN32
static HANDLE g_thread;
static SRWLOCK g_lock = SRWLOCK_INIT;
#define LOCK()   AcquireSRWLockExclusive( &g_lock )
#define UNLOCK() ReleaseSRWLockExclusive( &g_lock )
static DWORD WINAPI engine_thread( LPVOID p );
#else
static pthread_t g_thread;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK()   pthread_mutex_lock( &g_lock )
#define UNLOCK() pthread_mutex_unlock( &g_lock )
static void *engine_thread( void *p );
#endif

static int valid_name( const char *name )
{
    if( !name || !name[ 0 ] || strlen( name ) > 48 ) return 0;
    for( const char *p = name; *p; p++ )
    {
        char c = *p;
        if( !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) ||
               ( c >= '0' && c <= '9' ) || c == '_' || c == '-' ) )
            return 0;
    }
    return 1;
}

static double clampd( double v, double lo, double hi )
{
    if( v < lo ) return lo;
    if( v > hi ) return hi;
    return v;
}

static void set_error( const char *msg )
{
    LOCK( );
    snprintf( g_error, sizeof( g_error ), "%s", msg ? msg : "unknown error" );
    UNLOCK( );
}

static void log_append( const char *line, size_t len )
{
    if( len == 0 ) return;
    LOCK( );
    if( len > LOG_SIZE - 1 ) len = LOG_SIZE - 1;
    if( g_log_len + (int)len > LOG_SIZE - 1 )
    {
        int drop = g_log_len + (int)len - ( LOG_SIZE - 1 );
        if( drop > g_log_len ) drop = g_log_len;
        memmove( g_log, g_log + drop, (size_t)( g_log_len - drop ) );
        g_log_len -= drop;
    }
    memcpy( g_log + g_log_len, line, len );
    g_log_len += (int)len;
    g_log[ g_log_len ] = 0;
    UNLOCK( );
}

static int push_rgb( lua_State *L, double r, double g, double b )
{
    lua_pushinteger( L, (lua_Integer)( clampd( r, 0.0, 255.0 ) + 0.5 ) );
    lua_pushinteger( L, (lua_Integer)( clampd( g, 0.0, 255.0 ) + 0.5 ) );
    lua_pushinteger( L, (lua_Integer)( clampd( b, 0.0, 255.0 ) + 0.5 ) );
    return 3;
}

static int l_hsv( lua_State *L )
{
    double h = luaL_optnumber( L, 1, 0.0 );
    double s = clampd( luaL_optnumber( L, 2, 1.0 ), 0.0, 1.0 );
    double v = clampd( luaL_optnumber( L, 3, 1.0 ), 0.0, 1.0 );
    h = fmod( h, 360.0 );
    if( h < 0.0 ) h += 360.0;
    double c = v * s;
    double hp = h / 60.0;
    double x = c * ( 1.0 - fabs( fmod( hp, 2.0 ) - 1.0 ) );
    double r = 0, g = 0, b = 0;
    if( hp < 1 ) { r = c; g = x; }
    else if( hp < 2 ) { r = x; g = c; }
    else if( hp < 3 ) { g = c; b = x; }
    else if( hp < 4 ) { g = x; b = c; }
    else if( hp < 5 ) { r = x; b = c; }
    else { r = c; b = x; }
    double m = v - c;
    return push_rgb( L, ( r + m ) * 255.0, ( g + m ) * 255.0, ( b + m ) * 255.0 );
}

static int l_mix( lua_State *L )
{
    double a = luaL_checknumber( L, 1 );
    double b = luaL_checknumber( L, 2 );
    double t = luaL_optnumber( L, 3, 0.5 );
    lua_pushnumber( L, a + ( b - a ) * t );
    return 1;
}

static int l_clamp( lua_State *L )
{
    double x = luaL_checknumber( L, 1 );
    double lo = luaL_optnumber( L, 2, 0.0 );
    double hi = luaL_optnumber( L, 3, 1.0 );
    lua_pushnumber( L, clampd( x, lo, hi ) );
    return 1;
}

static int l_print( lua_State *L )
{
    char line[ 512 ];
    size_t pos = 0;
    int n = lua_gettop( L );
    for( int i = 1; i <= n; i++ )
    {
        size_t slen = 0;
        const char *s = luaL_tolstring( L, i, &slen );
        if( i > 1 && pos < sizeof( line ) - 1 ) line[ pos++ ] = '\t';
        if( s && slen > 0 && pos < sizeof( line ) - 2 )
        {
            size_t avail = sizeof( line ) - 2 - pos;
            if( slen > avail ) slen = avail;
            memcpy( line + pos, s, slen );
            pos += slen;
        }
        lua_pop( L, 1 );
    }
    line[ pos++ ] = '\n';
    log_append( line, pos );
    return 0;
}

static int l_set( lua_State *L )
{
    frame_ctx_t *fc = (frame_ctx_t *)lua_touserdata( L, lua_upvalueindex( 1 ) );
    int idx = (int)luaL_checknumber( L, 1 );
    int r = (int)( clampd( luaL_optnumber( L, 2, 0 ), 0.0, 255.0 ) + 0.5 );
    int g = (int)( clampd( luaL_optnumber( L, 3, 0 ), 0.0, 255.0 ) + 0.5 );
    int b = (int)( clampd( luaL_optnumber( L, 4, 0 ), 0.0, 255.0 ) + 0.5 );
    if( fc && idx >= 0 && idx < 80 )
    {
        fc->buf[ idx ][ 0 ] = (uint8_t)r;
        fc->buf[ idx ][ 1 ] = (uint8_t)g;
        fc->buf[ idx ][ 2 ] = (uint8_t)b;
        fc->set_calls++;
    }
    return 0;
}

static int l_fill( lua_State *L )
{
    frame_ctx_t *fc = (frame_ctx_t *)lua_touserdata( L, lua_upvalueindex( 1 ) );
    int r = (int)( clampd( luaL_optnumber( L, 1, 0 ), 0.0, 255.0 ) + 0.5 );
    int g = (int)( clampd( luaL_optnumber( L, 2, 0 ), 0.0, 255.0 ) + 0.5 );
    int b = (int)( clampd( luaL_optnumber( L, 3, 0 ), 0.0, 255.0 ) + 0.5 );
    if( fc )
    {
        for( int i = 0; i < 80; i++ )
        {
            fc->buf[ i ][ 0 ] = (uint8_t)r;
            fc->buf[ i ][ 1 ] = (uint8_t)g;
            fc->buf[ i ][ 2 ] = (uint8_t)b;
        }
        fc->set_calls++;
    }
    return 0;
}

static int l_get( lua_State *L )
{
    frame_ctx_t *fc = (frame_ctx_t *)lua_touserdata( L, lua_upvalueindex( 1 ) );
    int idx = (int)luaL_checknumber( L, 1 );
    if( !fc || idx < 0 || idx >= 80 ) { lua_pushinteger( L, 0 ); lua_pushinteger( L, 0 ); lua_pushinteger( L, 0 ); return 3; }
    lua_pushinteger( L, fc->buf[ idx ][ 0 ] );
    lua_pushinteger( L, fc->buf[ idx ][ 1 ] );
    lua_pushinteger( L, fc->buf[ idx ][ 2 ] );
    return 3;
}

static int usage_from_value( lua_State *L, int idx )
{
    if( lua_type( L, idx ) == LUA_TSTRING )
    {
        const char *s = lua_tostring( L, idx );
        char c0 = s[ 0 ];
        if( ( c0 >= 'a' && c0 <= 'z' ) || ( c0 >= 'A' && c0 <= 'Z' ) )
        {
            if( s[ 1 ] == 0 ) return 0x04 + ( ( c0 >= 'a' ? c0 - 'a' : c0 - 'A' ) );
        }
        if( c0 >= '1' && c0 <= '9' && s[ 1 ] == 0 ) return 0x1E + ( c0 - '1' );
        if( c0 == '0' && s[ 1 ] == 0 ) return 0x27;
        if( s[ 1 ] == 0 )
        {
            switch( c0 )
            {
                case '-': return 0x2D; case '=': return 0x2E; case '[': return 0x2F;
                case ']': return 0x30; case '\\': return 0x31; case ';': return 0x33;
                case '\'': return 0x34; case '`': return 0x35; case ',': return 0x36;
                case '.': return 0x37; case '/': return 0x38; case ' ': return 0x2C;
            }
        }
        static const struct { const char *name; int usage; } tab[] = {
            { "ENTER", 0x28 }, { "RETURN", 0x28 }, { "ESC", 0x29 }, { "ESCAPE", 0x29 },
            { "BACKSPACE", 0x2A }, { "TAB", 0x2B }, { "SPACE", 0x2C }, { "CAPSLOCK", 0x39 },
            { "UP", 0x52 }, { "DOWN", 0x51 }, { "LEFT", 0x50 }, { "RIGHT", 0x4F },
            { "DELETE", 0x4C }, { "HOME", 0x4A }, { "END", 0x4D }, { "PGUP", 0x4B }, { "PGDN", 0x4E },
            { "F1", 0x3A }, { "F2", 0x3B }, { "F3", 0x3C }, { "F4", 0x3D }, { "F5", 0x3E }, { "F6", 0x3F },
            { "F7", 0x40 }, { "F8", 0x41 }, { "F9", 0x42 }, { "F10", 0x43 }, { "F11", 0x44 }, { "F12", 0x45 },
            { NULL, 0 }
        };
        for( int i = 0; tab[ i ].name; i++ )
        {
            if( strcmp( s, tab[ i ].name ) == 0 ) return tab[ i ].usage;
        }
        return -1;
    }
    return (int)lua_tointeger( L, idx );
}

static int l_inject_kbd( lua_State *L )
{
    if( !g_pf ) return 0;
    int mods = (int)luaL_optinteger( L, 1, 0 );
    uint8_t bitmap[ 16 ];
    memset( bitmap, 0, sizeof( bitmap ) );
    int top = lua_gettop( L );
    for( int i = 2; i <= top; i++ )
    {
        if( lua_istable( L, i ) )
        {
            int n = (int)lua_rawlen( L, i );
            for( int k = 1; k <= n; k++ )
            {
                lua_rawgeti( L, i, k );
                int u = usage_from_value( L, -1 );
                lua_pop( L, 1 );
                if( u >= 1 && u < 128 ) bitmap[ u >> 3 ] |= (uint8_t)( 1u << ( u & 7 ) );
            }
        }
        else
        {
            int u = usage_from_value( L, i );
            if( u >= 1 && u < 128 ) bitmap[ u >> 3 ] |= (uint8_t)( 1u << ( u & 7 ) );
        }
    }
    int rc = proto_inject_kbd( g_pf, (uint8_t)( mods & 0xFF ), bitmap );
    if( rc != 0 ) return luaL_error( L, "inject_kbd failed (%d)", rc );
    return 0;
}

static int l_inject_mouse( lua_State *L )
{
    if( !g_pf ) return 0;
    int buttons = (int)luaL_optinteger( L, 1, 0 );
    int dx = (int)luaL_optinteger( L, 2, 0 );
    int dy = (int)luaL_optinteger( L, 3, 0 );
    int wheel = (int)luaL_optinteger( L, 4, 0 );
    int guard = 0;
    do
    {
        int sx = dx > 127 ? 127 : ( dx < -127 ? -127 : dx );
        int sy = dy > 127 ? 127 : ( dy < -127 ? -127 : dy );
        int sw = wheel > 127 ? 127 : ( wheel < -127 ? -127 : wheel );
        int rc = proto_inject_mouse( g_pf, (uint8_t)( buttons & 0x1F ), (int8_t)sx, (int8_t)sy, (int8_t)sw );
        if( rc != 0 ) return luaL_error( L, "inject_mouse failed (%d)", rc );
        dx -= sx; dy -= sy; wheel -= sw;
    } while( ++guard < 200 && ( dx || dy || wheel ) );
    return 0;
}

static int l_inject_consumer( lua_State *L )
{
    if( !g_pf ) return 0;
    int usage = (int)luaL_optinteger( L, 1, 0 );
    int system = (int)luaL_optinteger( L, 2, 0 );
    int rc = proto_inject_consumer( g_pf, (uint16_t)usage, (uint16_t)system );
    if( rc != 0 ) return luaL_error( L, "inject_consumer failed (%d)", rc );
    return 0;
}

static int l_macro_play( lua_State *L )
{
    if( !g_pf ) return 0;
    int slot = (int)luaL_checkinteger( L, 1 );
    if( slot < 0 || slot > 7 ) return luaL_error( L, "macro_play slot must be 0..7" );
    int rc = proto_macro_play( g_pf, slot );
    if( rc != 0 ) return luaL_error( L, "macro_play failed (%d)", rc );
    return 0;
}

static int l_macro_stop( lua_State *L )
{
    if( g_pf ) (void)proto_macro_stop( g_pf );
    return 0;
}

static int l_switch_profile( lua_State *L )
{
    if( !g_pf ) return 0;
    int slot = (int)luaL_checkinteger( L, 1 );
    if( slot < 0 || slot > 7 ) return luaL_error( L, "switch_profile slot must be 0..7" );
    int active = 0;
    int rc = proto_profile_switch( g_pf, slot, &active );
    if( rc != 0 ) return luaL_error( L, "switch_profile failed (%d)", rc );
    return 0;
}

static void lua_hook( lua_State *L, lua_Debug *ar )
{
    (void)ar;
    lua_env_t *env = *(lua_env_t **)lua_getextraspace( L );
    if( !env ) return;
    if( env->check_stop && g_stop ) luaL_error( L, "stopped" );
    frame_ctx_t *fc = env->fc;
    if( !fc ) return;
    fc->budget -= 10000;
    if( fc->budget <= 0 ) luaL_error( L, "script is too slow (instruction limit per frame)" );
}

static void *lua_alloc_limited( void *ud, void *ptr, size_t osize, size_t nsize )
{
    lua_env_t *env = (lua_env_t *)ud;
    size_t old = ptr ? osize : 0;
    if( !env ) return NULL;
    if( nsize == 0 )
    {
        if( ptr )
        {
            if( env->mem_used >= old ) env->mem_used -= old;
            else env->mem_used = 0;
            free( ptr );
        }
        return NULL;
    }
    if( nsize > old )
    {
        size_t add = nsize - old;
        if( env->mem_used + add > env->mem_limit ) return NULL;
        env->mem_used += add;
    }
    else
    {
        env->mem_used -= ( old - nsize );
    }
    void *p = realloc( ptr, nsize );
    if( !p )
    {
        /* restore accounting: realloc kept the old block alive */
        if( nsize > old ) env->mem_used -= ( nsize - old );
        else env->mem_used += ( old - nsize );
    }
    return p;
}

static lua_State *new_state( frame_ctx_t *fc, int check_stop, lua_env_t **env_out, int *err )
{
    *err = 0;
    lua_env_t *env = (lua_env_t *)calloc( 1, sizeof( *env ) );
    if( !env ) { *err = -1; return NULL; }
    env->fc = fc;
    env->mem_limit = LUA_MEM_LIMIT;
    env->check_stop = check_stop;
    lua_State *L = lua_newstate( lua_alloc_limited, env );
    if( !L ) { free( env ); *err = -1; return NULL; }
    if( lua_getextraspace( L ) )
    {
        *(lua_env_t **)lua_getextraspace( L ) = env;
    }
    luaL_openlibs( L );
    static const char *blocked[] = { "io", "os", "package", "debug", "dofile", "loadfile",
                                     "require", "load", "collectgarbage", "warn", NULL };
    for( int i = 0; blocked[ i ]; i++ )
    {
        lua_pushnil( L );
        lua_setglobal( L, blocked[ i ] );
    }
    lua_sethook( L, lua_hook, LUA_MASKCOUNT, 10000 );
    if( env_out ) *env_out = env;
    return L;
}

static void close_state( lua_State *L, lua_env_t *env )
{
    if( L ) lua_close( L );
    free( env );
}

static char *load_script_file( const char *scripts_dir, const char *name, size_t *len_out )
{
    char path[ 1300 ];
    if( !valid_name( name ) ) return NULL;
    snprintf( path, sizeof( path ), "%s/%s.lua", scripts_dir, name );
    size_t len = 0;
    char *src = read_file( path, &len );
    if( src && len > MAX_SCRIPT_SIZE ) { free( src ); return NULL; }
    if( len_out ) *len_out = len;
    return src;
}

static void read_params( lua_State *L, script_param_def_t *defs, int *ndefs, int max_defs,
                         int *too_many )
{
    int n = 0;
    if( too_many ) *too_many = 0;
    lua_getglobal( L, "params" );
    if( !lua_istable( L, -1 ) ) { lua_pop( L, 1 ); if( ndefs ) *ndefs = 0; return; }
    lua_pushnil( L );
    while( lua_next( L, -2 ) != 0 )
    {
        if( lua_type( L, -2 ) == LUA_TSTRING && lua_istable( L, -1 ) )
        {
            if( n >= max_defs )
            {
                if( too_many ) *too_many = 1;
            }
            else if( defs )
            {
                const char *key = lua_tostring( L, -2 );
                script_param_def_t *d = &defs[ n ];
                memset( d, 0, sizeof( *d ) );
                snprintf( d->name, sizeof( d->name ), "%s", key );
                lua_getfield( L, -1, "min" ); d->min = lua_tonumber( L, -1 ); lua_pop( L, 1 );
                lua_getfield( L, -1, "max" ); d->max = lua_tonumber( L, -1 ); lua_pop( L, 1 );
                lua_getfield( L, -1, "default" ); d->def = lua_tonumber( L, -1 ); lua_pop( L, 1 );
                lua_getfield( L, -1, "step" ); d->step = lua_tonumber( L, -1 ); lua_pop( L, 1 );
                lua_getfield( L, -1, "label" );
                const char *lab = lua_tostring( L, -1 );
                if( lab ) snprintf( d->label, sizeof( d->label ), "%s", lab );
                lua_pop( L, 1 );
            }
            n++;
        }
        lua_pop( L, 1 );
    }
    lua_pop( L, 1 );
    if( ndefs ) *ndefs = ( n > max_defs ) ? max_defs : n;
}

int lua_script_params( const char *scripts_dir, const char *name,
                       script_param_def_t *defs, int max_defs, char *err, size_t err_sz )
{
    if( err && err_sz ) err[ 0 ] = 0;
    if( !valid_name( name ) ) { if( err ) snprintf( err, err_sz, "bad script name" ); return -1; }
    if( max_defs < 0 ) max_defs = 0;
    size_t len = 0;
    char *src = load_script_file( scripts_dir, name, &len );
    if( !src ) { if( err ) snprintf( err, err_sz, "script not found" ); return -1; }
    frame_ctx_t fc;
    memset( &fc, 0, sizeof( fc ) );
    int e = 0;
    lua_env_t *env = NULL;
    lua_State *L = new_state( &fc, 0, &env, &e );
    if( !L ) { free( src ); if( err ) snprintf( err, err_sz, "out of memory (Lua state)" ); return -1; }
    fc.L = L;
    fc.budget = FRAME_BUDGET;
    int rc = 0;
    if( luaL_loadbuffer( L, src, len, name ) != LUA_OK )
    {
        if( err ) snprintf( err, err_sz, "%s", lua_tostring( L, -1 ) );
        rc = -1;
    }
    else if( lua_pcall( L, 0, 0, 0 ) != LUA_OK )
    {
        if( err ) snprintf( err, err_sz, "%s", lua_tostring( L, -1 ) );
        rc = -1;
    }
    if( rc == 0 )
    {
        int n = 0, too_many = 0;
        read_params( L, defs, &n, max_defs, &too_many );
        if( too_many )
        {
            if( err ) snprintf( err, err_sz, "too many params (max %d)", max_defs );
            rc = -1;
        }
        else rc = n;
    }
    close_state( L, env );
    free( src );
    return rc;
}

static double param_value( const char *name, const script_param_val_t *vals, int nvals, double def )
{
    for( int i = 0; i < nvals; i++ )
    {
        if( strcmp( vals[ i ].name, name ) == 0 ) return vals[ i ].value;
    }
    return def;
}

/* Update keys table depth/pressed fields, build pressed/released tables, set ctx.t/dt.
 * Also records matrix indices of press/release edges for on_press/on_release handlers. */
static void prepare_frame( lua_State *L, frame_ctx_t *fc, int keys_ref, int ctx_ref,
                           const uint16_t *depths_scan, const int *key_scan, int nkeys,
                           double t, double dt, uint8_t *prev_pressed, int *prev_init,
                           int *ev_press, int *nev_press, int *ev_rel, int *nev_rel )
{
    *nev_press = 0;
    *nev_rel = 0;
    lua_rawgeti( L, LUA_REGISTRYINDEX, keys_ref );
    for( int i = 0; i < nkeys; i++ )
    {
        int scan = key_scan[ i ];
        int d = ( scan >= 0 && scan < 80 ) ? (int)depths_scan[ scan ] : 0;
        lua_rawgeti( L, -1, i + 1 );
        lua_pushinteger( L, d );
        lua_setfield( L, -2, "depth" );
        int pressed = ( d >= 120 ) ? 1 : 0;
        lua_pushboolean( L, pressed );
        lua_setfield( L, -2, "pressed" );
        lua_pop( L, 1 );
    }
    lua_pop( L, 1 );

    lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
    lua_pushnumber( L, t );
    lua_setfield( L, -2, "t" );
    lua_pushnumber( L, dt );
    lua_setfield( L, -2, "dt" );

    lua_newtable( L );
    int np = 0;
    for( int i = 0; i < nkeys; i++ )
    {
        int scan = key_scan[ i ];
        int d = ( scan >= 0 && scan < 80 ) ? (int)depths_scan[ scan ] : 0;
        int pressed = ( d >= 120 ) ? 1 : 0;
        if( pressed && !prev_pressed[ i ] )
        {
            lua_rawgeti( L, LUA_REGISTRYINDEX, keys_ref );
            lua_rawgeti( L, -1, i + 1 );
            lua_getfield( L, -1, "index" );
            lua_Integer idx = lua_tointeger( L, -1 );
            lua_pop( L, 3 );
            lua_pushinteger( L, idx );
            lua_rawseti( L, -2, ++np );
            if( ev_press && *nev_press < 80 ) ev_press[ ( *nev_press )++ ] = (int)idx;
        }
    }
    lua_setfield( L, -2, "pressed" );

    lua_newtable( L );
    int nr = 0;
    for( int i = 0; i < nkeys; i++ )
    {
        int scan = key_scan[ i ];
        int d = ( scan >= 0 && scan < 80 ) ? (int)depths_scan[ scan ] : 0;
        int pressed = ( d >= 120 ) ? 1 : 0;
        if( !pressed && prev_pressed[ i ] && *prev_init )
        {
            lua_rawgeti( L, LUA_REGISTRYINDEX, keys_ref );
            lua_rawgeti( L, -1, i + 1 );
            lua_getfield( L, -1, "index" );
            lua_Integer idx = lua_tointeger( L, -1 );
            lua_pop( L, 3 );
            lua_pushinteger( L, idx );
            lua_rawseti( L, -2, ++nr );
            if( ev_rel && *nev_rel < 80 ) ev_rel[ ( *nev_rel )++ ] = (int)idx;
        }
    }
    lua_setfield( L, -2, "released" );
    lua_pop( L, 1 );

    for( int i = 0; i < nkeys; i++ )
    {
        int scan = key_scan[ i ];
        int d = ( scan >= 0 && scan < 80 ) ? (int)depths_scan[ scan ] : 0;
        prev_pressed[ i ] = ( d >= 120 ) ? 1 : 0;
    }
    *prev_init = 1;
}

static int get_global_ref( lua_State *L, const char *name )
{
    lua_getglobal( L, name );
    if( lua_isfunction( L, -1 ) ) return luaL_ref( L, LUA_REGISTRYINDEX );
    lua_pop( L, 1 );
    return LUA_NOREF;
}

static int call_ctx_handler( lua_State *L, int ref, int ctx_ref )
{
    if( ref == LUA_NOREF ) return 0;
    lua_rawgeti( L, LUA_REGISTRYINDEX, ref );
    lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
    if( lua_pcall( L, 1, 0, 0 ) != LUA_OK )
    {
        set_error( lua_tostring( L, -1 ) );
        lua_pop( L, 1 );
        return -1;
    }
    return 0;
}

static void push_key_table( lua_State *L, int keys_ref, int matrix_idx )
{
    lua_rawgeti( L, LUA_REGISTRYINDEX, keys_ref );
    int n = (int)lua_rawlen( L, -1 );
    for( int i = 1; i <= n; i++ )
    {
        lua_rawgeti( L, -1, i );
        lua_getfield( L, -1, "index" );
        int idx = (int)lua_tointeger( L, -1 );
        lua_pop( L, 1 );
        if( idx == matrix_idx )
        {
            lua_remove( L, -2 );
            return;
        }
        lua_pop( L, 1 );
    }
    lua_pop( L, 1 );
    lua_newtable( L );
}

static int call_key_handler( lua_State *L, int ref, int ctx_ref, int keys_ref, int matrix_idx )
{
    if( ref == LUA_NOREF ) return 0;
    lua_rawgeti( L, LUA_REGISTRYINDEX, ref );
    lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
    push_key_table( L, keys_ref, matrix_idx );
    if( lua_pcall( L, 2, 0, 0 ) != LUA_OK )
    {
        set_error( lua_tostring( L, -1 ) );
        lua_pop( L, 1 );
        return -1;
    }
    return 0;
}

static void engine_main( void )
{
    frame_ctx_t fc;
    memset( &fc, 0, sizeof( fc ) );
    lua_env_t *env = NULL;
    lua_State *L = NULL;
    char *src = NULL;
    int ctx_ref = LUA_NOREF, keys_ref = LUA_NOREF;
    int ref_init = LUA_NOREF, ref_tick = LUA_NOREF, ref_frame = LUA_NOREF;
    int ref_press = LUA_NOREF, ref_release = LUA_NOREF;
    int key_scan[ 80 ];
    int nkeys = 0;
    int failed = 0;

    LOCK( );
    g_fps = 0;
    g_error[ 0 ] = 0;
    UNLOCK( );

    size_t len = 0;
    src = load_script_file( g_scripts_dir, g_name, &len );
    if( !src ) { set_error( "script not found" ); goto done; }
    int e = 0;
    L = new_state( &fc, 1, &env, &e );
    if( !L ) { free( src ); src = NULL; set_error( "out of memory (Lua state)" ); goto done; }
    fc.L = L;
    fc.budget = FRAME_BUDGET;

    if( luaL_loadbuffer( L, src, len, g_name ) != LUA_OK )
    {
        set_error( lua_tostring( L, -1 ) );
        lua_pop( L, 1 );
        failed = 1;
    }
    free( src );
    src = NULL;
    if( !failed && lua_pcall( L, 0, 0, 0 ) != LUA_OK )
    {
        set_error( lua_tostring( L, -1 ) );
        lua_pop( L, 1 );
        failed = 1;
    }
    if( failed ) goto done;

    ref_init = get_global_ref( L, "init" );
    ref_tick = get_global_ref( L, "tick" );
    ref_frame = get_global_ref( L, "frame" );
    ref_press = get_global_ref( L, "on_press" );
    ref_release = get_global_ref( L, "on_release" );
    int any_periodic = ( ref_tick != LUA_NOREF || ref_frame != LUA_NOREF ||
                         ref_press != LUA_NOREF || ref_release != LUA_NOREF );
    if( !any_periodic && ref_init == LUA_NOREF )
    {
        set_error( "script must define init/tick/frame/on_press/on_release" );
        goto done;
    }

    /* ctx table + param table */
    lua_newtable( L );                                 /* ctx */
    lua_newtable( L );                                 /* ctx, param */
    lua_getglobal( L, "params" );
    if( lua_istable( L, -1 ) )
    {
        lua_pushnil( L );
        while( lua_next( L, -2 ) != 0 )
        {
            if( lua_type( L, -2 ) == LUA_TSTRING && lua_istable( L, -1 ) )
            {
                const char *key = lua_tostring( L, -2 );
                lua_getfield( L, -1, "default" );
                double def = lua_tonumber( L, -1 );
                lua_pop( L, 1 );
                lua_getfield( L, -1, "min" ); double mn = lua_tonumber( L, -1 ); lua_pop( L, 1 );
                lua_getfield( L, -1, "max" ); double mx = lua_tonumber( L, -1 ); lua_pop( L, 1 );
                double v = param_value( key, g_vals, g_nvals, def );
                if( mx > mn ) v = clampd( v, mn, mx );
                lua_pushnumber( L, v );
                lua_setfield( L, -5, key );
            }
            lua_pop( L, 1 );
        }
    }
    lua_pop( L, 1 );
    lua_setfield( L, -2, "param" );

    lua_newtable( L );
    lua_pushnumber( L, (double)g_host_audio / 1000.0 ); lua_setfield( L, -2, "audio" );
    lua_pushnumber( L, (double)g_host_cpu / 1000.0 );   lua_setfield( L, -2, "cpu" );
    lua_pushnumber( L, (double)g_host_temp / 1000.0 );  lua_setfield( L, -2, "temp" );
    lua_setfield( L, -2, "host" );

    lua_pushlightuserdata( L, &fc );
    lua_pushcclosure( L, l_set, 1 );  lua_setfield( L, -2, "set" );
    lua_pushlightuserdata( L, &fc );
    lua_pushcclosure( L, l_fill, 1 ); lua_setfield( L, -2, "fill" );
    lua_pushlightuserdata( L, &fc );
    lua_pushcclosure( L, l_get, 1 );  lua_setfield( L, -2, "get" );

    /* build ctx.keys from profile layout */
    lua_newtable( L );
    const jval_t *layout = j_get( g_pf->root, "ui" );
    layout = layout ? j_get( layout, "layout" ) : NULL;
    int nrows = layout ? j_len( layout ) : 0;
    for( int r = 0; r < nrows; r++ )
    {
        const jval_t *row = j_at( layout, r );
        int ncol = row ? j_len( row ) : 0;
        double x = 0.0;
        for( int c = 0; c < ncol; c++ )
        {
            const jval_t *it = j_at( row, c );
            if( !it || j_type( it ) != J_OBJ ) continue;
            if( j_get( it, "gap" ) )
            {
                x += (double)j_int( j_get( it, "gap" ), 1 );
                continue;
            }
            double w = (double)j_int( j_get( it, "w" ), 1 );
            int scan = (int)j_int( j_get( it, "i" ), -1 );
            const char *label = j_str( j_get( it, "label" ), "" );
            if( scan < 0 || scan >= 80 || nkeys >= 80 ) { x += w; continue; }
            int mat = ( scan & 1 ) ? ( ( scan + 78 ) % 80 ) : scan;
            lua_newtable( L );
            lua_pushinteger( L, mat ); lua_setfield( L, -2, "index" );
            lua_pushinteger( L, scan ); lua_setfield( L, -2, "scan" );
            lua_pushstring( L, label ); lua_setfield( L, -2, "name" );
            lua_pushnumber( L, x ); lua_setfield( L, -2, "x" );
            lua_pushinteger( L, r ); lua_setfield( L, -2, "y" );
            lua_pushnumber( L, w ); lua_setfield( L, -2, "w" );
            lua_pushinteger( L, 0 ); lua_setfield( L, -2, "depth" );
            lua_pushboolean( L, 0 ); lua_setfield( L, -2, "pressed" );
            lua_rawseti( L, -2, ++nkeys );
            key_scan[ nkeys - 1 ] = scan;
            x += w;
        }
    }
    lua_setfield( L, -2, "keys" );

    lua_pushcfunction( L, l_hsv );  lua_setglobal( L, "hsv" );
    lua_pushcfunction( L, l_mix );  lua_setglobal( L, "mix" );
    lua_pushcfunction( L, l_clamp ); lua_setglobal( L, "clamp" );
    lua_pushcfunction( L, l_print ); lua_setglobal( L, "print" );
    lua_pushcfunction( L, l_inject_kbd );      lua_setglobal( L, "inject_kbd" );
    lua_pushcfunction( L, l_inject_mouse );    lua_setglobal( L, "inject_mouse" );
    lua_pushcfunction( L, l_inject_consumer ); lua_setglobal( L, "inject_consumer" );
    lua_pushcfunction( L, l_macro_play );      lua_setglobal( L, "macro_play" );
    lua_pushcfunction( L, l_macro_stop );      lua_setglobal( L, "macro_stop" );
    lua_pushcfunction( L, l_switch_profile );  lua_setglobal( L, "switch_profile" );
    ctx_ref = luaL_ref( L, LUA_REGISTRYINDEX );

    lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
    lua_getfield( L, -1, "keys" );
    keys_ref = luaL_ref( L, LUA_REGISTRYINDEX );
    lua_pop( L, 1 );

    if( ref_init != LUA_NOREF )
    {
        lua_rawgeti( L, LUA_REGISTRYINDEX, ref_init );
        lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
        if( lua_pcall( L, 1, 0, 0 ) != LUA_OK )
        {
            set_error( lua_tostring( L, -1 ) );
            lua_pop( L, 1 );
            goto done;
        }
    }
    if( !any_periodic )
    {
        /* one-shot script: top-level and init(ctx) have completed */
        goto done;
    }

    uint16_t depths[ 80 ];
    uint8_t prev_pressed[ 80 ];
    uint8_t sent_buf[ 80 ][ 3 ];
    memset( prev_pressed, 0, sizeof( prev_pressed ) );
    memset( depths, 0, sizeof( depths ) );
    memset( sent_buf, 0xFF, sizeof( sent_buf ) );
    int prev_init = 0;
    uint64_t t0 = now_ms( );
    uint64_t prev = t0;
    uint64_t fps_mark = t0;
    uint64_t last_send = 0;
    int fps_frames = 0;

    while( !g_stop )
    {
        uint64_t fstart = now_ms( );
        double dt = (double)( fstart - prev ) / 1000.0;
        if( dt > 0.2 ) dt = 0.2;
        prev = fstart;
        double t = (double)( fstart - t0 ) / 1000.0;

        int rc = proto_get_u16_array( g_pf, g_pf->cmd_get_depth, depths, 80 );
        if( rc != 0 )
        {
            char msg[ 128 ];
            snprintf( msg, sizeof( msg ), "keyboard depth read failed (%d)", rc );
            set_error( msg );
            break;
        }
        memset( fc.buf, 0, sizeof( fc.buf ) );
        fc.set_calls = 0;
        fc.budget = FRAME_BUDGET;

        int ev_press[ 80 ], ev_rel[ 80 ];
        int nev_press = 0, nev_rel = 0;
        prepare_frame( L, &fc, keys_ref, ctx_ref, depths, key_scan, nkeys, t, dt,
                       prev_pressed, &prev_init, ev_press, &nev_press, ev_rel, &nev_rel );

        lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
        lua_getfield( L, -1, "host" );
        lua_pushnumber( L, (double)g_host_audio / 1000.0 ); lua_setfield( L, -2, "audio" );
        lua_pushnumber( L, (double)g_host_cpu / 1000.0 );   lua_setfield( L, -2, "cpu" );
        lua_pushnumber( L, (double)g_host_temp / 1000.0 );  lua_setfield( L, -2, "temp" );
        lua_pop( L, 2 );

        if( call_ctx_handler( L, ref_tick, ctx_ref ) != 0 ) break;
        int ev_failed = 0;
        for( int i = 0; i < nev_press && !ev_failed; i++ )
        {
            if( call_key_handler( L, ref_press, ctx_ref, keys_ref, ev_press[ i ] ) != 0 ) ev_failed = 1;
        }
        for( int i = 0; i < nev_rel && !ev_failed; i++ )
        {
            if( call_key_handler( L, ref_release, ctx_ref, keys_ref, ev_rel[ i ] ) != 0 ) ev_failed = 1;
        }
        if( ev_failed ) break;

        if( ref_frame != LUA_NOREF )
        {
            if( call_ctx_handler( L, ref_frame, ctx_ref ) != 0 ) break;
            uint64_t nowm = now_ms( );
            int changed = 0, force_all = 0;
            int diffs[ 4 ];
            for( int c = 0; c < 4; c++ )
            {
                int off = c * 20;
                diffs[ c ] = memcmp( fc.buf[ off ], sent_buf[ off ], 20u * 3u ) != 0;
                if( diffs[ c ] ) changed = 1;
            }
            /* keep the firmware live buffer alive (1 s timeout) with a low-rate keepalive */
            if( !changed && ( nowm - last_send ) >= 500u ) force_all = 1;
            if( changed || force_all )
            {
                for( int c = 0; c < 4; c++ )
                {
                    if( !diffs[ c ] && !force_all ) continue;
                    int off = c * 20;
                    rc = proto_live_chunk( g_pf, off, &fc.buf[ off ][ 0 ] );
                    if( rc != 0 )
                    {
                        char msg[ 128 ];
                        snprintf( msg, sizeof( msg ), "live colour send failed (%d)", rc );
                        set_error( msg );
                        failed = 1;
                        break;
                    }
                    memcpy( sent_buf[ off ], fc.buf[ off ], 20u * 3u );
                }
                if( failed ) break;
                last_send = nowm;
            }
        }
        fps_frames++;
        if( fstart - fps_mark >= 1000u )
        {
            double fps = (double)fps_frames * 1000.0 / (double)( fstart - fps_mark );
            LOCK( ); g_fps = fps; UNLOCK( );
            fps_frames = 0;
            fps_mark = fstart;
        }
        uint64_t elapsed = now_ms( ) - fstart;
        if( elapsed < FRAME_MS && !g_stop ) sleep_ms( (int)( FRAME_MS - elapsed ) );
    }

done:
    if( src ) free( src );
    if( L ) close_state( L, env );
    LOCK( );
    g_fps = 0;
    g_running = 0;
    UNLOCK( );
}

#ifdef _WIN32
static DWORD WINAPI engine_thread( LPVOID p )
{
    (void)p;
    engine_main( );
    return 0;
}
#else
static void *engine_thread( void *p )
{
    (void)p;
    engine_main( );
    return NULL;
}
#endif

void lua_engine_set_host( double audio, double cpu, double temp )
{
    if( audio < 0 ) audio = 0;
    if( audio > 1 ) audio = 1;
    if( cpu < 0 ) cpu = 0;
    if( cpu > 1 ) cpu = 1;
    if( temp < 0 ) temp = 0;
    if( temp > 1 ) temp = 1;
    g_host_audio = (int)( audio * 1000.0 + 0.5 );
    g_host_cpu = (int)( cpu * 1000.0 + 0.5 );
    g_host_temp = (int)( temp * 1000.0 + 0.5 );
}

static void engine_reap_finished( void )
{
    if( !g_thread_valid ) return;
#ifdef _WIN32
    if( WaitForSingleObject( g_thread, 0 ) == WAIT_OBJECT_0 )
    {
        CloseHandle( g_thread );
        g_thread_valid = 0;
    }
#else
    if( pthread_tryjoin_np( g_thread, NULL ) == 0 ) g_thread_valid = 0;
#endif
}

void lua_engine_stop( void )
{
    engine_reap_finished( );
    g_stop = 1;
    if( g_thread_valid )
    {
#ifdef _WIN32
        DWORD wr = WaitForSingleObject( g_thread, 5000 );
        if( wr == WAIT_OBJECT_0 )
        {
            CloseHandle( g_thread );
            g_thread_valid = 0;
        }
#else
        for( int i = 0; i < 500; i++ )
        {
            if( pthread_tryjoin_np( g_thread, NULL ) == 0 ) { g_thread_valid = 0; break; }
            sleep_ms( 10 );
        }
#endif
    }
    if( !g_thread_valid )
    {
        LOCK( );
        g_running = 0;
        UNLOCK( );
    }
}

int lua_engine_start( const profile_t *pf, const char *scripts_dir, const char *name,
                      const script_param_val_t *vals, int nvals, char *err, size_t err_sz )
{
    if( err && err_sz ) err[ 0 ] = 0;
    if( !valid_name( name ) ) { if( err ) snprintf( err, err_sz, "bad script name" ); return -1; }
    if( nvals > SCRIPT_MAX_PARAMS ) nvals = SCRIPT_MAX_PARAMS;
    lua_engine_stop( );
    engine_reap_finished( );
    if( g_thread_valid )
    {
        if( err ) snprintf( err, err_sz, "previous script is still stopping" );
        return -1;
    }
    /* synchronous syntax check only; top-level runs once in the worker thread so side
     * effects are never executed twice */
    size_t len = 0;
    char *src = load_script_file( scripts_dir, name, &len );
    if( !src ) { if( err ) snprintf( err, err_sz, "script not found" ); return -1; }
    frame_ctx_t fc;
    memset( &fc, 0, sizeof( fc ) );
    int e = 0;
    lua_env_t *env = NULL;
    lua_State *L = new_state( &fc, 0, &env, &e );
    if( !L ) { free( src ); if( err ) snprintf( err, err_sz, "out of memory (Lua state)" ); return -1; }
    int ok = ( luaL_loadbuffer( L, src, len, name ) == LUA_OK );
    if( !ok && err ) snprintf( err, err_sz, "%s", lua_tostring( L, -1 ) );
    close_state( L, env );
    free( src );
    if( !ok ) return -1;

    LOCK( );
    g_pf = pf;
    snprintf( g_scripts_dir, sizeof( g_scripts_dir ), "%s", scripts_dir );
    snprintf( g_name, sizeof( g_name ), "%s", name );
    if( nvals > 0 && vals ) memcpy( g_vals, vals, (size_t)nvals * sizeof( vals[ 0 ] ) );
    g_nvals = nvals;
    g_stop = 0;
    g_running = 1;
    g_error[ 0 ] = 0;
    g_fps = 0;
    g_log[ 0 ] = 0;
    g_log_len = 0;
    UNLOCK( );

#ifdef _WIN32
    g_thread = CreateThread( NULL, 0, engine_thread, NULL, 0, NULL );
    if( !g_thread )
    {
        LOCK( ); g_running = 0; UNLOCK( );
        if( err ) snprintf( err, err_sz, "cannot start thread" );
        return -1;
    }
#else
    if( pthread_create( &g_thread, NULL, engine_thread, NULL ) != 0 )
    {
        LOCK( ); g_running = 0; UNLOCK( );
        if( err ) snprintf( err, err_sz, "cannot start thread" );
        return -1;
    }
#endif
    g_thread_valid = 1;
    return 0;
}

int lua_engine_running( void )
{
    return g_running ? 1 : 0;
}

void lua_engine_status( char *name, size_t name_sz, int *running, double *fps, char *error, size_t err_sz )
{
    LOCK( );
    if( name && name_sz ) snprintf( name, name_sz, "%s", g_name );
    if( running ) *running = g_running ? 1 : 0;
    if( fps ) *fps = g_fps;
    if( error && err_sz ) snprintf( error, err_sz, "%s", g_error );
    UNLOCK( );
}

void lua_engine_get_log( char *out, size_t out_sz )
{
    if( !out || !out_sz ) return;
    LOCK( );
    snprintf( out, out_sz, "%s", g_log );
    UNLOCK( );
}
