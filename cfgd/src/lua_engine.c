/* cfgd - host-side Lua lighting effect engine.
 * Runs a Lua 5.4 script at ~25 fps on a worker thread: reads key depths over HID, calls
 * frame(ctx) with helpers, then sends the resulting 80-key RGB frame as live colours
 * (protocol 0x50, RAM only, keyboard returns to its built-in effect after 1 s without frames). */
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

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#define FRAME_MS        40          /* 25 fps */
#define MAX_SCRIPT_SIZE (256 * 1024)
#define FRAME_BUDGET    2500000     /* Lua instructions per frame before aborting */

typedef struct
{
    lua_State *L;
    uint8_t buf[ 80 ][ 3 ];
    int budget;
    int set_calls;
} frame_ctx_t;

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

#ifdef _WIN32
static HANDLE g_thread;
static DWORD WINAPI engine_thread( LPVOID p );
#else
static pthread_t g_thread;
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

/* inject_kbd(mods, usage_or_name, ...) or inject_kbd(mods, {usage, ...}) */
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
        int rc = proto_inject_mouse( g_pf, (uint8_t)( buttons & 0x1F ), sx, sy, sw );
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

static void lua_hook( lua_State *L, lua_Debug *ar )
{
    (void)ar;
    frame_ctx_t *fc = *(frame_ctx_t **)lua_getextraspace( L );
    if( g_stop ) luaL_error( L, "stopped" );
    if( !fc ) return;
    fc->budget -= 10000;
    if( fc->budget <= 0 ) luaL_error( L, "script is too slow (instruction limit per frame)" );
}

static void set_error( const char *msg )
{
    snprintf( g_error, sizeof( g_error ), "%s", msg ? msg : "unknown error" );
}

/* create Lua state, load libraries, block unsafe globals */
static lua_State *new_state( frame_ctx_t *fc, int *err )
{
    *err = 0;
    lua_State *L = luaL_newstate( );
    if( !L ) { *err = -1; return NULL; }
    if( lua_getextraspace( L ) )
    {
        *(frame_ctx_t **)lua_getextraspace( L ) = fc;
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
    return L;
}

/* read script file into malloc'd buffer */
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
                         const script_param_val_t *vals, int nvals )
{
    int n = 0;
    lua_getglobal( L, "params" );
    if( !lua_istable( L, -1 ) ) { lua_pop( L, 1 ); if( ndefs ) *ndefs = 0; return; }
    lua_pushnil( L );
    while( lua_next( L, -2 ) != 0 )
    {
        if( lua_type( L, -2 ) == LUA_TSTRING && lua_istable( L, -1 ) )
        {
            const char *key = lua_tostring( L, -2 );
            if( defs && n < max_defs )
            {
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
            (void)vals; (void)nvals;
            n++;
        }
        lua_pop( L, 1 );
    }
    lua_pop( L, 1 );
    if( ndefs ) *ndefs = n;
}

int lua_script_params( const char *scripts_dir, const char *name,
                       script_param_def_t *defs, int max_defs, char *err, size_t err_sz )
{
    if( err && err_sz ) err[ 0 ] = 0;
    if( !valid_name( name ) ) { if( err ) snprintf( err, err_sz, "bad script name" ); return -1; }
    size_t len = 0;
    char *src = load_script_file( scripts_dir, name, &len );
    if( !src ) { if( err ) snprintf( err, err_sz, "script not found" ); return -1; }
    frame_ctx_t fc;
    memset( &fc, 0, sizeof( fc ) );
    int e = 0;
    lua_State *L = new_state( &fc, &e );
    if( !L ) { free( src ); return -1; }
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
        int n = 0;
        read_params( L, defs, &n, max_defs, NULL, 0 );
        rc = n;
    }
    lua_close( L );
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

/* Update keys table depth/pressed fields, build pressed/released tables, set ctx.t/dt. */
static void prepare_frame( lua_State *L, frame_ctx_t *fc, int keys_ref, int ctx_ref,
                           const uint16_t *depths_scan, const int *key_scan, int nkeys,
                           double t, double dt, uint8_t *prev_pressed, int *prev_init )
{
    /* keys table: each entry has scan index, update depth/pressed */
    lua_rawgeti( L, LUA_REGISTRYINDEX, keys_ref );     /* keys */
    for( int i = 0; i < nkeys; i++ )
    {
        int scan = key_scan[ i ];
        int d = ( scan >= 0 && scan < 80 ) ? (int)depths_scan[ scan ] : 0;
        lua_rawgeti( L, -1, i + 1 );                   /* keys, key */
        lua_pushinteger( L, d );
        lua_setfield( L, -2, "depth" );
        int pressed = ( d >= 120 ) ? 1 : 0;
        lua_pushboolean( L, pressed );
        lua_setfield( L, -2, "pressed" );
        lua_pop( L, 1 );
    }
    lua_pop( L, 1 );                                   /* pop keys */

    lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );      /* ctx */
    lua_pushnumber( L, t );
    lua_setfield( L, -2, "t" );
    lua_pushnumber( L, dt );
    lua_setfield( L, -2, "dt" );

    lua_newtable( L );                                 /* ctx, pressed */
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
        }
    }
    lua_setfield( L, -2, "pressed" );

    lua_newtable( L );                                 /* ctx, released */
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
        }
    }
    lua_setfield( L, -2, "released" );
    lua_pop( L, 1 );                                   /* pop ctx */

    for( int i = 0; i < nkeys; i++ )
    {
        int scan = key_scan[ i ];
        int d = ( scan >= 0 && scan < 80 ) ? (int)depths_scan[ scan ] : 0;
        prev_pressed[ i ] = ( d >= 120 ) ? 1 : 0;
    }
    *prev_init = 1;
}

