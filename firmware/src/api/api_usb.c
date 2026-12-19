/* api_usb.c - CH32V30x USBHS composite device init wrapper. */
#include "api_usb.h"
#include "ch32v30x_usbhs_device.h"
#include "usb_desc.h"

void api_usb_set_poll_mode( uint8_t mode )
{
    usb_desc_set_poll_mode( mode );
}

uint8_t api_usb_poll_mode( void ) { return usb_desc_get_poll_mode( ); }
uint8_t api_usb_poll_hs_binterval( uint8_t mode ) { return usb_desc_poll_hs_binterval( mode ); }
uint8_t api_usb_poll_fs_binterval( uint8_t mode ) { return usb_desc_poll_fs_binterval( mode ); }
uint16_t api_usb_poll_hz( uint8_t mode ) { return usb_desc_poll_hz( mode ); }
uint8_t api_usb_hs_binterval( void ) { return usb_desc_hs_binterval( ); }
uint8_t api_usb_fs_binterval( void ) { return usb_desc_fs_binterval( ); }

int api_usb_init( void )
{
    usb_desc_init( );
    USBHS_RCC_Init( );
    USBHS_Device_Init( ENABLE );
    return 0;
}

int api_usb_enumerated( void )
{
    return USBHS_DevEnumStatus ? 1 : 0;
}

int api_usb_suspended( void )
{
    return ( USBHS_DevSleepStatus & 0x02u ) ? 1 : 0;
}

/* CDC ACM virtual COM port transport wrappers (USB stack below api layer). */
int api_usb_cdc_ready( void )
{
    return usb_cdc_ready( );
}

uint16_t api_usb_cdc_packet_size( void )
{
    return usb_cdc_packet_size( );
}

int api_usb_cdc_tx_busy( void )
{
    return usb_cdc_tx_busy( );
}

int api_usb_cdc_tx_packet( const uint8_t *buf, uint16_t len )
{
    return usb_cdc_tx_packet( buf, len );
}

uint16_t api_usb_cdc_rx_pop( uint8_t *out, uint16_t max )
{
    return usb_cdc_rx_pop( out, max );
}
