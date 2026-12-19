/* Jet75-II custom firmware - application entry / super-loop.
 *
 * This file only orchestrates modules; all chip/peripheral access goes through
 * the api/ hardware abstraction layer (see api/api.h):
 *   api_system  clock, reset, watchdog
 *   api_time    1 ms tick + delays
 *   api_usb     USBHS composite device bring-up / enumeration state
 *   settings/sensor/keys/leds/lighting - feature modules (see docs/architecture.md)
 *   hid/proto   USB HID transport + vendor protocol -> cfgd JSON API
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
#include "api/api.h"
#include "ch32v30x_usbhs_device.h"
#include "board.h"
#include "hid.h"
#include "bootflag.h"
#include "proto.h"
#include "sensor.h"
#include "settings.h"
#include "macros.h"
#include "keys.h"
#include "leds.h"
#include "lighting.h"
#include "profiles.h"
#include "axes.h"
#include "cdc.h"

void NMI_Handler( void ) __attribute__( ( interrupt( "machine" ) ) );
void HardFault_Handler( void ) __attribute__( ( interrupt( "machine" ) ) );

static void enter_upgrader( void )
{
    if( bootflag_get( ) == 0 )
    {
        bootflag_write_bit0( 1 );
    }
    api_system_reset( );
}

void NMI_Handler( void )
{
    enter_upgrader( );
}

void HardFault_Handler( void )
{
    enter_upgrader( );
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
        api_system_reset( );                /* cannot set trial bit -> do not run */
    }

    api_system_init( );
    api_system_watchdog_init( (uint8_t)BOARD_IWDG_PRESCALER, (uint16_t)BOARD_IWDG_RELOAD );
    api_time_init( );

    profiles_init( );
    settings_init( );
    macros_init( );
    sensor_init( );
    keys_init( );
    axes_init( );
    leds_init( );
    lighting_init( );
    cdc_init( );

    api_usb_set_poll_mode( settings_usb_poll_rate );
    api_usb_init( );

    boot_ms = api_time_ms( );
    last_ms = boot_ms;

    for( ;; )
    {
        api_system_watchdog_feed( );
        sensor_task( );
        keys_poll( );
        if( keys_boot_recovery( ) )
        {
            enter_upgrader( );                  /* Esc+Backspace held at power-on */
        }
        profiles_tick( );
        if( settings_usb_poll_rate != api_usb_poll_mode( ) )
        {
            bootflag_write_bit0( 0 );           /* confirmed boot: stay in app after reset */
            api_system_reset( );                /* profile switch changed USB polling mode */
        }
        leds_service( );

        now = api_time_ms( );
        axes_tick( now );
        lighting_tick( now );
        dt = now - last_ms;
        if( dt != 0 )
        {
            last_ms = now;
            if( !confirmed )
            {
                if( api_usb_enumerated( ) )
                {
                    enum_ms += dt;
                    if( enum_ms >= CONFIRM_ENUM_MS )
                    {
                        api_system_watchdog_feed( );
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
                    api_system_reset( );
                }
            }
        }

        if( hid_rx_flag )
        {
            proto_poll( );
        }
        cdc_tick( api_time_ms( ) );
    }
}
