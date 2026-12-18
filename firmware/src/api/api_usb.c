/* api_usb.c - CH32V30x USBHS composite device init wrapper. */
#include "api_usb.h"
#include "ch32v30x_usbhs_device.h"
#include "usb_desc.h"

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
