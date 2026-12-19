/* Profile slots manager: metadata page, active slot, switch/store/clear/rename. */
#include <string.h>
#include "api/api_flash.h"
#include "settings.h"
#include "keys.h"
#include "lighting.h"
#include "profiles.h"

#define PROFILES_META_MAGIC    0x5035374Au   /* "J75P" (LE bytes 'J','7','5','P') */
#define PROFILES_META_VERSION  1u

typedef struct __attribute__((packed))
{
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint8_t  active;
    uint8_t  reserved;
    uint8_t  names[ PROFILES_COUNT ][ PROFILES_NAME_LEN ];
    uint32_t crc32;
} profiles_meta_t;

typedef char profiles_meta_size_check[ ( sizeof( profiles_meta_t ) <= BOARD_PROFILE_META_LEN ) ? 1 : -1 ];

static uint8_t profiles_active;
static uint8_t profiles_pending = 0xFFu;   /* 0xFF = none */

static uint32_t meta_crc( const uint8_t *p, uint32_t len )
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

/* Load metadata page into *m. Returns 1 if the flash copy was valid; otherwise fills *m with
 * an empty default structure (names zeroed, current active slot) and returns 0. */
static int meta_load( profiles_meta_t *m )
{
    memcpy( m, (const void *)BOARD_PROFILE_META_ADDR, sizeof( *m ) );
    if( m->magic == PROFILES_META_MAGIC && m->version == PROFILES_META_VERSION &&
        m->size == (uint16_t)sizeof( *m ) && m->active < (uint8_t)PROFILES_COUNT &&
        m->crc32 == meta_crc( (const uint8_t *)m, (uint32_t)sizeof( *m ) - 4u ) )
    {
        return 1;
    }
    memset( m, 0, sizeof( *m ) );
    m->magic = PROFILES_META_MAGIC;
    m->version = PROFILES_META_VERSION;
    m->size = (uint16_t)sizeof( *m );
    m->active = profiles_active;
    return 0;
}

static int meta_write( profiles_meta_t *m )
{
    profiles_meta_t chk;
    m->magic = PROFILES_META_MAGIC;
    m->version = PROFILES_META_VERSION;
    m->size = (uint16_t)sizeof( *m );
    m->active = profiles_active;
    m->reserved = 0;
    m->crc32 = meta_crc( (const uint8_t *)m, (uint32_t)sizeof( *m ) - 4u );
    if( api_flash_write( BOARD_PROFILE_META_ADDR, m, (uint32_t)sizeof( *m ) ) != 0 ) return -1;
    memcpy( &chk, (const void *)BOARD_PROFILE_META_ADDR, sizeof( chk ) );
    if( chk.magic != PROFILES_META_MAGIC || chk.crc32 != m->crc32 ) return -2;
    return 0;
}

uint32_t profiles_slot_addr( uint8_t slot )
{
    if( slot >= (uint8_t)PROFILES_COUNT ) return 0;
    if( slot == 0u ) return BOARD_SETTINGS_FLASH_ADDR;
    return BOARD_PROFILE_SLOTS_ADDR + (uint32_t)( slot - 1u ) * BOARD_SETTINGS_FLASH_LEN;
}

uint8_t profiles_active_slot( void )
{
    return profiles_active;
}

void profiles_init( void )
{
    profiles_meta_t m;
    profiles_pending = 0xFFu;
    if( meta_load( &m ) && m.active < (uint8_t)PROFILES_COUNT )
    {
        profiles_active = m.active;
    }
    else
    {
        profiles_active = 0u;
        m.active = 0u;
        (void)meta_write( &m );     /* persist default metadata on a fresh device */
    }
}

int profiles_info( uint8_t slot, uint8_t *active, uint8_t *valid, uint8_t name[ PROFILES_NAME_LEN ] )
{
    profiles_meta_t m;
    if( slot >= (uint8_t)PROFILES_COUNT ) return -1;
    if( active ) *active = profiles_active;
    if( valid ) *valid = settings_blob_valid_at( profiles_slot_addr( slot ) ) ? 1u : 0u;
    meta_load( &m );
    if( name ) memcpy( name, m.names[ slot ], PROFILES_NAME_LEN );
    return 0;
}

int profiles_store( uint8_t slot )
{
    if( slot >= (uint8_t)PROFILES_COUNT ) return -1;
    if( settings_store_snapshot( profiles_slot_addr( slot ) ) != 0 ) return -2;
    return 0;
}

int profiles_clear( uint8_t slot )
{
    int rc;
    profiles_meta_t m;
    if( slot >= (uint8_t)PROFILES_COUNT || slot == profiles_active ) return -1;
    if( api_flash_prepare( ) != 0 ) return -2;
    rc = api_flash_erase_page( profiles_slot_addr( slot ) );
    api_flash_finish( );
    if( rc != 0 ) return -2;
    meta_load( &m );
    memset( m.names[ slot ], 0, PROFILES_NAME_LEN );
    if( meta_write( &m ) != 0 ) return -3;
    return 0;
}

int profiles_rename( uint8_t slot, const uint8_t name[ PROFILES_NAME_LEN ] )
{
    profiles_meta_t m;
    int i;
    if( slot >= (uint8_t)PROFILES_COUNT ) return -1;
    meta_load( &m );
    memset( m.names[ slot ], 0, PROFILES_NAME_LEN );
    for( i = 0; i < (int)PROFILES_NAME_LEN - 1 && i < PROFILES_NAME_LEN && name[ i ]; i++ )
    {
        m.names[ slot ][ i ] = name[ i ];
    }
    if( meta_write( &m ) != 0 ) return -3;
    return 0;
}

int profiles_switch( uint8_t slot )
{
    uint8_t old;
    profiles_meta_t m;
    if( slot >= (uint8_t)PROFILES_COUNT ) return -1;
    if( slot == profiles_active ) return 0;
    if( !settings_blob_valid_at( profiles_slot_addr( slot ) ) ) return -2;
    old = profiles_active;
    lighting_flush_pending( );      /* save pending lighting edit of the old profile first */
    profiles_active = slot;
    if( !settings_reload_active( ) )
    {
        profiles_active = old;
        return -4;
    }
    lighting_invalidate( );
    lighting_profile_flash( slot );
    keys_reset_state( );
    meta_load( &m );
    m.active = slot;
    if( meta_write( &m ) != 0 )
    {
        profiles_active = old;
        (void)settings_reload_active( );
        lighting_invalidate( );
        keys_reset_state( );
        return -3;
    }
    profiles_pending = 0xFFu;
    return 0;
}

void profiles_request_switch( uint8_t slot )
{
    if( slot < (uint8_t)PROFILES_COUNT && slot != profiles_active )
    {
        profiles_pending = slot;
    }
}

void profiles_tick( void )
{
    if( profiles_pending != 0xFFu && !keys_any_down( ) )
    {
        uint8_t slot = profiles_pending;
        profiles_pending = 0xFFu;
        if( slot != profiles_active )
        {
            (void)profiles_switch( slot );
        }
    }
}
