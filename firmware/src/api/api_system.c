/* api_system.c - CH32V30x core system helpers. */
#include "api_system.h"
#include "ch32v30x.h"
#include "ch32v30x_iwdg.h"
#include "debug.h"

void api_system_init( void )
{
    SystemCoreClockUpdate( );
    Delay_Init( );
}

void api_system_watchdog_init( uint8_t prescaler, uint16_t reload )
{
    IWDG_WriteAccessCmd( IWDG_WriteAccess_Enable );
    IWDG_SetPrescaler( prescaler );
    IWDG_SetReload( reload );
    IWDG_ReloadCounter( );
    IWDG_Enable( );
}

void api_system_watchdog_feed( void )
{
    IWDG_ReloadCounter( );
}

void api_system_reset( void )
{
    /* WCH QingKe: PFIC global reset request (RESET = 0xBEEF0080 in PFIC_CFGR). */
    *(volatile uint32_t *)0xE000E048 = 0xBEEF0080u;
    for( ;; ) { }
}

void api_system_wfi( void )
{
    __asm__ volatile ( "wfi" );
}
