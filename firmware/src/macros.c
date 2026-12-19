/* macros.c - persistent keyboard macros + runtime player.
 *
 * Storage blob layout (little-endian, packed):
 *   magic 'J75M' u32, version u16, size u16, slots[MACROS_SLOTS] macro_def_t, crc32 u32.
 * The runtime player is intentionally small and non-blocking: macros_tick() is called
 * from keys_poll() on every new Hall scan; delay steps wait on api_time_ms().
 */
#include <string.h>
#include "api/api.h"
#include "board.h"
#include "macros.h"

#define MACROS_MAGIC    0x4D35374Au              /* 'J','7','5','M' LE */
#define MACROS_VERSION  1u

typedef struct
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    macro_def_t slots[ MACROS_SLOTS ];
    uint32_t crc32;
} __attribute__((packed)) macros_blob_t;

/* layout must stay byte-stable for the chunked host protocol */
typedef char macro_def_size_check[ ( sizeof( macro_def_t ) == 276 ) ? 1 : -1 ];
typedef char macros_blob_size_check[ ( sizeof( macros_blob_t ) <= BOARD_MACROS_FLASH_LEN ) ? 1 : -1 ];

static uint8_t blob_buf[ BOARD_MACROS_FLASH_LEN ] __attribute__((aligned(4)));
static macro_def_t g_slots[ MACROS_SLOTS ];
static uint8_t slots_loaded_ok;

typedef struct
{
    uint8_t  running;
    uint8_t  mode;
    uint8_t  loop;
    uint8_t  held;
    uint8_t  waiting;
    uint8_t  idx;
    uint32_t wait_until;
    uint8_t  bitmap[ 16 ];
    uint8_t  mods;
    uint16_t consumer;
    uint16_t system;
    uint8_t  mouse_buttons;
} macro_run_t;

static macro_run_t runs[ MACROS_SLOTS ];
static int32_t pending_dx, pending_dy, pending_wheel;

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

static macros_blob_t *blob( void )
{
    return (macros_blob_t *)blob_buf;
}

static int step_valid( const macro_step_t *s )
{
    switch( s->op )
    {
        case MACRO_OP_END:
            return 1;
        case MACRO_OP_KEY:
            return ( ( s->flags & 0xFEu ) == 0u && s->a <= 127u ) ? 1 : 0;
        case MACRO_OP_DELAY:
            return 1;
        case MACRO_OP_CONSUMER:
        case MACRO_OP_SYSTEM:
            return ( ( s->flags & 0xFEu ) == 0u ) ? 1 : 0;
        case MACRO_OP_MOUSE:
            return ( ( s->flags & 0xF8u ) == 0u ) ? 1 : 0;
        default:
            return 0;
    }
}

static int slot_valid( const macro_def_t *d )
{
    int i;
    if( d->count > MACROS_MAX_STEPS ) return 0;
    for( i = 0; i < (int)d->count; i++ )
    {
        if( !step_valid( &d->steps[ i ] ) ) return 0;
    }
    return 1;
}

void macros_init( void )
{
    int i;
    memset( g_slots, 0, sizeof( g_slots ) );
    memset( blob_buf, 0, sizeof( blob_buf ) );
    memcpy( blob_buf, (const void *)BOARD_MACROS_FLASH_ADDR, BOARD_MACROS_FLASH_LEN );
    slots_loaded_ok = 0;
    {
        const macros_blob_t *b = (const macros_blob_t *)blob_buf;
        if( b->magic == MACROS_MAGIC && b->version == MACROS_VERSION &&
            b->size == (uint16_t)sizeof( macros_blob_t ) &&
            b->crc32 == crc32_calc( blob_buf, (uint32_t)sizeof( macros_blob_t ) - 4u ) )
        {
            int ok = 1;
            for( i = 0; i < (int)MACROS_SLOTS; i++ )
            {
                if( !slot_valid( &b->slots[ i ] ) ) { ok = 0; break; }
            }
            if( ok )
            {
                memcpy( g_slots, b->slots, sizeof( g_slots ) );
                slots_loaded_ok = 1;
            }
        }
    }
    memset( runs, 0, sizeof( runs ) );
    pending_dx = pending_dy = pending_wheel = 0;
}

int macros_loaded_ok( void )
{
    return slots_loaded_ok ? 1 : 0;
}

const uint8_t *macros_slot_raw( uint8_t slot )
{
    if( slot >= MACROS_SLOTS ) return 0;
    return (const uint8_t *)&g_slots[ slot ];
}

