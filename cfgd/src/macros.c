#include "macros.h"

#include <stdio.h>
#include <string.h>

enum
{
    MACRO_OP_END = 0,
    MACRO_OP_KEY = 1,
    MACRO_OP_DELAY = 2,
    MACRO_OP_CONSUMER = 3,
    MACRO_OP_SYSTEM = 4,
    MACRO_OP_MOUSE = 5
};

static int clamp_int( long long v, int lo, int hi )
{
    if( v < lo ) return lo;
    if( v > hi ) return hi;
    return (int)v;
}

static void put_bool( sb_t *j, int v )
{
    sb_puts( j, v ? "true" : "false" );
}

static int fail( char *err, size_t err_sz, int index, const char *msg )
{
    if( err && err_sz )
    {
        if( index >= 0 ) snprintf( err, err_sz, "step %d: %s", index + 1, msg );
        else snprintf( err, err_sz, "%s", msg );
    }
    return -1;
}

int macro_build_from_json( const jval_t *steps, const char *name, int max_steps, int name_len,
                           uint8_t out[ CFGD_MACRO_DEF_SIZE ], char *err, size_t err_sz )
{
    if( !out || !steps || j_type( steps ) != J_ARR )
        return fail( err, err_sz, -1, "need 'steps' array" );
    if( max_steps < 1 || max_steps > CFGD_MACRO_MAX_STEPS ) max_steps = CFGD_MACRO_MAX_STEPS;
    if( name_len < 1 || name_len > CFGD_MACRO_NAME_LEN ) name_len = CFGD_MACRO_NAME_LEN;
    if( !name ) name = "";
    if( strlen( name ) > (size_t)name_len )
        return fail( err, err_sz, -1, "name too long" );

    int count = j_len( steps );
    if( count < 0 || count > max_steps )
        return fail( err, err_sz, -1, "too many steps" );

    memset( out, 0, CFGD_MACRO_DEF_SIZE );
    out[ 0 ] = (uint8_t)count;
    memcpy( out + 4, name, strlen( name ) );

    for( int i = 0; i < count; i++ )
    {
        const jval_t *s = j_at( steps, i );
        uint8_t *d = out + CFGD_MACRO_STEPS_OFF + CFGD_MACRO_STEP_SIZE * i;
        if( !s || j_type( s ) != J_OBJ )
            return fail( err, err_sz, i, "step must be an object" );
        const char *op = j_str( j_get( s, "op" ), "" );
        if( strcmp( op, "key" ) == 0 )
        {
            long long down = j_bool( j_get( s, "down" ), 1 );
            long long usage = j_int( j_get( s, "usage" ), 0 );
            long long mods = j_int( j_get( s, "mods" ), 0 );
            if( usage < 0 || usage > 127 )
                return fail( err, err_sz, i, "key usage must be 0..127" );
            d[ 0 ] = MACRO_OP_KEY;
            d[ 1 ] = down ? 1 : 0;
            d[ 2 ] = (uint8_t)usage;
            d[ 3 ] = (uint8_t)clamp_int( mods, 0, 255 );
        }
        else if( strcmp( op, "delay" ) == 0 )
        {
            int ms = clamp_int( j_int( j_get( s, "ms" ), 0 ), 0, 65535 );
            d[ 0 ] = MACRO_OP_DELAY;
            d[ 2 ] = (uint8_t)( ms & 0xFF );
            d[ 3 ] = (uint8_t)( ( ms >> 8 ) & 0xFF );
        }
        else if( strcmp( op, "consumer" ) == 0 || strcmp( op, "system" ) == 0 )
        {
            long long down = j_bool( j_get( s, "down" ), 1 );
            long long usage = j_int( j_get( s, "usage" ), 0 );
            if( usage < 0 || usage > 65535 )
                return fail( err, err_sz, i, "usage must be 0..65535" );
            d[ 0 ] = strcmp( op, "consumer" ) == 0 ? MACRO_OP_CONSUMER : MACRO_OP_SYSTEM;
            d[ 1 ] = down ? 1 : 0;
            d[ 2 ] = (uint8_t)( usage & 0xFF );
            d[ 3 ] = (uint8_t)( ( usage >> 8 ) & 0xFF );
        }
        else if( strcmp( op, "mouse" ) == 0 )
        {
            uint8_t flags = 0;
            const jval_t *v;
            if( ( v = j_get( s, "buttons" ) ) != NULL )
            {
                long long b = j_int( v, 0 );
                if( b < 0 || b > 31 ) return fail( err, err_sz, i, "mouse buttons must be 0..31" );
                flags |= 1u;
                d[ 2 ] = (uint8_t)b;
            }
            if( j_get( s, "dx" ) != NULL || j_get( s, "dy" ) != NULL )
            {
                flags |= 2u;
                d[ 4 ] = (uint8_t)(int8_t)clamp_int( j_int( j_get( s, "dx" ), 0 ), -128, 127 );
                d[ 5 ] = (uint8_t)(int8_t)clamp_int( j_int( j_get( s, "dy" ), 0 ), -128, 127 );
            }
            if( ( v = j_get( s, "wheel" ) ) != NULL )
            {
                flags |= 4u;
                d[ 6 ] = (uint8_t)(int8_t)clamp_int( j_int( v, 0 ), -128, 127 );
            }
            if( flags == 0u )
                return fail( err, err_sz, i, "mouse step needs buttons, dx/dy or wheel" );
            d[ 0 ] = MACRO_OP_MOUSE;
            d[ 1 ] = flags;
        }
        else if( strcmp( op, "end" ) == 0 )
        {
            d[ 0 ] = MACRO_OP_END;
        }
        else
        {
            return fail( err, err_sz, i, "unknown op (key/delay/consumer/system/mouse/end)" );
        }
    }
    return 0;
}

