/* ota.c - safe self-OTA over HID: staged upload + CRC validation + RAM flash apply.
 *
 * Upload path (normal firmware running from the app region):
 *   0x65 OTA_BEGIN(size, crc32) -> records session, returns max size/chunk
 *   0x66 OTA_DATA(offset, len, data) -> buffers sequential bytes into 256-byte pages
 *        and writes each page to staging flash (regions A/B/C, never the app region)
 *   0x67 OTA_FINISH -> pads the last page, verifies staging CRC32 from flash, sets the
 *        trial boot flag, acknowledges, then calls ota_apply_ram(): a RAM-resident
 *        routine (.ramfunc) that erases/programs/verifies every app page, clears the
 *        trial flag and resets.
 * Any failure before the apply step leaves the running firmware untouched. Any failure
 * during apply leaves the trial flag set, so reset lands in the native Upgrader (0x211B)
 * where the full .bin can be flashed with tools/glw_flash.py.
 *
 * Staging layout (see board.h): 190 pages at 0x08034000 (the last two pages of the
 * 256 KiB flash window are NOT touched), 15 pages after the metadata page at 0x0802B100
 * and 15 pages after the axes page at 0x08033100.
 */
#include <string.h>
#include "api/api.h"
#include "board.h"
#include "ota.h"

typedef char ota_stage_a_end_check[ ( BOARD_OTA_STAGE_A_ADDR + BOARD_OTA_STAGE_A_PAGES * BOARD_FLASH_PAGE_SIZE ==
                                       BOARD_FLASH_BASE + BOARD_FLASH_SIZE - 2u * BOARD_FLASH_PAGE_SIZE ) ? 1 : -1 ];
typedef char ota_stage_b_start_check[ ( BOARD_OTA_STAGE_B_ADDR == BOARD_PROFILE_META_ADDR + BOARD_FLASH_PAGE_SIZE ) ? 1 : -1 ];
typedef char ota_stage_b_end_check[ ( BOARD_OTA_STAGE_B_ADDR + BOARD_OTA_STAGE_B_PAGES * BOARD_FLASH_PAGE_SIZE ==
                                       BOARD_PROFILE_SLOTS_ADDR ) ? 1 : -1 ];
typedef char ota_stage_c_start_check[ ( BOARD_OTA_STAGE_C_ADDR == BOARD_AXES_FLASH_ADDR + BOARD_AXES_FLASH_LEN ) ? 1 : -1 ];
typedef char ota_stage_c_end_check[ ( BOARD_OTA_STAGE_C_ADDR + BOARD_OTA_STAGE_C_PAGES * BOARD_FLASH_PAGE_SIZE ==
                                       BOARD_OTA_STAGE_A_ADDR ) ? 1 : -1 ];
typedef char ota_stage_pages_check[ ( BOARD_OTA_STAGE_PAGES ==
                                       BOARD_OTA_STAGE_A_PAGES + BOARD_OTA_STAGE_B_PAGES + BOARD_OTA_STAGE_C_PAGES ) ? 1 : -1 ];
typedef char ota_stage_max_check[ ( BOARD_OTA_STAGE_MAX == BOARD_OTA_STAGE_PAGES * BOARD_FLASH_PAGE_SIZE ) ? 1 : -1 ];

static uint8_t  ota_active;
static uint32_t ota_size;
static uint32_t ota_expected_crc;
static uint32_t ota_received;
static uint32_t ota_pages_written;
static uint16_t ota_fill;
static uint8_t  ota_page[ BOARD_FLASH_PAGE_SIZE ] __attribute__((aligned(4)));

static uint32_t crc32_update( uint32_t crc, const uint8_t *p, uint32_t len )
{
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
    return crc;
}

static uint32_t stage_addr( uint32_t page )
{
    if( page < BOARD_OTA_STAGE_A_PAGES )
    {
        return BOARD_OTA_STAGE_A_ADDR + ( page << 8 );
    }
    page -= BOARD_OTA_STAGE_A_PAGES;
    if( page < BOARD_OTA_STAGE_B_PAGES )
    {
        return BOARD_OTA_STAGE_B_ADDR + ( page << 8 );
    }
    page -= BOARD_OTA_STAGE_B_PAGES;
    return BOARD_OTA_STAGE_C_ADDR + ( page << 8 );
}

static int stage_write_verify( uint32_t page, const uint8_t *buf )
{
    uint32_t addr;
    if( page >= BOARD_OTA_STAGE_PAGES ) return -1;
    addr = stage_addr( page );
    if( api_flash_write( addr, buf, BOARD_FLASH_PAGE_SIZE ) != 0 ) return -1;
    if( memcmp( (const void *)addr, buf, BOARD_FLASH_PAGE_SIZE ) != 0 ) return -1;
    return 0;
}

