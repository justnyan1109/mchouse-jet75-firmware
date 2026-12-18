/* Jet75-II custom firmware - stage 2: Hall sensor scan + composite USB keyboard (in progress)
 *
 * Safety / rollback design:
 *  - linked at 0x5000 (native GLW bootloader 0x0-0x4FFF untouched);
 *  - at boot sets trial boot flag (flash 0x08020100 byte0 bit0 = 1); native bootloader sends the
 *    device to Upgrader (0x41E4:0x211B) on any reset while this bit is 1;
 *  - IWDG (~2 s) is enabled and fed in the main loop;
 *  - when USB is configured and the main loop has been alive for ~1 s, the trial bit is cleared;
 *  - any hang/fault before that -> IWDG reset -> Upgrader (stock V1.16 can be flashed back);
 *  - USB not enumerated within ~3 s -> reset -> Upgrader (trial flag still set);
 *  - HID command 0xFE sets the bit and resets on demand -> Upgrader.
 */
#include "debug.h"
#include "ch32v30x_usbhs_device.h"
#include "ch32v30x_iwdg.h"
#include "ch32v30x_tim.h"
#include "ch32v30x_misc.h"
#include "board.h"
#include "usb_desc.h"
#include "hid.h"
#include "bootflag.h"
#include "proto.h"
#include "sensor.h"
#include "settings.h"
#include "keys.h"
#include "leds.h"
#include "lighting.h"

void NMI_Handler( void ) __attribute__( ( interrupt( "machine" ) ) );
void HardFault_Handler( void ) __attribute__( ( interrupt( "machine" ) ) );
void TIM2_IRQHandler( void ) __attribute__( ( interrupt( "machine" ) ) );

static void enter_upgrader( void )
{
    if( bootflag_get( ) == 0 )
    {
        bootflag_write_bit0( 1 );
    }
    pfic_system_reset( );
}

void NMI_Handler( void )
{
    enter_upgrader( );
}

void HardFault_Handler( void )
{
    enter_upgrader( );
}

/* ---- 1 ms system tick (TIM2 update interrupt; TIM2 clk = 96 MHz, /96 = 1 MHz, period 1000) ---- */
static volatile uint32_t tick_ms;

void TIM2_IRQHandler( void )
{
    if( TIM_GetITStatus( TIM2, TIM_IT_Update ) != RESET )
    {
        TIM_ClearITPendingBit( TIM2, TIM_IT_Update );
        tick_ms++;
    }
}

uint32_t sys_tick_ms( void )
{
    return tick_ms;
}

static void tick_init( void )
{
    TIM_TimeBaseInitTypeDef tb;
    NVIC_InitTypeDef ni;

    RCC_APB1PeriphClockCmd( RCC_APB1Periph_TIM2, ENABLE );
    tb.TIM_Prescaler = 95;
    tb.TIM_CounterMode = TIM_CounterMode_Up;
    tb.TIM_Period = 999;
    tb.TIM_ClockDivision = TIM_CKD_DIV1;
    tb.TIM_RepetitionCounter = 0;
    TIM_TimeBaseInit( TIM2, &tb );
    TIM_ClearITPendingBit( TIM2, TIM_IT_Update );
    TIM_ITConfig( TIM2, TIM_IT_Update, ENABLE );
    ni.NVIC_IRQChannel = TIM2_IRQn;
    ni.NVIC_IRQChannelPreemptionPriority = 1;
    ni.NVIC_IRQChannelSubPriority = 0;
    ni.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init( &ni );
    TIM_Cmd( TIM2, ENABLE );
}

static void iwdg_init( void )
{
    IWDG_WriteAccessCmd( IWDG_WriteAccess_Enable );
    IWDG_SetPrescaler( (uint8_t)BOARD_IWDG_PRESCALER );
    IWDG_SetReload( (uint16_t)BOARD_IWDG_RELOAD );
    IWDG_ReloadCounter( );
    IWDG_Enable( );
}

#define CONFIRM_ENUM_MS      BOARD_CONFIRM_ENUM_MS
#define CONFIRM_DEADLINE_MS  BOARD_CONFIRM_DEADLINE_MS

int main( void )
{
    uint8_t confirmed = 0;
    uint32_t enum_ms = 0;
    uint32_t boot_ms, last_ms, now, dt;

    /* trial boot: mark as "not confirmed" before anything can hang */
    if( bootflag_write_bit0( 1 ) != 0 )
    {
        pfic_system_reset( );               /* cannot set trial bit -> do not run */
    }

    SystemCoreClockUpdate( );
    Delay_Init( );
    iwdg_init( );
    tick_init( );

    settings_init( );
    sensor_init( );
    keys_init( );
    leds_init( );
    lighting_init( );

    usb_desc_init( );
    USBHS_RCC_Init( );
    USBHS_Device_Init( ENABLE );

    boot_ms = tick_ms;
    last_ms = boot_ms;

    for( ;; )
    {
        IWDG_ReloadCounter( );
        sensor_task( );
        keys_poll( );
        leds_service( );

        now = tick_ms;
        lighting_tick( now );
        dt = now - last_ms;
        if( dt != 0 )
        {
            last_ms = now;
            if( !confirmed )
            {
                if( USBHS_DevEnumStatus )
                {
                    enum_ms += dt;
                    if( enum_ms >= CONFIRM_ENUM_MS )
                    {
                        IWDG_ReloadCounter( );
                        if( bootflag_write_bit0( 0 ) == 0 )
                        {
                            confirmed = 1;
                        }
                        enum_ms = 0;
                    }
                }
                else
                {
                    enum_ms = 0;
                }
                /* USB never came up -> reset; the trial flag is still set, so the native
                   bootloader enters Upgrader where stock firmware can be flashed back */
                if( ( now - boot_ms ) >= CONFIRM_DEADLINE_MS )
                {
                    pfic_system_reset( );
                }
            }
        }

        if( hid_rx_flag )
        {
            proto_poll( );
        }
    }
}