static void engine_main( void )
{
    frame_ctx_t fc;
    memset( &fc, 0, sizeof( fc ) );
    g_fps = 0;
    g_error[ 0 ] = 0;
    size_t len = 0;
    char *src = load_script_file( g_scripts_dir, g_name, &len );
    if( !src ) { set_error( "script not found" ); goto done; }
    int e = 0;
    lua_State *L = new_state( &fc, &e );
    if( !L ) { free( src ); set_error( "out of memory (Lua state)" ); goto done; }
    fc.L = L;
    fc.budget = FRAME_BUDGET;

    if( luaL_loadbuffer( L, src, len, g_name ) != LUA_OK )
    {
        set_error( lua_tostring( L, -1 ) );
        lua_close( L ); free( src ); goto done;
    }
    free( src );
    if( lua_pcall( L, 0, 0, 0 ) != LUA_OK )
    {
        set_error( lua_tostring( L, -1 ) );
        lua_close( L ); goto done;
    }
    lua_getglobal( L, "frame" );
    if( !lua_isfunction( L, -1 ) )
    {
        set_error( "script must define function frame(ctx)" );
        lua_close( L ); goto done;
    }
    lua_pop( L, 1 );

    /* apply parameter overrides into ctx.param */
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
                lua_setfield( L, -5, key );            /* param[key] = value (stack: ctx,param,params,key,value,num) */
            }
            lua_pop( L, 1 );
        }
    }
    lua_pop( L, 1 );                                   /* pop params */
    lua_setfield( L, -2, "param" );

    /* ctx.host: live metrics fed from POST /api/scripts/host (0..1 each) */
    lua_newtable( L );
    lua_pushnumber( L, (double)g_host_audio / 1000.0 ); lua_setfield( L, -2, "audio" );
    lua_pushnumber( L, (double)g_host_cpu / 1000.0 );   lua_setfield( L, -2, "cpu" );
    lua_pushnumber( L, (double)g_host_temp / 1000.0 );  lua_setfield( L, -2, "temp" );
    lua_setfield( L, -2, "host" );

    /* helpers with frame_ctx upvalue */
    lua_pushlightuserdata( L, &fc );
    lua_pushcclosure( L, l_set, 1 );  lua_setfield( L, -2, "set" );
    lua_pushlightuserdata( L, &fc );
    lua_pushcclosure( L, l_fill, 1 ); lua_setfield( L, -2, "fill" );
    lua_pushlightuserdata( L, &fc );
    lua_pushcclosure( L, l_get, 1 );  lua_setfield( L, -2, "get" );

    /* build ctx.keys from profile layout */
    lua_newtable( L );                                 /* keys */
    int key_scan[ 80 ];
    int nkeys = 0;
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

            lua_newtable( L );                         /* key */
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

    lua_pushcfunction( L, l_hsv );   lua_setglobal( L, "hsv" );
    lua_pushcfunction( L, l_mix );   lua_setglobal( L, "mix" );
    lua_pushcfunction( L, l_clamp ); lua_setglobal( L, "clamp" );
    lua_pushcfunction( L, l_inject_kbd );      lua_setglobal( L, "inject_kbd" );
    lua_pushcfunction( L, l_inject_mouse );    lua_setglobal( L, "inject_mouse" );
    lua_pushcfunction( L, l_inject_consumer ); lua_setglobal( L, "inject_consumer" );
    int ctx_ref = luaL_ref( L, LUA_REGISTRYINDEX );    /* pops ctx */

    /* find keys table ref via ctx.keys */
    lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
    lua_getfield( L, -1, "keys" );
    int keys_ref = luaL_ref( L, LUA_REGISTRYINDEX );
    lua_pop( L, 1 );

    uint16_t depths[ 80 ];
    uint8_t prev_pressed[ 80 ];
    memset( prev_pressed, 0, sizeof( prev_pressed ) );
    memset( depths, 0, sizeof( depths ) );
    int prev_init = 0;
    uint64_t t0 = now_ms( );
    uint64_t prev = t0;
    uint64_t fps_mark = t0;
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

        prepare_frame( L, &fc, keys_ref, ctx_ref, depths, key_scan, nkeys, t, dt, prev_pressed, &prev_init );

        /* refresh ctx.host with the latest externally fed metrics */
        lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
        lua_getfield( L, -1, "host" );
        lua_pushnumber( L, (double)g_host_audio / 1000.0 ); lua_setfield( L, -2, "audio" );
        lua_pushnumber( L, (double)g_host_cpu / 1000.0 );   lua_setfield( L, -2, "cpu" );
        lua_pushnumber( L, (double)g_host_temp / 1000.0 );  lua_setfield( L, -2, "temp" );
        lua_pop( L, 2 );

        lua_getglobal( L, "frame" );
        lua_rawgeti( L, LUA_REGISTRYINDEX, ctx_ref );
        if( lua_pcall( L, 1, 0, 0 ) != LUA_OK )
        {
            set_error( lua_tostring( L, -1 ) );
            lua_pop( L, 1 );
            break;
        }
        rc = proto_live_frame( g_pf, (const uint8_t *)fc.buf );
        if( rc != 0 )
        {
            char msg[ 128 ];
            snprintf( msg, sizeof( msg ), "live colour send failed (%d)", rc );
            set_error( msg );
            break;
        }
        fps_frames++;
        if( fstart - fps_mark >= 1000 )
        {
            g_fps = (double)fps_frames * 1000.0 / (double)( fstart - fps_mark );
            fps_frames = 0;
            fps_mark = fstart;
        }
        uint64_t elapsed = now_ms( ) - fstart;
        if( elapsed < FRAME_MS && !g_stop ) sleep_ms( (int)( FRAME_MS - elapsed ) );
    }
    lua_close( L );
