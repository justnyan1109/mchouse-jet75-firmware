/* Virtual analog axes: per-key Hall depth -> mouse relative delta / gamepad axis.
 *
 * Four independent axes share a dedicated flash page at BOARD_AXES_FLASH_ADDR
 * (magic 'J75A' v1, CRC32). Each axis selects a source scan index, target
 * (mouse X/Y/wheel or gamepad X/Y/Z/Rz), deadzone, saturation range, curve
 * preset (linear/soft/hard/S-curve), invert and max output.
 *
 * Depth comes from keys_get_depth() (effective depth after the per-key curve),
 * is normalised through deadzone..range, shaped by the axis curve and emitted:
 *   - mouse targets accumulate fractional deltas and call keys_mouse_add_delta();
 *     max_output = mouse units per 8 ms tick (accumulator keeps smooth slow speeds);
 *   - gamepad targets are summed into report id 6 (X/Y/Z/Rz signed -127..127) and
 *     sent on EP4 when changed (retry on busy).
 * Updates run at ~125 Hz (8 ms ticks) and pause while the USB bus is suspended. */
#include <string.h>
#include "api/api.h"
#include "board.h"
#include "keys.h"
#include "hid.h"
#include "axes.h"

#define AXES_MAGIC     0x4135374Au       /* "J75A" (LE bytes 'J','7','5','A') */
#define AXES_VERSION   1u
#define AXES_BLOB_SIZE 52u               /* 8 header + 4*10 cfg + 4 crc */
#define AXES_TICK_MS   8u
#define AXES_MAX_TICKS 4u
#define AXES_MOUSE_FRAC 1600u

typedef struct __attribute__((packed))
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    axis_cfg_t cfg[ AXES_COUNT ];
    uint32_t crc32;
} axes_blob_t;

typedef char axes_blob_size_check[ ( sizeof( axes_blob_t ) == AXES_BLOB_SIZE ) ? 1 : -1 ];

static axis_cfg_t axes_cfg[ AXES_COUNT ];
static axes_blob_t axes_blob __attribute__((aligned(4)));
static int32_t axis_rem[ AXES_COUNT ];
static int8_t gamepad_pending[ 4 ];
static int8_t gamepad_sent[ 4 ];
static uint8_t gamepad_dirty;
static uint8_t gamepad_resync;
static uint32_t axes_last_ms;

static uint32_t axes_crc32( const uint8_t *p, uint32_t len )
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

uint32_t axes_curve_apply( uint32_t d, uint8_t curve )
{
    if( d >= 1600u ) return 1600u;
    switch( curve )
    {
        case 1u:                              /* soft / ease-out */
        {
            uint32_t e = 1600u - d;
            return 1600u - ( e * e ) / 1600u;
        }
        case 2u:                              /* hard / ease-in */
            return ( d * d ) / 1600u;
        case 3u:                              /* S-curve / smoothstep */
        {
            uint32_t t2 = ( d * d ) / 1600u;
            return ( t2 * ( 4800u - 2u * d ) ) / 1600u;
        }
        default:
            return d;
    }
}

static void axes_defaults( void )
{
    uint8_t i;
    memset( axes_cfg, 0, sizeof( axes_cfg ) );
    for( i = 0; i < (uint8_t)AXES_COUNT; i++ )
    {
        axes_cfg[ i ].enabled = 0;
        axes_cfg[ i ].source = AXIS_SRC_NONE;
        axes_cfg[ i ].target = AXIS_TARGET_MOUSE_X;
        axes_cfg[ i ].deadzone = 100;         /* 0.25 mm */
        axes_cfg[ i ].range = 1200;           /* 3.0 mm saturation */
        axes_cfg[ i ].curve = 0;
        axes_cfg[ i ].invert = 0;
        axes_cfg[ i ].max_output = 16;
    }
}

