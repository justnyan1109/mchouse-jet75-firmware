/* USB descriptors (board identity comes from boards/<board>/board.h)
 *
 * Composite device:
 *   Interface 0: HID keyboard (boot keyboard + NKRO report id 2 + consumer id 3 + system id 4), EP3 IN
 *   Interface 1: HID vendor config (usage 0xFF00:0001, 64-byte IN/OUT), EP1 OUT / EP2 IN
 *   Interface 2: HID extended reports (NKRO/consumer/system/mouse), EP4 IN
 *   Interfaces 3+4 (IAD): CDC ACM virtual COM port for debug/logs, streaming and host-offloaded logic
 *     EP5 IN interrupt notify (16 B), EP6 IN bulk, EP7 OUT bulk (512 B HS / 64 B FS)
 */
#ifndef _USB_DESC_H_
#define _USB_DESC_H_

#include "debug.h"
#include "board.h"

#define DEF_USB_VID                  BOARD_USB_VID
#define DEF_USB_PID                  BOARD_USB_PID
#define DEF_IC_PRG_VER               BOARD_USB_BCD_DEVICE

#define DEF_USBD_UEP0_SIZE           64
#define DEF_USBD_HS_PACK_SIZE        64
#define DEF_USBD_HS_ISO_PACK_SIZE    1024
#define DEF_USBD_FS_PACK_SIZE        64
#define DEF_USBD_FS_ISO_PACK_SIZE    1023
#define DEF_USBD_LS_UEP0_SIZE        8
#define DEF_USBD_LS_PACK_SIZE        64

#define DEF_USB_EP1_HS_SIZE          BOARD_USB_HID_REPORT_SIZE
#define DEF_USB_EP2_HS_SIZE          BOARD_USB_HID_REPORT_SIZE
#define DEF_USB_EP3_HS_SIZE          64
#define DEF_USB_EP4_HS_SIZE          64
#define DEF_USB_EP5_HS_SIZE          16
#define DEF_USB_EP6_HS_SIZE          512
#define DEF_USB_EP7_HS_SIZE          512
#define DEF_USB_EP1_FS_SIZE          BOARD_USB_HID_REPORT_SIZE
#define DEF_USB_EP2_FS_SIZE          BOARD_USB_HID_REPORT_SIZE
#define DEF_USB_EP3_FS_SIZE          64
#define DEF_USB_EP4_FS_SIZE          64
#define DEF_USB_EP5_FS_SIZE          16
#define DEF_USB_EP6_FS_SIZE          512
#define DEF_USB_EP7_FS_SIZE          512

#define DEF_USB_IFNUM_KBD            0
#define DEF_USB_IFNUM_CFG            1
#define DEF_USB_IFNUM_EXTRA          2
#define DEF_USB_IFNUM_CDC_COMM       3
#define DEF_USB_IFNUM_CDC_DATA       4

/* offsets inside MyCfgDescr_HS / MyCfgDescr_FS */
#define USB_CFG_HID0_DESC_OFF        18
#define USB_CFG_HID1_DESC_OFF        43
#define USB_CFG_HID2_DESC_OFF        75
/* bInterval bytes of EP3 IN (keyboard) and EP4 IN (extra HID reports); same layout HS/FS */
#define USB_CFG_EP3_BI_OFF           33
#define USB_CFG_EP4_BI_OFF           90

/* Tunable USBHS HID polling modes (0..5): 8 kHz, 4 kHz, 2 kHz, 1 kHz, 500 Hz, 250 Hz.
 * HS interrupt bInterval is an exponent (1=125 us, 4=1 ms, ...); FS uses 1 ms frames. */
#define USB_POLL_MODE_COUNT          6u
void     usb_desc_set_poll_mode( uint8_t mode );     /* call before api_usb_init() */
uint8_t  usb_desc_get_poll_mode( void );
uint8_t  usb_desc_poll_hs_binterval( uint8_t mode );
uint8_t  usb_desc_poll_fs_binterval( uint8_t mode );
uint16_t usb_desc_poll_hz( uint8_t mode );
uint8_t  usb_desc_hs_binterval( void );
uint8_t  usb_desc_fs_binterval( void );

/* DEF_STRING_DESC_* are defined in ch32v30x_usb.h */
#define DEF_USBD_DEVICE_DESC_LEN     ((uint8_t)MyDevDescr[0])
#define DEF_USBD_CONFIG_FS_DESC_LEN  ((uint16_t)MyCfgDescr_FS[2] + (uint16_t)(MyCfgDescr_FS[3] << 8))
#define DEF_USBD_CONFIG_HS_DESC_LEN  ((uint16_t)MyCfgDescr_HS[2] + (uint16_t)(MyCfgDescr_HS[3] << 8))
#define DEF_USBD_KBD_REPORT_DESC_LEN ((uint16_t)MyHIDReportDesc_KBD_Len)
#define DEF_USBD_CFG_REPORT_DESC_LEN ((uint16_t)MyHIDReportDesc_CFG_Len)
#define DEF_USBD_EXTRA_REPORT_DESC_LEN ((uint16_t)MyHIDReportDesc_EXTRA_Len)
#define DEF_USBD_LANG_DESC_LEN       ((uint16_t)MyLangDescr[0])
#define DEF_USBD_MANU_DESC_LEN       ((uint16_t)MyManuInfo[0])
#define DEF_USBD_PROD_DESC_LEN       ((uint16_t)MyProdInfo[0])
#define DEF_USBD_SN_DESC_LEN         ((uint16_t)MySerNumInfo[0])
#define DEF_USBD_QUALFY_DESC_LEN     ((uint16_t)MyQuaDesc[0])
#define DEF_USBD_BOS_DESC_LEN        ((uint16_t)MyBOSDesc[2] + (uint16_t)(MyBOSDesc[3] << 8))
#define DEF_USBD_FS_OTH_DESC_LEN     (DEF_USBD_CONFIG_HS_DESC_LEN)
#define DEF_USBD_HS_OTH_DESC_LEN     (DEF_USBD_CONFIG_FS_DESC_LEN)

extern const uint8_t MyDevDescr[ ];
extern uint8_t MyCfgDescr_FS[ ];
extern uint8_t MyCfgDescr_HS[ ];
extern const uint8_t MyLangDescr[ ];
extern uint8_t MyManuInfo[ 2 + 2 * ( sizeof( BOARD_USB_MANUFACTURER ) - 1 ) ];
extern uint8_t MyProdInfo[ 2 + 2 * ( sizeof( BOARD_USB_PRODUCT ) - 1 ) ];
extern uint8_t MySerNumInfo[ 2 + 2 * ( sizeof( BOARD_USB_SERIAL ) - 1 ) ];
extern const uint8_t MyQuaDesc[ ];
extern const uint8_t MyBOSDesc[ ];
extern const uint8_t MyHIDReportDesc_KBD[ ];
extern const uint16_t MyHIDReportDesc_KBD_Len;
extern const uint8_t MyHIDReportDesc_CFG[ ];
extern const uint16_t MyHIDReportDesc_CFG_Len;
extern const uint8_t MyHIDReportDesc_EXTRA[ ];   /* interface 2: consumer id 3 + system id 4 */
extern const uint16_t MyHIDReportDesc_EXTRA_Len;
extern uint8_t TAB_USB_FS_OSC_DESC[ ];
extern uint8_t TAB_USB_HS_OSC_DESC[ ];

/* fill UTF-16LE string descriptors from the board identity (call before USB init) */
void usb_desc_init( void );

#endif /* _USB_DESC_H_ */