void macro_append_slot_json( sb_t *j, int slot, const uint8_t *raw, int max_steps, int name_len )
{
    if( max_steps < 1 || max_steps > CFGD_MACRO_MAX_STEPS ) max_steps = CFGD_MACRO_MAX_STEPS;
    if( name_len < 1 || name_len > CFGD_MACRO_NAME_LEN ) name_len = CFGD_MACRO_NAME_LEN;
    char name[ CFGD_MACRO_NAME_LEN + 1 ];
    memset( name, 0, sizeof( name ) );
    memcpy( name, raw + 4, (size_t)name_len );
    int count = raw[ 0 ];
    if( count > max_steps ) count = max_steps;
    sb_printf( j, "{\"slot\":%d,\"count\":%d,\"name\":", slot, count );
    sb_put_json_str( j, name );
    sb_puts( j, ",\"steps\":[" );
    for( int i = 0; i < count; i++ )
    {
        const uint8_t *s = raw + CFGD_MACRO_STEPS_OFF + CFGD_MACRO_STEP_SIZE * i;
        uint8_t op = s[ 0 ], flags = s[ 1 ], a = s[ 2 ], b = s[ 3 ];
        int x = (int)(int8_t)s[ 4 ], y = (int)(int8_t)s[ 5 ], wheel = (int)(int8_t)s[ 6 ];
        if( i ) sb_puts( j, "," );
        switch( op )
        {
            case MACRO_OP_KEY:
                sb_puts( j, "{\"op\":\"key\",\"down\":" ); put_bool( j, flags & 1u );
                sb_printf( j, ",\"usage\":%u,\"mods\":%u}", (unsigned)a, (unsigned)b );
                break;
            case MACRO_OP_DELAY:
                sb_printf( j, "{\"op\":\"delay\",\"ms\":%u}", (unsigned)( a | ( b << 8 ) ) );
                break;
            case MACRO_OP_CONSUMER:
            case MACRO_OP_SYSTEM:
                sb_printf( j, "{\"op\":\"%s\",\"down\":%s,\"usage\":%u}",
                           op == MACRO_OP_CONSUMER ? "consumer" : "system",
                           ( flags & 1u ) ? "true" : "false",
                           (unsigned)( a | ( b << 8 ) ) );
                break;
            case MACRO_OP_MOUSE:
                sb_puts( j, "{\"op\":\"mouse\"" );
                if( flags & 1u ) sb_printf( j, ",\"buttons\":%u", (unsigned)( a & 0x1Fu ) );
                if( flags & 2u ) sb_printf( j, ",\"dx\":%d,\"dy\":%d", x, y );
                if( flags & 4u ) sb_printf( j, ",\"wheel\":%d", wheel );
                sb_puts( j, "}" );
                break;
            default:
                sb_puts( j, "{\"op\":\"end\"}" );
                break;
        }
    }
    sb_puts( j, "]}" );
}