static int axes_cfg_valid( const axis_cfg_t *c )
{
    if( !c ) return 0;
    if( c->enabled > 1u ) return 0;
    if( c->source >= 80u && c->source != AXIS_SRC_NONE ) return 0;
    if( c->target >= AXIS_TARGET_COUNT ) return 0;
    if( c->deadzone > AXIS_DEPTH_MAX || c->range < 1u || c->range > AXIS_DEPTH_MAX ) return 0;
    if( c->curve > 3u ) return 0;
    if( c->invert > 1u ) return 0;
    if( c->max_output < 1u || c->max_output > 127u ) return 0;
    if( c->enabled && c->range <= c->deadzone ) return 0;
    return 1;
}

static int axes_blob_valid( const axes_blob_t *b )
{
    uint8_t i;
    if( b->magic != AXES_MAGIC || b->version != AXES_VERSION ||
        b->size != (uint16_t)sizeof( axes_blob_t ) ) return 0;
    if( b->crc32 != axes_crc32( (const uint8_t *)b, (uint32_t)sizeof( axes_blob_t ) - 4u ) ) return 0;
    for( i = 0; i < (uint8_t)AXES_COUNT; i++ )
    {
        if( !axes_cfg_valid( &b->cfg[ i ] ) ) return 0;
    }
    return 1;
}

void axes_init( void )
{
    memcpy( &axes_blob, (const void *)BOARD_AXES_FLASH_ADDR, sizeof( axes_blob ) );
    if( axes_blob_valid( &axes_blob ) )
    {
        memcpy( axes_cfg, axes_blob.cfg, sizeof( axes_cfg ) );
    }
    else
    {
        axes_defaults( );
    }
    memset( axis_rem, 0, sizeof( axis_rem ) );
    memset( gamepad_pending, 0, sizeof( gamepad_pending ) );
    memset( gamepad_sent, 0, sizeof( gamepad_sent ) );
    gamepad_dirty = 0;
    gamepad_resync = 0;
    axes_last_ms = api_time_ms( );
}

int axes_get_config( uint8_t index, axis_cfg_t *out )
{
    if( index >= (uint8_t)AXES_COUNT || !out ) return -1;
    *out = axes_cfg[ index ];
    return 0;
}

int axes_set_config( uint8_t index, const axis_cfg_t *cfg )
{
    if( index >= (uint8_t)AXES_COUNT || !axes_cfg_valid( cfg ) ) return -1;
    axes_cfg[ index ] = *cfg;
    axis_rem[ index ] = 0;          /* discard fractional remainder on any config change */
    return 0;
}

int axes_save( void )
{
    uint8_t i;
    memset( &axes_blob, 0, sizeof( axes_blob ) );
    axes_blob.magic = AXES_MAGIC;
    axes_blob.version = AXES_VERSION;
    axes_blob.size = (uint16_t)sizeof( axes_blob_t );
    for( i = 0; i < (uint8_t)AXES_COUNT; i++ ) axes_blob.cfg[ i ] = axes_cfg[ i ];
    axes_blob.crc32 = axes_crc32( (const uint8_t *)&axes_blob, (uint32_t)sizeof( axes_blob ) - 4u );
    if( api_flash_write( BOARD_AXES_FLASH_ADDR, &axes_blob, (uint32_t)sizeof( axes_blob ) ) != 0 ) return -1;
    memcpy( &axes_blob, (const void *)BOARD_AXES_FLASH_ADDR, sizeof( axes_blob ) );
    if( axes_blob.magic != AXES_MAGIC || axes_blob.version != AXES_VERSION ||
        axes_blob.size != (uint16_t)sizeof( axes_blob_t ) ||
        axes_blob.crc32 != axes_crc32( (const uint8_t *)&axes_blob, (uint32_t)sizeof( axes_blob ) - 4u ) )
    {
        return -1;
    }
    return 0;
}

/* Map depth -> curve-shaped level 0..1600 through deadzone..range. */
static uint32_t axes_level( const axis_cfg_t *c, uint16_t depth )
{
    uint32_t x, span;
    if( depth <= c->deadzone || c->range <= c->deadzone ) return 0;
    span = (uint32_t)c->range - (uint32_t)c->deadzone;
    x = ( (uint32_t)( depth - c->deadzone ) * AXIS_DEPTH_MAX ) / span;
    if( x > AXIS_DEPTH_MAX ) x = AXIS_DEPTH_MAX;
    return axes_curve_apply( x, c->curve );
}