int macros_chunk_write( uint8_t slot, uint16_t offset, const uint8_t *data, uint16_t len )
{
    if( slot >= MACROS_SLOTS || !data || offset > (uint16_t)MACRO_DEF_SIZE ||
        len > 60u || (uint32_t)offset + (uint32_t)len > (uint32_t)MACRO_DEF_SIZE )
    {
        return -1;
    }
    memcpy( (uint8_t *)&g_slots[ slot ] + offset, data, len );
    return 0;
}

int macros_validate_all( void )
{
    int i;
    for( i = 0; i < (int)MACROS_SLOTS; i++ )
    {
        if( !slot_valid( &g_slots[ i ] ) ) return -1;
    }
    return 0;
}

int macros_save( void )
{
    macros_blob_t *b;
    uint32_t crc;
    if( macros_validate_all( ) != 0 ) return -1;
    memset( blob_buf, 0, sizeof( blob_buf ) );
    b = blob( );
    b->magic = MACROS_MAGIC;
    b->version = MACROS_VERSION;
    b->size = (uint16_t)sizeof( macros_blob_t );
    memcpy( b->slots, g_slots, sizeof( g_slots ) );
    crc = crc32_calc( blob_buf, (uint32_t)sizeof( macros_blob_t ) - 4u );
    b->crc32 = crc;
    if( api_flash_write( BOARD_MACROS_FLASH_ADDR, blob_buf, BOARD_MACROS_FLASH_LEN ) != 0 ) return -2;
    /* verify readback */
    memcpy( blob_buf, (const void *)BOARD_MACROS_FLASH_ADDR, BOARD_MACROS_FLASH_LEN );
    b = blob( );
    if( b->magic != MACROS_MAGIC || b->crc32 != crc ) return -2;
    return 0;
}

/* ---- runtime player ---- */

static void stop_slot( uint8_t slot )
{
    memset( &runs[ slot ], 0, sizeof( runs[ slot ] ) );
}

static void start_slot( uint8_t slot, uint8_t mode, uint8_t loop, uint8_t held )
{
    if( slot >= MACROS_SLOTS ) return;
    if( !slot_valid( &g_slots[ slot ] ) ) return;   /* never play partially written/invalid data */
    stop_slot( slot );
    runs[ slot ].running = 1;
    runs[ slot ].mode = mode;
    runs[ slot ].loop = loop;
    runs[ slot ].held = held;
    runs[ slot ].idx = 0;
}

void macros_hold( uint8_t slot, int down )
{
    if( slot >= MACROS_SLOTS ) return;
    if( down )
    {
        if( !runs[ slot ].running || runs[ slot ].mode != MACRO_MODE_HOLD )
        {
            start_slot( slot, MACRO_MODE_HOLD, 1, 1 );
        }
        else
        {
            runs[ slot ].held = 1;
        }
    }
    else if( runs[ slot ].running && runs[ slot ].mode == MACRO_MODE_HOLD )
    {
        stop_slot( slot );
    }
}

void macros_toggle( uint8_t slot )
{
    if( slot >= MACROS_SLOTS ) return;
    if( runs[ slot ].running && runs[ slot ].mode == MACRO_MODE_TOGGLE )
    {
        stop_slot( slot );
    }
    else
    {
        start_slot( slot, MACRO_MODE_TOGGLE, 1, 0 );
    }
}

void macros_once( uint8_t slot )
{
    if( slot >= MACROS_SLOTS ) return;
    start_slot( slot, MACRO_MODE_ONCE, 0, 0 );
}

void macros_stop_all( void )
{
    int i;
    for( i = 0; i < (int)MACROS_SLOTS; i++ ) stop_slot( (uint8_t)i );
    pending_dx = pending_dy = pending_wheel = 0;
}

int macros_running( uint8_t slot )
{
    return slot < MACROS_SLOTS ? runs[ slot ].running : 0;
}

static void run_key_step( uint8_t slot, const macro_step_t *s )
{
    macro_run_t *r = &runs[ slot ];
    if( s->flags & 1u )
    {
        if( s->a != 0u && s->a <= 127u )
            r->bitmap[ s->a >> 3 ] |= (uint8_t)( 1u << ( s->a & 7u ) );
        r->mods |= s->b;
    }
    else
    {
        if( s->a != 0u && s->a <= 127u )
            r->bitmap[ s->a >> 3 ] &= (uint8_t)~( 1u << ( s->a & 7u ) );
        r->mods &= (uint8_t)~s->b;
    }
}