int ota_begin( uint32_t size, uint32_t crc, uint32_t *max_size_out, uint8_t *max_chunk_out )
{
    if( max_size_out ) *max_size_out = (uint32_t)BOARD_OTA_STAGE_MAX;
    if( max_chunk_out ) *max_chunk_out = (uint8_t)OTA_MAX_CHUNK;
    ota_active = 0;
    ota_received = 0;
    ota_pages_written = 0;
    ota_fill = 0;
    if( size == 0u || size > (uint32_t)BOARD_OTA_STAGE_MAX ) return OTA_STATUS_ARGS;
    ota_active = 1;
    ota_size = size;
    ota_expected_crc = crc;
    memset( ota_page, 0xFF, sizeof( ota_page ) );
    return OTA_STATUS_OK;
}

int ota_data( uint32_t offset, const uint8_t *data, uint8_t len, uint32_t *received_out )
{
    uint32_t i;
    if( received_out ) *received_out = ota_received;
    if( !ota_active ) return OTA_STATUS_ARGS;
    if( len == 0u || len > OTA_MAX_CHUNK ) return OTA_STATUS_ARGS;
    if( offset != ota_received ) return OTA_STATUS_ARGS;
    if( ota_received > ota_size || (uint32_t)len > ota_size - ota_received ) return OTA_STATUS_ARGS;

    for( i = 0; i < (uint32_t)len; i++ )
    {
        ota_page[ ota_fill++ ] = data[ i ];
        if( ota_fill == BOARD_FLASH_PAGE_SIZE )
        {
            if( stage_write_verify( ota_pages_written, ota_page ) != 0 )
            {
                ota_active = 0;
                return OTA_STATUS_FLASH;
            }
            ota_pages_written++;
            ota_fill = 0;
        }
    }
    ota_received += (uint32_t)len;
    if( received_out ) *received_out = ota_received;
    return OTA_STATUS_OK;
}

int ota_finish_prepare( uint32_t *pages_out )
{
    uint32_t pages;
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t remaining;
    uint32_t p;

    if( !ota_active ) return OTA_STATUS_ARGS;
    if( ota_received != ota_size )
    {
        ota_active = 0;
        return OTA_STATUS_ARGS;
    }
    pages = ( ota_size + ( BOARD_FLASH_PAGE_SIZE - 1u ) ) >> 8;
    if( pages > BOARD_OTA_STAGE_PAGES )
    {
        ota_active = 0;
        return OTA_STATUS_ARGS;
    }
    if( ota_fill != 0u )
    {
        while( ota_fill < BOARD_FLASH_PAGE_SIZE ) ota_page[ ota_fill++ ] = 0xFFu;
        if( stage_write_verify( ota_pages_written, ota_page ) != 0 )
        {
            ota_active = 0;
            return OTA_STATUS_FLASH;
        }
        ota_pages_written++;
        ota_fill = 0;
    }
    if( ota_pages_written != pages )
    {
        ota_active = 0;
        return OTA_STATUS_ARGS;
    }

    /* Independent read-back CRC from staging flash before touching the application. */
    remaining = ota_size;
    for( p = 0; p < pages; p++ )
    {
        uint32_t n = remaining > BOARD_FLASH_PAGE_SIZE ? (uint32_t)BOARD_FLASH_PAGE_SIZE : remaining;
        crc = crc32_update( crc, (const uint8_t *)stage_addr( p ), n );
        remaining -= n;
    }
    crc = ~crc;
    if( crc != ota_expected_crc )
    {
        ota_active = 0;
        return OTA_STATUS_CRC;
    }
    ota_active = 0;
    if( pages_out ) *pages_out = pages;
    return OTA_STATUS_OK;
}

void ota_abort( void )
{
    ota_active = 0;
    ota_fill = 0;
    ota_received = 0;
    ota_pages_written = 0;
}

/* RAM-resident apply routine (section .ramfunc copied to SRAM at boot). It must not
 * call any function living in flash (the app region is erased while this runs); it
 * uses only stack locals and register literals. Ends with a PFIC reset. */
