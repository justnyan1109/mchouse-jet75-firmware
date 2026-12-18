/* Custom firmware - HID IN report senders: EP2 = config protocol (64 B), EP3 = keyboard interface */
#include <string.h>
#include "ch32v30x.h"
#include "ch32v30x_usbhs_device.h"
#include "hid.h"

int hid_send( const uint8_t *buf, uint16_t len )
{
    if( len > DEF_USB_EP2_HS_SIZE )
    {
        len = DEF_USB_EP2_HS_SIZE;
    }
    if( USBHS_Endp_Busy[ DEF_UEP2 ] & DEF_UEP_BUSY )
    {
        return -1;
    }
    memcpy( USBHS_EP2_Tx_Buf, buf, len );
    if( len < DEF_USB_EP2_HS_SIZE )
    {
        memset( USBHS_EP2_Tx_Buf + len, 0, DEF_USB_EP2_HS_SIZE - len );
    }
    USBHS_Endp_Busy[ DEF_UEP2 ] |= DEF_UEP_BUSY;
    USBHSD->UEP2_TX_LEN  = DEF_USB_EP2_HS_SIZE;
    USBHSD->UEP2_TX_CTRL = ( USBHSD->UEP2_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_ACK;
    return 0;
}

int hid_kbd_send( const uint8_t *buf, uint16_t len )
{
    if( len > DEF_USB_EP3_HS_SIZE )
    {
        len = DEF_USB_EP3_HS_SIZE;
    }
    if( len == 0 )
    {
        return -1;
    }
    if( USBHS_Endp_Busy[ DEF_UEP3 ] & DEF_UEP_BUSY )
    {
        return -1;
    }
    memcpy( USBHS_EP3_Tx_Buf, buf, len );
    USBHS_Endp_Busy[ DEF_UEP3 ] |= DEF_UEP_BUSY;
    USBHSD->UEP3_TX_LEN  = len;
    USBHSD->UEP3_TX_CTRL = ( USBHSD->UEP3_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_ACK;
    return 0;
}

int hid_ext_send( const uint8_t *buf, uint16_t len )
{
    if( len > 32u )
    {
        len = 32u;
    }
    if( len == 0 )
    {
        return -1;
    }
    if( USBHS_Endp_Busy[ DEF_UEP4 ] & DEF_UEP_BUSY )
    {
        return -1;
    }
    memcpy( USBHS_EP4_Tx_Buf, buf, len );
    USBHS_Endp_Busy[ DEF_UEP4 ] |= DEF_UEP_BUSY;
    USBHSD->UEP4_TX_LEN  = len;
    USBHSD->UEP4_TX_CTRL = ( USBHSD->UEP4_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_ACK;
    return 0;
}
