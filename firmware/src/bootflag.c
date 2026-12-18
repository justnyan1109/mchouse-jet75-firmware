/* Boot flag RMW (flash BOOTFLAG_PAGE_ADDR) and PFIC reset. */
#include "api/api.h"
#include "bootflag.h"

static uint32_t pagebuf[ BOOTFLAG_PAGE_WORDS ] __attribute__((aligned(4)));

int bootflag_get( void )
{
    return ( *(volatile uint8_t *)BOOTFLAG_PAGE_ADDR ) & 1;
}

int bootflag_write_bit0( int set )
{
    volatile uint32_t *src = (volatile uint32_t *)BOOTFLAG_PAGE_ADDR;
    uint8_t *b = (uint8_t *)pagebuf;
    int i, rc = -1;

    for( i = 0; i < (int)BOOTFLAG_PAGE_WORDS; i++ )
    {
        pagebuf[ i ] = src[ i ];
    }
    if( set )
    {
        b[ 0 ] |= 0x01;
    }
    else
    {
        b[ 0 ] &= (uint8_t)~0x01;
    }

    if( api_flash_prepare( ) == 0 )
    {
        if( api_flash_erase_page( BOOTFLAG_PAGE_ADDR ) == 0 )
        {
            if( api_flash_prog_page( BOOTFLAG_PAGE_ADDR, pagebuf ) == 0 )
            {
                rc = 0;
            }
        }
        api_flash_finish( );
    }

    if( rc == 0 )
    {
        if( ( ( ( *(volatile uint8_t *)BOOTFLAG_PAGE_ADDR ) & 1 ) != 0 ) != ( set != 0 ) )
        {
            rc = -1;
        }
    }
    return rc;
}
