/* api_flash.c - CH32V30x FPEC page helpers (moved from flashrw.c). */
#include "api_flash.h"
#include "ch32v30x.h"
#include "ch32v30x_rcc.h"
#include "board.h"
#include "api/api_irq.h"

#define FC_LOCK      0x00000080u
#define FC_FLOCK     0x00008000u
#define FC_FTER      0x00020000u
#define FC_FTPG      0x00010000u
#define FC_STRT      0x00000040u
#define FC_PGSTRT    0x00200000u
#define SR_BSY       0x00000001u
#define SR_WR_BSY    0x00000002u
#define SR_WRPRTERR  0x00000010u
#define SR_EOP       0x00000020u
#define KEY1         0x45670123u
#define KEY2         0xCDEF89ABu

#define PAGE_SIZE    BOARD_FLASH_PAGE_SIZE
#define PAGE_WORDS   ( PAGE_SIZE / 4u )

static void hsi_on( void )
{
    RCC->CTLR |= ( 1u << 0 );                       /* HSION */
    while( ( RCC->CTLR & ( 1u << 1 ) ) == 0 ) { }   /* HSIRDY */
}

int api_flash_prepare( void )
{
    hsi_on( );
    if( FLASH->CTLR & FC_LOCK )
    {
        FLASH->KEYR = KEY1;
        FLASH->KEYR = KEY2;
    }
    if( FLASH->CTLR & FC_FLOCK )
    {
        FLASH->MODEKEYR = KEY1;
        FLASH->MODEKEYR = KEY2;
    }
    while( FLASH->STATR & SR_BSY ) { }
    return ( ( FLASH->CTLR & ( FC_LOCK | FC_FLOCK ) ) == 0 ) ? 0 : -1;
}

void api_flash_finish( void )
{
    FLASH->STATR = SR_EOP;
    FLASH->CTLR |= ( FC_LOCK | FC_FLOCK );
}

int api_flash_erase_page( uint32_t addr )
{
    int rc;
    FLASH->CTLR |= FC_FTER;
    FLASH->ADDR = addr & ~( (uint32_t)PAGE_SIZE - 1u );
    FLASH->CTLR |= FC_STRT;
    while( FLASH->STATR & SR_BSY ) { }
    FLASH->CTLR &= ~FC_FTER;
    rc = ( FLASH->STATR & SR_WRPRTERR ) ? -1 : 0;
    FLASH->STATR = SR_EOP;
    return rc;
}

int api_flash_prog_page( uint32_t addr, const void *buf )
{
    const uint32_t *w = (const uint32_t *)buf;
    int i, rc;
    addr &= ~( (uint32_t)PAGE_SIZE - 1u );
    FLASH->CTLR |= FC_FTPG;
    while( FLASH->STATR & SR_BSY ) { }
    while( FLASH->STATR & SR_WR_BSY ) { }
    for( i = 0; i < (int)PAGE_WORDS; i++ )
    {
        *(volatile uint32_t *)( addr + 4u * (uint32_t)i ) = w[ i ];
        while( FLASH->STATR & SR_WR_BSY ) { }
    }
    FLASH->CTLR |= FC_PGSTRT;
    while( FLASH->STATR & SR_BSY ) { }
    FLASH->CTLR &= ~FC_FTPG;
    rc = ( FLASH->STATR & SR_WRPRTERR ) ? -1 : 0;
    FLASH->STATR = SR_EOP;
    return rc;
}

int api_flash_write( uint32_t addr, const void *data, uint32_t len )
{
    const uint8_t *src = (const uint8_t *)data;
    uint8_t pagebuf[ PAGE_SIZE ] __attribute__((aligned(4)));
    uint32_t off = 0;
    int rc = 0;

    if( !src || ( addr & ( (uint32_t)PAGE_SIZE - 1u ) ) != 0u ) return -1;
    /* Lock interrupts per page (not for the whole multi-page blob) so USB/ADC/LED
     * interrupts keep running between pages; pagebuf is 4-byte aligned for word writes. */
    while( off < len )
    {
        uint32_t page = addr + off;
        uint32_t copy = len - off;
        uint32_t i;
        uint32_t mstatus;
        if( copy > PAGE_SIZE ) copy = PAGE_SIZE;
        for( i = 0; i < PAGE_SIZE; i++ )
        {
            pagebuf[ i ] = ( i < copy ) ? src[ off + i ] : 0xFF;
        }
        mstatus = irq_save( );
        if( api_flash_prepare( ) != 0 )
        {
            rc = -1;
        }
        else
        {
            if( api_flash_erase_page( page ) != 0 || api_flash_prog_page( page, pagebuf ) != 0 ) rc = -1;
            api_flash_finish( );
        }
        irq_restore( mstatus );
        if( rc != 0 ) break;
        off += PAGE_SIZE;
    }
    return rc;
}