void macros_tick( uint32_t now_ms )
{
    int si;
    for( si = 0; si < (int)MACROS_SLOTS; si++ )
    {
        macro_run_t *r = &runs[ si ];
        const macro_def_t *d = &g_slots[ si ];
        int guard = 0;
        if( !r->running ) continue;
        if( r->waiting )
        {
            if( (int32_t)( now_ms - r->wait_until ) < 0 ) continue;
            r->waiting = 0;
        }
        if( d->count > MACROS_MAX_STEPS )
        {
            stop_slot( (uint8_t)si );
            continue;
        }
        while( r->running && guard++ < 64 )
        {
            const macro_step_t *s;
            if( r->idx >= MACROS_MAX_STEPS )
            {
                stop_slot( (uint8_t)si );
                break;
            }
            if( r->idx >= d->count )
            {
                if( r->loop )
                {
                    r->idx = 0;
                    continue;
                }
                stop_slot( (uint8_t)si );
                break;
            }
            s = &d->steps[ r->idx++ ];
            if( !step_valid( s ) )
            {
                stop_slot( (uint8_t)si );
                break;
            }
            switch( s->op )
            {
                case MACRO_OP_END:
                    stop_slot( (uint8_t)si );
                    break;
                case MACRO_OP_KEY:
                    run_key_step( (uint8_t)si, s );
                    break;
                case MACRO_OP_DELAY:
                {
                    uint16_t ms = (uint16_t)( s->a | ( (uint16_t)s->b << 8 ) );
                    if( ms != 0u )
                    {
                        r->wait_until = now_ms + ms;
                        r->waiting = 1;
                        guard = 1000;       /* pause this slot until the delay expires */
                    }
                    break;
                }
                case MACRO_OP_CONSUMER:
                {
                    uint16_t u = (uint16_t)( s->a | ( (uint16_t)s->b << 8 ) );
                    if( s->flags & 1u ) r->consumer = u;
                    else if( r->consumer == u ) r->consumer = 0;
                    break;
                }
                case MACRO_OP_SYSTEM:
                {
                    uint16_t u = (uint16_t)( s->a | ( (uint16_t)s->b << 8 ) );
                    if( s->flags & 1u ) r->system = u;
                    else if( r->system == u ) r->system = 0;
                    break;
                }
                case MACRO_OP_MOUSE:
                    if( s->flags & 1u ) r->mouse_buttons = (uint8_t)( s->a & 0x1Fu );
                    if( s->flags & 2u )
                    {
                        pending_dx += s->x;
                        pending_dy += s->y;
                        if( pending_dx > 32767 ) pending_dx = 32767;
                        if( pending_dx < -32768 ) pending_dx = -32768;
                        if( pending_dy > 32767 ) pending_dy = 32767;
                        if( pending_dy < -32768 ) pending_dy = -32768;
                    }
                    if( s->flags & 4u )
                    {
                        pending_wheel += s->wheel;
                        if( pending_wheel > 32767 ) pending_wheel = 32767;
                        if( pending_wheel < -32768 ) pending_wheel = -32768;
                    }
                    break;
                default:
                    r->idx = d->count;
                    break;
            }
            if( r->waiting ) break;
        }
    }
}

void macros_merge_kbd( uint8_t *mods, uint8_t bitmap[ 16 ], uint16_t *consumer, uint16_t *system )
{
    int si, b;
    for( si = 0; si < (int)MACROS_SLOTS; si++ )
    {
        macro_run_t *r = &runs[ si ];
        if( !r->running ) continue;
        *mods |= r->mods;
        for( b = 0; b < 16; b++ ) bitmap[ b ] |= r->bitmap[ b ];
        if( *consumer == 0 && r->consumer != 0 ) *consumer = r->consumer;
        if( *system == 0 && r->system != 0 ) *system = r->system;
    }
}

void macros_get_mouse( uint8_t *buttons, int32_t *dx, int32_t *dy, int32_t *wheel )
{
    int si;
    uint8_t btns = 0;
    for( si = 0; si < (int)MACROS_SLOTS; si++ )
    {
        if( runs[ si ].running ) btns |= runs[ si ].mouse_buttons;
    }
    *buttons = btns;
    *dx = pending_dx;
    *dy = pending_dy;
    *wheel = pending_wheel;
    pending_dx = pending_dy = pending_wheel = 0;
}