void __attribute__((noreturn, noinline, section(".ramfunc"))) ota_apply_ram( uint32_t total_len )
{
    volatile uint32_t *fl = (volatile uint32_t *)0x40022000u;   /* FLASH registers */
    volatile uint32_t *rcc = (volatile uint32_t *)0x40021000u;  /* RCC->CTLR */
    volatile uint32_t *iwdg = (volatile uint32_t *)0x40003000u; /* IWDG->CTLR */
    uint32_t pages = ( total_len + 255u ) >> 8;
    uint32_t page, i;
    uint8_t buf[256];

    __asm__ volatile ( "csrci mstatus, 8" );                    /* mask interrupts */

    rcc[0] |= 1u;                                               /* HSION */
    while( ( rcc[0] & 2u ) == 0u ) { }                          /* HSIRDY */

    if( fl[4] & 0x00000080u ) { fl[1] = 0x45670123u; fl[1] = 0xCDEF89ABu; }
    if( fl[4] & 0x00008000u ) { fl[9] = 0x45670123u; fl[9] = 0xCDEF89ABu; }
    while( fl[3] & 0x00000001u ) { }

    for( page = 0; page < pages; page++ )
    {
        uint32_t src;
        uint32_t dst;
        iwdg[0] = 0xAAAAu;
        src = ( page < BOARD_OTA_STAGE_A_PAGES ) ? ( BOARD_OTA_STAGE_A_ADDR + ( page << 8 ) ) :
              ( page < BOARD_OTA_STAGE_A_PAGES + BOARD_OTA_STAGE_B_PAGES ) ?
                  ( BOARD_OTA_STAGE_B_ADDR + ( ( page - BOARD_OTA_STAGE_A_PAGES ) << 8 ) ) :
                  ( BOARD_OTA_STAGE_C_ADDR + ( ( page - BOARD_OTA_STAGE_A_PAGES - BOARD_OTA_STAGE_B_PAGES ) << 8 ) );
        dst = 0x08005000u + ( page << 8 );
        for( i = 0; i < 256u; i++ ) buf[i] = *(volatile uint8_t *)( src + i );

        /* erase destination page */
        fl[4] |= 0x00020000u;                                   /* FTER */
        fl[5] = dst;
        fl[4] |= 0x00000040u;                                   /* STRT */
        while( fl[3] & 0x00000001u ) { }
        fl[4] &= ~0x00020000u;
        if( fl[3] & 0x00000010u ) goto fail;                    /* WRPRTERR */
        fl[3] = 0x00000020u;                                    /* clear EOP */

        /* program 64 words */
        fl[4] |= 0x00010000u;                                   /* FTPG */
        while( fl[3] & 0x00000001u ) { }
        while( fl[3] & 0x00000002u ) { }
        for( i = 0; i < 64u; i++ )
        {
            uint32_t w = (uint32_t)buf[ i * 4u ] |
                         ( (uint32_t)buf[ i * 4u + 1u ] << 8 ) |
                         ( (uint32_t)buf[ i * 4u + 2u ] << 16 ) |
                         ( (uint32_t)buf[ i * 4u + 3u ] << 24 );
            *(volatile uint32_t *)( dst + ( i << 2 ) ) = w;
            while( fl[3] & 0x00000002u ) { }
        }
        fl[4] |= 0x00200000u;                                   /* PGSTRT */
        while( fl[3] & 0x00000001u ) { }
        fl[4] &= ~0x00010000u;
        if( fl[3] & 0x00000010u ) goto fail;
        fl[3] = 0x00000020u;

        for( i = 0; i < 256u; i++ )
        {
            if( *(volatile uint8_t *)( dst + i ) != buf[i] ) goto fail;
        }
    }

    /* Clear trial flag bit0 while preserving the rest of the bootflag page. */
    iwdg[0] = 0xAAAAu;
    for( i = 0; i < 256u; i++ ) buf[i] = *(volatile uint8_t *)( 0x08020100u + i );
    buf[0] &= 0xFEu;

    fl[4] |= 0x00020000u; fl[5] = 0x08020100u; fl[4] |= 0x00000040u;
    while( fl[3] & 0x00000001u ) { }
    fl[4] &= ~0x00020000u;
    if( fl[3] & 0x00000010u ) goto fail;
    fl[3] = 0x00000020u;

    fl[4] |= 0x00010000u;
    while( fl[3] & 0x00000001u ) { }
    while( fl[3] & 0x00000002u ) { }
    for( i = 0; i < 64u; i++ )
    {
        uint32_t w = (uint32_t)buf[ i * 4u ] |
                     ( (uint32_t)buf[ i * 4u + 1u ] << 8 ) |
                     ( (uint32_t)buf[ i * 4u + 2u ] << 16 ) |
                     ( (uint32_t)buf[ i * 4u + 3u ] << 24 );
        *(volatile uint32_t *)( 0x08020100u + ( i << 2 ) ) = w;
        while( fl[3] & 0x00000002u ) { }
    }
    fl[4] |= 0x00200000u;
    while( fl[3] & 0x00000001u ) { }
    fl[4] &= ~0x00010000u;
    if( fl[3] & 0x00000010u ) goto fail;
    fl[3] = 0x00000020u;

    for( i = 0; i < 256u; i++ )
    {
        if( *(volatile uint8_t *)( 0x08020100u + i ) != buf[i] ) goto fail;
    }

    fl[4] |= 0x00008080u;                                       /* lock FPEC */
    iwdg[0] = 0xAAAAu;
    *(volatile uint32_t *)0xE000E048u = 0xBEEF0080u;            /* PFIC reset */
    for( ;; ) { }

fail:
    fl[4] |= 0x00008080u;                                       /* trial flag stays 1 -> Upgrader */
    *(volatile uint32_t *)0xE000E048u = 0xBEEF0080u;
    for( ;; ) { }
}