done:
    g_fps = 0;
    g_running = 0;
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

void lua_engine_stop( void )
{
    g_stop = 1;
    if( g_thread_valid )
    {
#ifdef _WIN32
        WaitForSingleObject( g_thread, 3000 );
        CloseHandle( g_thread );
#else
        pthread_join( g_thread, NULL );
#endif
        g_thread_valid = 0;
    }
    g_running = 0;
}

int lua_engine_start( const profile_t *pf, const char *scripts_dir, const char *name,
                      const script_param_val_t *vals, int nvals, char *err, size_t err_sz )
{
    if( err && err_sz ) err[ 0 ] = 0;
    if( !valid_name( name ) ) { if( err ) snprintf( err, err_sz, "bad script name" ); return -1; }
    if( nvals > SCRIPT_MAX_PARAMS ) nvals = SCRIPT_MAX_PARAMS;
    g_pf = pf;
    /* quick syntax/load validation before spawning the thread so errors come back synchronously */
    size_t len = 0;
    char *src = load_script_file( scripts_dir, name, &len );
    if( !src ) { if( err ) snprintf( err, err_sz, "script not found" ); return -1; }
    frame_ctx_t fc;
    memset( &fc, 0, sizeof( fc ) );
    int e = 0;
    lua_State *L = new_state( &fc, &e );
    if( !L ) { free( src ); if( err ) snprintf( err, err_sz, "out of memory" ); return -1; }
    fc.L = L; fc.budget = 5000000;
    int ok = 0;
    if( luaL_loadbuffer( L, src, len, name ) != LUA_OK )
    {
        if( err ) snprintf( err, err_sz, "%s", lua_tostring( L, -1 ) );
    }
    else if( lua_pcall( L, 0, 0, 0 ) != LUA_OK )
    {
        if( err ) snprintf( err, err_sz, "%s", lua_tostring( L, -1 ) );
    }
    else
    {
        lua_getglobal( L, "frame" );
        if( !lua_isfunction( L, -1 ) )
        {
            if( err ) snprintf( err, err_sz, "script must define function frame(ctx)" );
        }
        else ok = 1;
    }
    lua_close( L );
    free( src );
    if( !ok ) return -1;

    lua_engine_stop( );
    g_pf = pf;
    snprintf( g_scripts_dir, sizeof( g_scripts_dir ), "%s", scripts_dir );
    snprintf( g_name, sizeof( g_name ), "%s", name );
    if( nvals > 0 && vals ) memcpy( g_vals, vals, (size_t)nvals * sizeof( vals[ 0 ] ) );
    g_nvals = nvals;
    g_stop = 0;
    g_running = 1;
    g_error[ 0 ] = 0;
#ifdef _WIN32
    g_thread = CreateThread( NULL, 0, engine_thread, NULL, 0, NULL );
    if( !g_thread ) { g_running = 0; if( err ) snprintf( err, err_sz, "cannot start thread" ); return -1; }
#else
    if( pthread_create( &g_thread, NULL, engine_thread, NULL ) != 0 )
    {
        g_running = 0; if( err ) snprintf( err, err_sz, "cannot start thread" ); return -1;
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
    if( name && name_sz ) snprintf( name, name_sz, "%s", g_name );
    if( running ) *running = g_running ? 1 : 0;
    if( fps ) *fps = g_fps;
    if( error && err_sz ) snprintf( error, err_sz, "%s", g_error );
}