static void axes_send_gamepad( void )
{
    uint8_t rep[ 5 ];
    if( !gamepad_dirty ) return;
    rep[ 0 ] = 6;                             /* gamepad report id 6 */
    rep[ 1 ] = (uint8_t)gamepad_pending[ 0 ];
    rep[ 2 ] = (uint8_t)gamepad_pending[ 1 ];
    rep[ 3 ] = (uint8_t)gamepad_pending[ 2 ];
    rep[ 4 ] = (uint8_t)gamepad_pending[ 3 ];
    if( hid_ext_send( rep, 5 ) == 0 )
    {
        memcpy( gamepad_sent, gamepad_pending, sizeof( gamepad_sent ) );
        gamepad_dirty = 0;
        gamepad_resync = 0;
    }
}

void axes_tick( uint32_t now_ms )
{
    uint32_t elapsed, ticks;
    uint8_t i;
    int32_t dx = 0, dy = 0, dl = 0;
    int gp[ 4 ] = { 0, 0, 0, 0 };

    if( api_usb_suspended( ) )
    {
        axes_last_ms = now_ms;
        memset( axis_rem, 0, sizeof( axis_rem ) );
        gamepad_dirty = 0;
        memset( gamepad_pending, 0, sizeof( gamepad_pending ) );
        memset( gamepad_sent, 0, sizeof( gamepad_sent ) );
        gamepad_resync = 1;             /* force one fresh report (also zero) on resume */
        return;
    }

    elapsed = now_ms - axes_last_ms;
    if( elapsed < AXES_TICK_MS )
    {
        axes_send_gamepad( );
        return;
    }
    ticks = elapsed / AXES_TICK_MS;
    if( ticks > AXES_MAX_TICKS ) ticks = AXES_MAX_TICKS;
    axes_last_ms += ticks * AXES_TICK_MS;
    if( ( now_ms - axes_last_ms ) > ( AXES_TICK_MS * 2u ) ) axes_last_ms = now_ms;

    for( i = 0; i < (uint8_t)AXES_COUNT; i++ )
    {
        const axis_cfg_t *c = &axes_cfg[ i ];
        uint32_t level;
        int sign;
        if( !c->enabled )
        {
            axis_rem[ i ] = 0;
            continue;
        }
        {
            uint16_t sd = ( c->source == AXIS_SRC_NONE ) ? keys_axis_depth( i )
                                                        : keys_get_depth( (int)c->source );
            level = axes_level( c, sd );
        }
        sign = c->invert ? -1 : 1;
        if( c->target <= AXIS_TARGET_MOUSE_WHEEL )
        {
            int32_t total = (int32_t)level * (int32_t)c->max_output * (int32_t)ticks + axis_rem[ i ];
            int32_t delta = total / (int32_t)AXES_MOUSE_FRAC;
            axis_rem[ i ] = total % (int32_t)AXES_MOUSE_FRAC;
            delta *= sign;
            if( c->target == AXIS_TARGET_MOUSE_X ) dx += delta;
            else if( c->target == AXIS_TARGET_MOUSE_Y ) dy += delta;
            else dl += delta;
        }
        else
        {
            int t = (int)c->target - (int)AXIS_TARGET_GPAD_X;
            int val = (int)( ( level * (uint32_t)c->max_output + 800u ) / 1600u ) * sign;
            gp[ t ] += val;
        }
    }
    if( dx || dy || dl ) keys_mouse_add_delta( (int)dx, (int)dy, (int)dl );

    {
        int t;
        for( t = 0; t < 4; t++ )
        {
            int v = gp[ t ];
            int8_t s;
            if( v > 127 ) v = 127;
            if( v < -127 ) v = -127;
            s = (int8_t)v;
            gamepad_pending[ t ] = s;
            if( s != gamepad_sent[ t ] ) gamepad_dirty = 1;
        }
        if( gamepad_resync ) gamepad_dirty = 1;
    }
    axes_send_gamepad( );
}
