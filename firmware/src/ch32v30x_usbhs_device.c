/********************************** (C) COPYRIGHT *******************************
 * File Name          : ch32v30x_usbhs_device.c
 * Author             : WCH
 * Version            : V1.0.0
 * Date               : 2023/11/20
 * Description        : ch32v30x series usb interrupt Processing.
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
* Attention: This software (modified or not) and binary are used for 
* microcontroller manufactured by Nanjing Qinheng Microelectronics.
*******************************************************************************/


/*******************************************************************************/
/* Header File */
#include "ch32v30x_usbhs_device.h"
#include "usb_desc.h"
#include "hid.h"
#include "ch32v30x_usb.h"
/*******************************************************************************/
/* Variable Definition */
/* test mode */
volatile uint8_t  USBHS_Test_Flag;
__attribute__ ((aligned(4))) uint8_t IFTest_Buf[ 53 ] =
{
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
    0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE,
    0xFE,//26
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,//37
    0x7F, 0xBF, 0xDF, 0xEF, 0xF7, 0xFB, 0xFD,//44
    0xFC, 0x7E, 0xBF, 0xDF, 0xEF, 0xF7, 0xFB, 0xFD, 0x7E//53
};

/* Global */
const    uint8_t  *pUSBHS_Descr;

/* Setup Request */
volatile uint8_t  USBHS_SetupReqCode;
volatile uint8_t  USBHS_SetupReqType;
volatile uint16_t USBHS_SetupReqValue;
volatile uint16_t USBHS_SetupReqIndex;
volatile uint16_t USBHS_SetupReqLen;

/* USB Device Status */
volatile uint8_t  USBHS_DevConfig;
volatile uint8_t  USBHS_DevAddr;
volatile uint16_t USBHS_DevMaxPackLen;
volatile uint8_t  USBHS_DevSpeed;
volatile uint8_t  USBHS_DevSleepStatus;
volatile uint8_t  USBHS_DevEnumStatus;

/* HID Class Command */
volatile uint8_t USBHS_HidIdle;
volatile uint8_t USBHS_HidProtocol;
volatile uint16_t Hid_Report_Ptr;

/* Endpoint Buffer */
__attribute__ ((aligned(4))) uint8_t USBHS_EP0_Buf[ DEF_USBD_UEP0_SIZE ];
__attribute__ ((aligned(4))) uint8_t USBHS_EP2_Tx_Buf[ DEF_USBD_HS_PACK_SIZE ];
__attribute__ ((aligned(4))) uint8_t USBHS_EP3_Tx_Buf[ DEF_USBD_HS_PACK_SIZE ];
__attribute__ ((aligned(4))) uint8_t USBHS_EP4_Tx_Buf[ DEF_USB_EP4_HS_SIZE ];
/* CDC ACM virtual COM port buffers / state (EP5 notify IN, EP6 bulk IN, EP7 bulk OUT) */
__attribute__ ((aligned(4))) uint8_t USBHS_EP5_Tx_Buf[ DEF_USB_EP5_HS_SIZE ];
__attribute__ ((aligned(4))) uint8_t USBHS_EP6_Tx_Buf[ DEF_USB_EP6_HS_SIZE ];
__attribute__ ((aligned(4))) uint8_t USBHS_EP7_Rx_Buf[ DEF_USB_EP7_HS_SIZE ];
#define USB_CDC_RX_RING_SIZE  512u
static uint8_t  usb_cdc_rx_ring[ USB_CDC_RX_RING_SIZE ];
static volatile uint16_t usb_cdc_rx_head;
static volatile uint16_t usb_cdc_rx_tail;
static uint8_t  usb_cdc_line_coding[ 7 ] = { 0x00, 0xC2, 0x01, 0x00, 0x00, 0x00, 0x08 }; /* 115200 8N1 */
#define USB_CDC_SET_LINE_CODING        0x20
#define USB_CDC_GET_LINE_CODING        0x21
#define USB_CDC_SET_CONTROL_LINE_STATE 0x22
#define USB_CDC_SEND_BREAK             0x23
/* keyboard interface state */
volatile uint8_t hid_kbd_leds = 0;
volatile uint8_t hid_kbd_protocol = 1;      /* 1 = boot protocol (default), 0 = report protocol */
uint8_t hid_kbd_in_report[ 8 ];             /* last boot keyboard report (for GET_REPORT) */

/* USB IN Endpoint Busy Flag */
volatile uint8_t  USBHS_Endp_Busy[ DEF_UEP_NUM ];

/* HID single-report mailbox (jet75 custom firmware) */
__attribute__ ((aligned(4))) uint8_t hid_rx_dma[ DEF_USB_EP1_HS_SIZE ];
volatile uint16_t hid_rx_len;
volatile uint8_t  hid_rx_flag;
__attribute__ ((aligned(4))) uint8_t HID_Report_Buffer[ DEF_USBD_HS_PACK_SIZE ];
volatile uint8_t HID_Set_Report_Flag;
volatile uint16_t Data_Pack_Max_Len;
volatile uint8_t  Head_Pack_Len;

/******************************************************************************/
/* Interrupt Service Routine Declaration*/
void USBHS_IRQHandler(void) __attribute__((interrupt("machine")));

/*********************************************************************
 * @fn      USB_TestMode_Deal
 *
 * @brief   Eye Diagram Test Function Processing.
 *
 * @return  none
 *
 */
void USB_TestMode_Deal( void )
{
    /* start test */
    USBHS_Test_Flag &= ~0x80;
    if( USBHS_SetupReqIndex == 0x0100 )
    {
        /* Test_J */
        USBHSD->SUSPEND &= ~TEST_MASK;
        USBHSD->SUSPEND |= TEST_J;
        USBHSD->CONTROL |= USBHS_UC_HOST_MODE;
    }
    else if( USBHS_SetupReqIndex == 0x0200 )
    {
        /* Test_K */
        USBHSD->SUSPEND &= ~TEST_MASK;
        USBHSD->SUSPEND |= TEST_K;
        USBHSD->CONTROL |= USBHS_UC_HOST_MODE;
    }
    else if( USBHS_SetupReqIndex == 0x0300 )
    {
        /* Test_SE0_NAK */
        USBHSD->SUSPEND &= ~TEST_MASK;
        USBHSD->SUSPEND |= TEST_PACKET;
        USBHSD->DEV_AD = 0x00;
        USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_RES_NAK;
        USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_RES_NAK;
    }
    else if( USBHS_SetupReqIndex == 0x0400 )
    {
        /* Test_Packet */ 
        USBHSD->SUSPEND &= ~TEST_MASK;
        USBHSD->SUSPEND |= TEST_PACKET;

        USBHSD->CONTROL |= USBHS_UC_HOST_MODE;
        USBHSH->HOST_EP_CONFIG = USBHS_UH_EP_TX_EN | USBHS_UH_EP_RX_EN;
        USBHSH->HOST_EP_TYPE |= 0xff;

        USBHSH->HOST_TX_DMA = (uint32_t)(&IFTest_Buf[ 0 ]);
        USBHSH->HOST_TX_LEN = 53;
        USBHSH->HOST_EP_PID = ( USB_PID_SETUP << 4 );
        USBHSH->INT_FG = USBHS_UIF_TRANSFER;
    }
}

/*********************************************************************
 * @fn      USBHS_RCC_Init
 *
 * @brief   Initializes the clock for USB2.0 High speed device.
 *
 * @return  none
 */
void USBHS_RCC_Init( void )
{
    RCC_USBCLK48MConfig( RCC_USBCLK48MCLKSource_USBPHY );
    RCC_USBHSPLLCLKConfig( RCC_HSBHSPLLCLKSource_HSE );
    RCC_USBHSConfig( RCC_USBPLL_Div2 );
    RCC_USBHSPLLCKREFCLKConfig( RCC_USBHSPLLCKREFCLK_4M );
    RCC_USBHSPHYPLLALIVEcmd( ENABLE );
    RCC_AHBPeriphClockCmd( RCC_AHBPeriph_USBHS, ENABLE );
}

/*********************************************************************
 * @fn      USBHS_Device_Endp_Init
 *
 * @brief   Initializes USB device endpoints.
 *
 * @return  none
 */
void USBHS_Device_Endp_Init ( void )
{
    USBHSD->ENDP_CONFIG = USBHS_UEP0_T_EN | USBHS_UEP0_R_EN | USBHS_UEP1_R_EN | USBHS_UEP2_T_EN |
                          USBHS_UEP3_T_EN | USBHS_UEP4_T_EN | USBHS_UEP5_T_EN | USBHS_UEP6_T_EN |
                          USBHS_UEP7_R_EN;

    USBHSD->UEP0_MAX_LEN  = DEF_USBD_UEP0_SIZE;
    USBHSD->UEP1_MAX_LEN  = DEF_USB_EP1_HS_SIZE;
    USBHSD->UEP2_MAX_LEN  = DEF_USB_EP2_HS_SIZE;
    USBHSD->UEP3_MAX_LEN  = DEF_USB_EP3_HS_SIZE;
    USBHSD->UEP4_MAX_LEN  = 32;
    USBHSD->UEP5_MAX_LEN  = DEF_USB_EP5_HS_SIZE;
    USBHSD->UEP6_MAX_LEN  = DEF_USB_EP6_HS_SIZE;
    USBHSD->UEP7_MAX_LEN  = DEF_USB_EP7_HS_SIZE;

    USBHSD->UEP0_DMA    = (uint32_t)(uint8_t *)USBHS_EP0_Buf;
    USBHSD->UEP1_RX_DMA = (uint32_t)(uint8_t *)hid_rx_dma;
    USBHSD->UEP2_TX_DMA = (uint32_t)(uint8_t *)USBHS_EP2_Tx_Buf;
    USBHSD->UEP3_TX_DMA = (uint32_t)(uint8_t *)USBHS_EP3_Tx_Buf;
    USBHSD->UEP4_TX_DMA = (uint32_t)(uint8_t *)USBHS_EP4_Tx_Buf;
    USBHSD->UEP5_TX_DMA = (uint32_t)(uint8_t *)USBHS_EP5_Tx_Buf;
    USBHSD->UEP6_TX_DMA = (uint32_t)(uint8_t *)USBHS_EP6_Tx_Buf;
    USBHSD->UEP7_RX_DMA = (uint32_t)(uint8_t *)USBHS_EP7_Rx_Buf;

    USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_RES_ACK;
    USBHSD->UEP1_RX_CTRL = USBHS_UEP_R_RES_ACK;
    USBHSD->UEP2_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP3_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP4_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP5_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP6_TX_CTRL = USBHS_UEP_T_RES_NAK;
    USBHSD->UEP7_RX_CTRL = USBHS_UEP_R_RES_ACK;
    usb_cdc_rx_head = 0;
    usb_cdc_rx_tail = 0;

    /* Clear End-points Busy Status */
    for(uint8_t i=0; i<DEF_UEP_NUM; i++ )
    {
        USBHS_Endp_Busy[ i ] = 0;
    }
}

/*********************************************************************
 * @fn      USBHS_Device_Init
 *
 * @brief   Initializes USB high-speed device.
 *
 * @return  none
 */
void USBHS_Device_Init ( FunctionalState sta )
{
    if( sta )
    {
        USBHSD->CONTROL = USBHS_UC_CLR_ALL | USBHS_UC_RESET_SIE;
        Delay_Us(10);
        USBHSD->CONTROL &= ~USBHS_UC_RESET_SIE;
        USBHSD->HOST_CTRL = USBHS_UH_PHY_SUSPENDM;
        USBHSD->CONTROL = USBHS_UC_DMA_EN | USBHS_UC_INT_BUSY | USBHS_UC_SPEED_HIGH;
        USBHSD->INT_EN = USBHS_UIE_SETUP_ACT | USBHS_UIE_TRANSFER | USBHS_UIE_DETECT | USBHS_UIE_SUSPEND;
        USBHS_Device_Endp_Init( );
        USBHSD->CONTROL |= USBHS_UC_DEV_PU_EN;
        NVIC_EnableIRQ( USBHS_IRQn );
    }
    else
    {
        USBHSD->CONTROL = USBHS_UC_CLR_ALL | USBHS_UC_RESET_SIE;
        Delay_Us(10);
        USBHSD->CONTROL &= ~USBHS_UC_RESET_SIE;
		USBHSD->CONTROL = 0x00;
        NVIC_DisableIRQ( USBHS_IRQn );
    }
    USBHS_Endp_Busy[ 2 ] = 0;
}

/*********************************************************************
 * @fn      USBHS_Endp_DataUp
 *
 * @brief   usbhs device data upload
 *          input: endp  - end-point numbers
 *                 *pubf - data buffer
 *                 len   - load data length
 *                 mod   - 0: DEF_UEP_DMA_LOAD 1: DEF_UEP_CPY_LOAD
 *
 * @return  none
 */
uint8_t USBHS_Endp_DataUp( uint8_t endp, uint8_t *pbuf, uint16_t len, uint8_t mod )
{
    uint8_t endp_buf_mode, endp_en, endp_tx_ctrl;

    /* DMA config, endp_ctrl config, endp_len config */
    if( ( endp >= DEF_UEP1 ) && ( endp <= DEF_UEP15 ) )
    {
        endp_en =  USBHSD->ENDP_CONFIG;
        if( endp_en & USBHSD_UEP_TX_EN( endp ) )
        {
            if( ( USBHS_Endp_Busy[ endp ] & DEF_UEP_BUSY ) == 0x00 )
            {
                endp_buf_mode = USBHSD->BUF_MODE;
                /* if end-point buffer mode is double buffer */
                if( endp_buf_mode & USBHSD_UEP_DOUBLE_BUF( endp ) )
                {
                    /* end-point buffer mode is double buffer */
                    /* only end-point tx enable  */
                    if( ( endp_en & USBHSD_UEP_RX_EN( endp ) ) == 0x00 )
                    {
                        endp_tx_ctrl = USBHSD_UEP_TXCTRL( endp );
                        if( mod == DEF_UEP_DMA_LOAD )
                        {
                            if( (endp_tx_ctrl & USBHS_UEP_T_TOG_DATA1) == 0 )
                            {
                                /* use UEPn_TX_DMA */
                                USBHSD_UEP_TXDMA( endp ) = (uint32_t)pbuf;
                            }
                            else
                            {
                                /* use UEPn_RX_DMA */
                                USBHSD_UEP_RXDMA( endp ) = (uint32_t)pbuf;
                            }
                        }
                        else if( mod == DEF_UEP_CPY_LOAD )
                        {
                            if( (endp_tx_ctrl & USBHS_UEP_T_TOG_DATA1) == 0 )
                            {
                                /* use UEPn_TX_DMA */
                                memcpy( USBHSD_UEP_TXBUF( endp ), pbuf, len );
                            }
                            else
                            {
                                /* use UEPn_RX_DMA */
                                memcpy( USBHSD_UEP_RXBUF(endp), pbuf, len );
                            }
                        }
                        else
                        {
                            return 1;
                        }
                    }
                    else
                    {
                        return 1;
                    }
                }
                else
                {
                    /* end-point buffer mode is single buffer */
                    if( mod == DEF_UEP_DMA_LOAD )
                    {

                        USBHSD_UEP_TXDMA( endp ) = (uint32_t)pbuf;
                    }
                    else if( mod == DEF_UEP_CPY_LOAD )
                    {
                        memcpy( USBHSD_UEP_TXBUF(endp), pbuf, len );
                    }
                    else
                    {
                        return 1;
                    }
                }
                /* Set endpoint busy */
                USBHS_Endp_Busy[ endp ] |= DEF_UEP_BUSY;
                /* endpoint n response tx ack */
                USBHSD_UEP_TLEN( endp ) = len;
                USBHSD_UEP_TXCTRL( endp ) = ( USBHSD_UEP_TXCTRL( endp ) &= ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_ACK;
            }
            else
            {
                return 1;
            }
        }
        else
        {
            return 1;
        }
    }
    else
    {
        return 1;
    }

    return 0;
}

/*********************************************************************
 * @fn      usb_cdc_* - CDC ACM virtual COM port transport helpers
 */
int usb_cdc_ready( void )
{
    return ( USBHS_DevEnumStatus && USBHS_DevConfig ) ? 1 : 0;
}

uint16_t usb_cdc_packet_size( void )
{
    return ( USBHS_DevSpeed == USBHS_SPEED_HIGH ) ? (uint16_t)DEF_USB_EP6_HS_SIZE
                                                  : (uint16_t)DEF_USBD_FS_PACK_SIZE;
}

int usb_cdc_tx_busy( void )
{
    return ( USBHS_Endp_Busy[ DEF_UEP6 ] & DEF_UEP_BUSY ) ? 1 : 0;
}

int usb_cdc_tx_packet( const uint8_t *buf, uint16_t len )
{
    if( !usb_cdc_ready( ) ) return -1;
    if( USBHS_Endp_Busy[ DEF_UEP6 ] & DEF_UEP_BUSY ) return -1;
    if( len > DEF_USB_EP6_HS_SIZE ) return -1;
    if( len > 0 && buf )
    {
        memcpy( USBHS_EP6_Tx_Buf, buf, len );
    }
    USBHS_Endp_Busy[ DEF_UEP6 ] |= DEF_UEP_BUSY;
    USBHSD->UEP6_TX_LEN  = len;
    USBHSD->UEP6_TX_CTRL = ( USBHSD->UEP6_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_ACK;
    return 0;
}

uint16_t usb_cdc_rx_pop( uint8_t *out, uint16_t max )
{
    uint16_t n = 0;
    uint16_t tail = usb_cdc_rx_tail;
    uint16_t head = usb_cdc_rx_head;
    while( n < max && tail != head )
    {
        out[ n++ ] = usb_cdc_rx_ring[ tail ];
        tail = (uint16_t)( ( tail + 1u ) & ( USB_CDC_RX_RING_SIZE - 1u ) );
    }
    usb_cdc_rx_tail = tail;
    return n;
}

/*********************************************************************
 * @fn      USBHS_IRQHandler
 *
 * @brief   This function handles USBHS exception.
 *
 * @return  none
 */
void USBHS_IRQHandler( void )
{
    uint8_t  intflag, intst, errflag;
    uint16_t len;


    intflag = USBHSD->INT_FG;
    intst = USBHSD->INT_ST;

    if( intflag & USBHS_UIF_TRANSFER )
    {
        switch( intst & USBHS_UIS_TOKEN_MASK )
        {
            /* data-in stage processing */
            case USBHS_UIS_TOKEN_IN:
                switch ( intst & ( USBHS_UIS_TOKEN_MASK | USBHS_UIS_ENDP_MASK ) )
                {
                    /* end-point 0 data in interrupt */
                    case USBHS_UIS_TOKEN_IN | DEF_UEP0:
                        if( USBHS_SetupReqLen == 0 )
                        {
                            USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_ACK;
                        }
                        if ( ( USBHS_SetupReqType & USB_REQ_TYP_MASK ) != USB_REQ_TYP_STANDARD )
                        {
                            /* Non-standard request endpoint 0 Data upload */
                            if (( USBHS_SetupReqType & USB_REQ_TYP_MASK ) == USB_REQ_TYP_CLASS)
                            {
                                switch( USBHS_SetupReqCode )
                                {
                                    case HID_GET_REPORT:
                                        len = USBHS_SetupReqLen >= DEF_USBD_UEP0_SIZE ? DEF_USBD_UEP0_SIZE : USBHS_SetupReqLen;
                                        memcpy(USBHS_EP0_Buf, &HID_Report_Buffer[Hid_Report_Ptr], len);
                                        USBHS_SetupReqLen -= len;
                                        Hid_Report_Ptr += len;
                                        USBHSD->UEP0_TX_LEN = len;
                                        USBHSD->UEP0_TX_CTRL ^= USBHS_UEP_T_TOG_DATA1;
                                        break;
                                    default:
                                        break;
                                }
                            }
                            else
                            {
                                errflag = 0xFF;
                            }

                        }
                        else
                        {
                            switch( USBHS_SetupReqCode )
                            {
                                case USB_GET_DESCRIPTOR:
                                    len = ( USBHS_SetupReqLen >= DEF_USBD_UEP0_SIZE )? DEF_USBD_UEP0_SIZE : USBHS_SetupReqLen;
                                    memcpy( USBHS_EP0_Buf, pUSBHS_Descr, len );
                                    USBHS_SetupReqLen -= len;
                                    pUSBHS_Descr += len;
                                    USBHSD->UEP0_TX_LEN = len;
                                    USBHSD->UEP0_TX_CTRL ^= USBHS_UEP_T_TOG_DATA1;
                                    break;

                                case USB_SET_ADDRESS:
                                    USBHSD->DEV_AD = USBHS_DevAddr;
                                    break;

                                default:
                                    break;
                            }
                        }

                        /* test mode */
                        if( USBHS_Test_Flag & 0x80 )
                        {
                            USB_TestMode_Deal( );
                        }
                        break;

                    /* end-point 1 data in interrupt */
                    case USBHS_UIS_TOKEN_IN | DEF_UEP1:
                        break;

                    /* end-point 2 data in interrupt */
                    case USBHS_UIS_TOKEN_IN | DEF_UEP2:
                        USBHSD->UEP2_TX_CTRL = (USBHSD->UEP2_TX_CTRL & ~USBHS_UEP_T_RES_MASK) | USBHS_UEP_T_RES_NAK;
                        USBHSD->UEP2_TX_CTRL ^= USBHS_UEP_T_TOG_DATA1;
                        USBHS_Endp_Busy[ DEF_UEP2 ] &= ~DEF_UEP_BUSY;
                        break;

                    /* end-point 3 data in interrupt (keyboard) */
                    case USBHS_UIS_TOKEN_IN | DEF_UEP3:
                        USBHSD->UEP3_TX_CTRL = (USBHSD->UEP3_TX_CTRL & ~USBHS_UEP_T_RES_MASK) | USBHS_UEP_T_RES_NAK;
                        USBHSD->UEP3_TX_CTRL ^= USBHS_UEP_T_TOG_DATA1;
                        USBHS_Endp_Busy[ DEF_UEP3 ] &= ~DEF_UEP_BUSY;
                        break;

                    /* end-point 4 data in interrupt (consumer / system) */
                    case USBHS_UIS_TOKEN_IN | DEF_UEP4:
                        USBHSD->UEP4_TX_CTRL = (USBHSD->UEP4_TX_CTRL & ~USBHS_UEP_T_RES_MASK) | USBHS_UEP_T_RES_NAK;
                        USBHSD->UEP4_TX_CTRL ^= USBHS_UEP_T_TOG_DATA1;
                        USBHS_Endp_Busy[ DEF_UEP4 ] &= ~DEF_UEP_BUSY;
                        break;

                    /* end-point 5 data in interrupt (CDC notify) */
                    case USBHS_UIS_TOKEN_IN | DEF_UEP5:
                        USBHSD->UEP5_TX_CTRL = (USBHSD->UEP5_TX_CTRL & ~USBHS_UEP_T_RES_MASK) | USBHS_UEP_T_RES_NAK;
                        USBHSD->UEP5_TX_CTRL ^= USBHS_UEP_T_TOG_DATA1;
                        USBHS_Endp_Busy[ DEF_UEP5 ] &= ~DEF_UEP_BUSY;
                        break;

                    /* end-point 6 data in interrupt (CDC bulk IN) */
                    case USBHS_UIS_TOKEN_IN | DEF_UEP6:
                        USBHSD->UEP6_TX_CTRL = (USBHSD->UEP6_TX_CTRL & ~USBHS_UEP_T_RES_MASK) | USBHS_UEP_T_RES_NAK;
                        USBHSD->UEP6_TX_CTRL ^= USBHS_UEP_T_TOG_DATA1;
                        USBHS_Endp_Busy[ DEF_UEP6 ] &= ~DEF_UEP_BUSY;
                        break;

                    default :
                        break;
                }
                break;

            /* data-out stage processing */
            case USBHS_UIS_TOKEN_OUT:
                switch( intst & ( USBHS_UIS_TOKEN_MASK | USBHS_UIS_ENDP_MASK ) )
                {
                    /* end-point 0 data out interrupt */
                    case USBHS_UIS_TOKEN_OUT | DEF_UEP0:
                        if ( intst & USBHS_UIS_TOG_OK )
                        {
							len = USBHSH->RX_LEN;
                            if ( ( USBHS_SetupReqType & USB_REQ_TYP_MASK ) != USB_REQ_TYP_STANDARD )
                            {
								/* Non-standard request end-point 0 Data download */
                                if (( USBHS_SetupReqType & USB_REQ_TYP_MASK ) == USB_REQ_TYP_CLASS)
                                {
                                    switch( USBHS_SetupReqCode )
                                    {
                                        case HID_SET_REPORT:
                                            if( (uint8_t)( USBHS_SetupReqIndex & 0xFF ) == DEF_USB_IFNUM_KBD )
                                            {
                                                /* keyboard LED output report (1 byte, wLength=1) */
                                                if( len > 0 ) hid_kbd_leds = USBHS_EP0_Buf[ 0 ];
                                                USBHS_SetupReqLen = 0;
                                            }
                                            else if( (uint8_t)( USBHS_SetupReqIndex & 0xFF ) == DEF_USB_IFNUM_EXTRA )
                                            {
                                                /* no output reports on the consumer/system interface: just ack */
                                                USBHS_SetupReqLen = 0;
                                            }
                                            else
                                            {
                                                if( Hid_Report_Ptr + len > sizeof( HID_Report_Buffer ) )
                                                {
                                                    len = sizeof( HID_Report_Buffer ) - Hid_Report_Ptr;
                                                    USBHS_SetupReqLen = len;
                                                }
                                                memcpy(&HID_Report_Buffer[Hid_Report_Ptr],USBHS_EP0_Buf,len);
											    USBHS_SetupReqLen -= len;
											    Hid_Report_Ptr += len;
                                                if (Hid_Report_Ptr >= USBHS_DevMaxPackLen)
                                                {
                                                    HID_Set_Report_Flag = SET_REPORT_WAIT_DEAL;
                                                }
                                            }
											USBHSD->UEP0_RX_CTRL ^= USBHS_UEP_R_TOG_DATA1;
                                            USBHSD->UEP0_RX_CTRL = (USBHSD->UEP0_RX_CTRL & USBHS_UEP_R_TOG_MASK) | USBHS_UEP_R_RES_ACK;
                                            
                                            break;
                                        case USB_CDC_SET_LINE_CODING:
                                            if( (uint8_t)( USBHS_SetupReqIndex & 0xFF ) == DEF_USB_IFNUM_CDC_COMM )
                                            {
                                                if( len >= 7 ) memcpy( usb_cdc_line_coding, USBHS_EP0_Buf, 7 );
                                                USBHS_SetupReqLen = 0;
                                                USBHSD->UEP0_TX_LEN = 0;
                                                USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_ACK;
                                            }
                                            break;
                                        default:
                                            break;
                                    }
                                }
                                else
                                {
                                    errflag = 0xFF;
                                }
                            }
							else
							{
								/* Standard request end-point 0 Data download */
							}
                        }
                        /* Control write: once all OUT data is consumed, arm the IN status
                         * stage ZLP. Without this the host's SET_REPORT (e.g. Caps Lock LED
                         * output report) never completes and the whole USB device wedges. */
                        if( USBHS_SetupReqLen == 0 )
                        {
                            USBHSD->UEP0_TX_LEN = 0;
                            USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_ACK;
                        }
                        break;

                    /* end-point 1 data out interrupt */
                    case USBHS_UIS_TOKEN_OUT | DEF_UEP1:
                        if ( intst & USBHS_UIS_TOG_OK )
                        {
                            /* single-report mailbox: store report, notify main loop */
                            USBHSD->UEP1_RX_CTRL ^= USBHS_UEP_R_TOG_DATA1;
                            hid_rx_len = USBHSD->RX_LEN;
                            if( hid_rx_len > sizeof( hid_rx_dma ) )
                            {
                                hid_rx_len = sizeof( hid_rx_dma );
                            }
                            hid_rx_flag = 1;
                        }
                        break;

                    /* end-point 7 data out interrupt (CDC bulk OUT) */
                    case USBHS_UIS_TOKEN_OUT | DEF_UEP7:
                        if ( intst & USBHS_UIS_TOG_OK )
                        {
                            uint16_t n = USBHSD->RX_LEN;
                            uint16_t k;
                            if( n > DEF_USB_EP7_HS_SIZE ) n = DEF_USB_EP7_HS_SIZE;
                            for( k = 0; k < n; k++ )
                            {
                                uint16_t next = (uint16_t)( ( usb_cdc_rx_head + 1u ) & ( USB_CDC_RX_RING_SIZE - 1u ) );
                                if( next == usb_cdc_rx_tail ) break; /* ring full: drop remainder */
                                usb_cdc_rx_ring[ usb_cdc_rx_head ] = USBHS_EP7_Rx_Buf[ k ];
                                usb_cdc_rx_head = next;
                            }
                            USBHSD->UEP7_RX_CTRL ^= USBHS_UEP_R_TOG_DATA1;
                        }
                        break;
                }
                break;
            /* Sof pack processing */
            case USBHS_UIS_TOKEN_SOF:
                break;

            default :
                break;
        }
        USBHSD->INT_FG = USBHS_UIF_TRANSFER;
    }
    else if( intflag & USBHS_UIF_SETUP_ACT )
    {
        USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_NAK;
        USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_NAK;

        /* Store All Setup Values */
        USBHS_SetupReqType  = pUSBHS_SetupReqPak->bRequestType;
        USBHS_SetupReqCode  = pUSBHS_SetupReqPak->bRequest;
        USBHS_SetupReqLen   = pUSBHS_SetupReqPak->wLength;
        USBHS_SetupReqValue = pUSBHS_SetupReqPak->wValue;
        USBHS_SetupReqIndex = pUSBHS_SetupReqPak->wIndex;

        len = 0;
        errflag = 0;
        if ( ( USBHS_SetupReqType & USB_REQ_TYP_MASK ) != USB_REQ_TYP_STANDARD )
        {

            if (( USBHS_SetupReqType & USB_REQ_TYP_MASK ) == USB_REQ_TYP_CLASS)
            {
                uint8_t iface = (uint8_t)( USBHS_SetupReqIndex & 0xFF );
                switch( USBHS_SetupReqCode )
                {
                    case HID_SET_REPORT:                            /* 0x09: SET_REPORT */
                        if( iface == DEF_USB_IFNUM_CFG )
                        {
                            Hid_Report_Ptr = 0;
                        }
                        else if( iface != DEF_USB_IFNUM_KBD && iface != DEF_USB_IFNUM_EXTRA )
                        {
                            errflag = 0xFF;
                        }
                        break;

                    case HID_GET_REPORT:                            /* 0x01: GET_REPORT */
                        if( iface == DEF_USB_IFNUM_CFG )
                        {
                            Hid_Report_Ptr = 0;
                            len = (USBHS_SetupReqLen >= DEF_USBD_UEP0_SIZE) ? DEF_USBD_UEP0_SIZE : USBHS_SetupReqLen;
                            memcpy( USBHS_EP0_Buf, &HID_Report_Buffer[Hid_Report_Ptr], len );
                            Hid_Report_Ptr += len;
                        }
                        else if( iface == DEF_USB_IFNUM_KBD )
                        {
                            uint8_t rtype = (uint8_t)( USBHS_SetupReqValue >> 8 );
                            if( rtype == 1 || rtype == 0 )
                            {
                                len = 8;
                                if( USBHS_SetupReqLen < len ) len = USBHS_SetupReqLen;
                                memcpy( USBHS_EP0_Buf, hid_kbd_in_report, len );
                            }
                            else
                            {
                                USBHS_EP0_Buf[ 0 ] = hid_kbd_leds;
                                len = 1;
                            }
                        }
                        else if( iface == DEF_USB_IFNUM_EXTRA )
                        {
                            memset( USBHS_EP0_Buf, 0, 8 );
                            len = 3;
                            if( USBHS_SetupReqLen < 3 ) len = USBHS_SetupReqLen;
                        }
                        else
                        {
                            errflag = 0xFF;
                        }
                        break;

                    case HID_SET_IDLE:                              /* 0x0A: SET_IDLE */
                        if( iface <= DEF_USB_IFNUM_EXTRA )
                        {
                            USBHS_HidIdle = (uint8_t)( USBHS_SetupReqValue >> 8 );
                        }
                        else
                        {
                            errflag = 0xFF;
                        }
                        break;

                    case HID_SET_PROTOCOL:                          /* 0x0B: SET_PROTOCOL */
                        if( iface == DEF_USB_IFNUM_KBD )
                        {
                            hid_kbd_protocol = (uint8_t)USBHS_SetupReqValue;
                        }
                        else if( iface != DEF_USB_IFNUM_CFG )
                        {
                            errflag = 0xFF;
                        }
                        break;

                    case HID_GET_IDLE:                              /* 0x02: GET_IDLE */
                        if( iface <= DEF_USB_IFNUM_EXTRA )
                        {
                            USBHS_EP0_Buf[ 0 ] = USBHS_HidIdle;
                            len = 1;
                        }
                        else
                        {
                            errflag = 0xFF;
                        }
                        break;

                    case HID_GET_PROTOCOL:                          /* 0x03: GET_PROTOCOL */
                        if( iface == DEF_USB_IFNUM_KBD )
                        {
                            USBHS_EP0_Buf[ 0 ] = hid_kbd_protocol;
                            len = 1;
                        }
                        else if( iface == DEF_USB_IFNUM_CFG || iface == DEF_USB_IFNUM_EXTRA )
                        {
                            USBHS_EP0_Buf[ 0 ] = 1;
                            len = 1;
                        }
                        else
                        {
                            errflag = 0xFF;
                        }
                        break;

                    /* CDC ACM class requests (communication interface 3) */
                    case USB_CDC_SET_LINE_CODING:                   /* 0x20: host -> device, 7 bytes data */
                        if( iface != DEF_USB_IFNUM_CDC_COMM ) errflag = 0xFF;
                        break;

                    case USB_CDC_GET_LINE_CODING:                   /* 0x21: device -> host, 7 bytes */
                        if( iface == DEF_USB_IFNUM_CDC_COMM )
                        {
                            memcpy( USBHS_EP0_Buf, usb_cdc_line_coding, 7 );
                            len = 7;
                        }
                        else
                        {
                            errflag = 0xFF;
                        }
                        break;

                    case USB_CDC_SET_CONTROL_LINE_STATE:            /* 0x22: DTR/RTS, no data */
                    case USB_CDC_SEND_BREAK:                        /* 0x23: no data */
                        if( iface != DEF_USB_IFNUM_CDC_COMM ) errflag = 0xFF;
                        break;

                    default:
                        errflag = 0xFF;
                        break;
                }
            }
            else
            {
                errflag = 0xFF;
            }
        }
        else
        {
            /* usb standard request processing */
            switch( USBHS_SetupReqCode )
            {
                /* get device/configuration/string/report/... descriptors */
                case USB_GET_DESCRIPTOR:
                    switch( (uint8_t)(USBHS_SetupReqValue>>8) )
                    {
                        /* get usb device descriptor */
                        case USB_DESCR_TYP_DEVICE:
                            pUSBHS_Descr = MyDevDescr;
                            len = DEF_USBD_DEVICE_DESC_LEN;
                            break;

                        /* get usb configuration descriptor */
                        case USB_DESCR_TYP_CONFIG:
                            /* Query current usb speed */
                            if( ( USBHSD->SPEED_TYPE & USBHS_SPEED_TYPE_MASK ) == USBHS_SPEED_HIGH )
                            {
                                /* High speed mode */
                                USBHS_DevSpeed = USBHS_SPEED_HIGH;
                                USBHS_DevMaxPackLen = DEF_USBD_HS_PACK_SIZE;
                                Head_Pack_Len = 2;
                                Data_Pack_Max_Len = DEF_USBD_HS_PACK_SIZE - Head_Pack_Len;

                            }
                            else
                            {
                                /* Full speed mode */
                                USBHS_DevSpeed = USBHS_SPEED_FULL;
                                USBHS_DevMaxPackLen = DEF_USBD_FS_PACK_SIZE;
                                Head_Pack_Len = 1;
                                Data_Pack_Max_Len = DEF_USBD_FS_PACK_SIZE - Head_Pack_Len;
                            }
                            if( USBHS_DevSpeed == USBHS_SPEED_HIGH )
                            {
                                /* High speed mode */
                                pUSBHS_Descr = MyCfgDescr_HS;
                                len = DEF_USBD_CONFIG_HS_DESC_LEN;
                            }
                            else
                            {
                                /* Full speed mode */
                                pUSBHS_Descr = MyCfgDescr_FS;
                                len = DEF_USBD_CONFIG_FS_DESC_LEN;
                            }
                            break;
                        case USB_DESCR_TYP_REPORT:
                        {
                            uint8_t iface = (uint8_t)( USBHS_SetupReqIndex & 0xFF );
                            if( iface == DEF_USB_IFNUM_KBD )
                            {
                                pUSBHS_Descr = MyHIDReportDesc_KBD;
                                len = DEF_USBD_KBD_REPORT_DESC_LEN;
                            }
                            else if( iface == DEF_USB_IFNUM_CFG )
                            {
                                pUSBHS_Descr = MyHIDReportDesc_CFG;
                                len = DEF_USBD_CFG_REPORT_DESC_LEN;
                            }
                            else if( iface == DEF_USB_IFNUM_EXTRA )
                            {
                                pUSBHS_Descr = MyHIDReportDesc_EXTRA;
                                len = DEF_USBD_EXTRA_REPORT_DESC_LEN;
                            }
                            else
                            {
                                errflag = 0xFF;
                            }
                            break;
                        }
                        case USB_DESCR_TYP_HID:
                        {
                            uint8_t iface = (uint8_t)( USBHS_SetupReqIndex & 0xFF );
                            if( iface == DEF_USB_IFNUM_KBD )
                            {
                                pUSBHS_Descr = ( USBHS_DevSpeed == USBHS_SPEED_HIGH ) ? &MyCfgDescr_HS[ USB_CFG_HID0_DESC_OFF ]
                                                                                        : &MyCfgDescr_FS[ USB_CFG_HID0_DESC_OFF ];
                                len = 9;
                            }
                            else if( iface == DEF_USB_IFNUM_CFG )
                            {
                                pUSBHS_Descr = ( USBHS_DevSpeed == USBHS_SPEED_HIGH ) ? &MyCfgDescr_HS[ USB_CFG_HID1_DESC_OFF ]
                                                                                        : &MyCfgDescr_FS[ USB_CFG_HID1_DESC_OFF ];
                                len = 9;
                            }
                            else if( iface == DEF_USB_IFNUM_EXTRA )
                            {
                                pUSBHS_Descr = ( USBHS_DevSpeed == USBHS_SPEED_HIGH ) ? &MyCfgDescr_HS[ USB_CFG_HID2_DESC_OFF ]
                                                                                        : &MyCfgDescr_FS[ USB_CFG_HID2_DESC_OFF ];
                                len = 9;
                            }
                            else
                            {
                                errflag = 0xFF;
                            }
                            break;
                        }
                        /* get usb string descriptor */
                        case USB_DESCR_TYP_STRING:
                            switch( (uint8_t)(USBHS_SetupReqValue&0xFF) )
                            {
                                /* Descriptor 0, Language descriptor */
                                case DEF_STRING_DESC_LANG:
                                    pUSBHS_Descr = MyLangDescr;
                                    len = DEF_USBD_LANG_DESC_LEN;
                                    break;

                                /* Descriptor 1, Manufacturers String descriptor */
                                case DEF_STRING_DESC_MANU:
                                    pUSBHS_Descr = MyManuInfo;
                                    len = DEF_USBD_MANU_DESC_LEN;
                                    break;

                                /* Descriptor 2, Product String descriptor */
                                case DEF_STRING_DESC_PROD:
                                    pUSBHS_Descr = MyProdInfo;
                                    len = DEF_USBD_PROD_DESC_LEN;
                                    break;

                                /* Descriptor 3, Serial-number String descriptor */
                                case DEF_STRING_DESC_SERN:
                                    pUSBHS_Descr = MySerNumInfo;
                                    len = DEF_USBD_SN_DESC_LEN;
                                    break;

                                default:
                                    errflag = 0xFF;
                                    break;
                            }
                            break;

                        /* get usb qualifier descriptor */
                        case USB_DESCR_TYP_QUALIF:
                            pUSBHS_Descr = MyQuaDesc;
                            len = DEF_USBD_QUALFY_DESC_LEN;
                            break;

                        /* get usb BOS descriptor */
                        case USB_DESCR_TYP_BOS:
                            /* USB 2.00 DO NOT support BOS descriptor */
                            errflag = 0xFF;
                            break;

                        /* get usb other-speed descriptor */
                        case USB_DESCR_TYP_SPEED:
                            if( USBHS_DevSpeed == USBHS_SPEED_HIGH )
                            {
                                /* High speed mode */
                                memcpy( &TAB_USB_HS_OSC_DESC[ 2 ], &MyCfgDescr_FS[ 2 ], DEF_USBD_CONFIG_FS_DESC_LEN - 2 );
                                pUSBHS_Descr = ( uint8_t * )&TAB_USB_HS_OSC_DESC[ 0 ];
                                len = DEF_USBD_CONFIG_FS_DESC_LEN;
                            }
                            else if( USBHS_DevSpeed == USBHS_SPEED_FULL )
                            {
                                /* Full speed mode */
                                memcpy( &TAB_USB_FS_OSC_DESC[ 2 ], &MyCfgDescr_HS[ 2 ], DEF_USBD_CONFIG_HS_DESC_LEN - 2 );
                                pUSBHS_Descr = ( uint8_t * )&TAB_USB_FS_OSC_DESC[ 0 ];
                                len = DEF_USBD_CONFIG_HS_DESC_LEN;
                            }
                            else
                            {
                                errflag = 0xFF;
                            }
                            break;
                        default :
                            errflag = 0xFF;
                            break;
                    }

                    /* Copy Descriptors to Endp0 DMA buffer */
                    if( USBHS_SetupReqLen>len )
                    {
                        USBHS_SetupReqLen = len;
                    }
                    len = (USBHS_SetupReqLen >= DEF_USBD_UEP0_SIZE) ? DEF_USBD_UEP0_SIZE : USBHS_SetupReqLen;
                    memcpy( USBHS_EP0_Buf, pUSBHS_Descr, len );
                    pUSBHS_Descr += len;
                    break;

                /* Set usb address */
                case USB_SET_ADDRESS:
                    USBHS_DevAddr = (uint16_t)(USBHS_SetupReqValue&0xFF);
                    break;

                /* Get usb configuration now set */
                case USB_GET_CONFIGURATION:
                    USBHS_EP0_Buf[0] = USBHS_DevConfig;
                    if ( USBHS_SetupReqLen > 1 )
                    {
                        USBHS_SetupReqLen = 1;
                    }
                    break;

                /* Set usb configuration to use */
                case USB_SET_CONFIGURATION:
                    USBHS_DevConfig = (uint16_t)(USBHS_SetupReqValue&0xFF);
                    USBHS_DevEnumStatus = 0x01;
                    break;

                /* Clear or disable one usb feature */
                case USB_CLEAR_FEATURE:
                    if ( ( USBHS_SetupReqType & USB_REQ_RECIP_MASK ) == USB_REQ_RECIP_ENDP )
                    {
                        /* Clear End-point Feature */
                        switch( (uint8_t)(USBHS_SetupReqIndex&0xFF) )
                        {
                            case ( DEF_UEP_OUT | DEF_UEP1 ):
                                /* Set End-point 1 OUT ACK */
                                USBHSD->UEP1_RX_CTRL = ( USBHSD->UEP1_RX_CTRL & ~( USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_MASK ) ) | USBHS_UEP_R_RES_ACK;
                                break;

                            case ( DEF_UEP_IN | DEF_UEP2 ):
                                /* Set End-point 2 IN NAK */
                                USBHSD->UEP2_TX_CTRL = ( USBHSD->UEP2_TX_CTRL & ~( USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_MASK ) ) | USBHS_UEP_T_RES_NAK;
                                break;

                            case ( DEF_UEP_IN | DEF_UEP3 ):
                                /* Set End-point 3 IN NAK */
                                USBHSD->UEP3_TX_CTRL = ( USBHSD->UEP3_TX_CTRL & ~( USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_MASK ) ) | USBHS_UEP_T_RES_NAK;
                                break;

                            case ( DEF_UEP_IN | DEF_UEP4 ):
                                /* Set End-point 4 IN NAK */
                                USBHSD->UEP4_TX_CTRL = ( USBHSD->UEP4_TX_CTRL & ~( USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_MASK ) ) | USBHS_UEP_T_RES_NAK;
                                break;

                            case ( DEF_UEP_IN | DEF_UEP5 ):
                                /* CDC notify IN: reset toggle, NAK */
                                USBHSD->UEP5_TX_CTRL = ( USBHSD->UEP5_TX_CTRL & ~( USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_MASK ) ) | USBHS_UEP_T_RES_NAK;
                                USBHS_Endp_Busy[ DEF_UEP5 ] &= ~DEF_UEP_BUSY;
                                break;

                            case ( DEF_UEP_IN | DEF_UEP6 ):
                                /* CDC bulk IN: reset toggle, NAK, clear busy */
                                USBHSD->UEP6_TX_CTRL = ( USBHSD->UEP6_TX_CTRL & ~( USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_MASK ) ) | USBHS_UEP_T_RES_NAK;
                                USBHS_Endp_Busy[ DEF_UEP6 ] &= ~DEF_UEP_BUSY;
                                break;

                            case ( DEF_UEP_OUT | DEF_UEP7 ):
                                /* CDC bulk OUT: reset toggle, ACK */
                                USBHSD->UEP7_RX_CTRL = ( USBHSD->UEP7_RX_CTRL & ~( USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_MASK ) ) | USBHS_UEP_R_RES_ACK;
                                break;

                            default:
                                errflag = 0xFF;
                                break;
                        }
                    }
                    else if(( USBHS_SetupReqType & USB_REQ_RECIP_MASK ) == USB_REQ_RECIP_DEVICE)
                    {
                        /* clear one device feature */
                        if((uint8_t)(USBHS_SetupReqValue&0xFF) == 0x01)
                        {
                            /* clear usb sleep status, device not prepare to sleep */
                            USBHS_DevSleepStatus &= ~0x01;
                        }
                    }
                    else
                    {
                        errflag = 0xFF;
                    }
                    break;

                /* set or enable one usb feature */
                case USB_SET_FEATURE:
                    if( ( USBHS_SetupReqType & USB_REQ_RECIP_MASK ) == USB_REQ_RECIP_DEVICE )
                    {
                        /* Set Device Feature */
                        if( (uint8_t)(USBHS_SetupReqValue&0xFF) == USB_REQ_FEAT_REMOTE_WAKEUP )
                        {
                            if( MyCfgDescr_FS[ 7 ] & 0x20 )
                            {
                                /* Set Wake-up flag, device prepare to sleep */
                                USBHS_DevSleepStatus |= 0x01;
                            }
                            else
                            {
                                errflag = 0xFF;
                            }
                        }
                        else if( (uint8_t)(USBHS_SetupReqValue&0xFF) == 0x02 )
                        {
                            /* test mode deal */
                            if( ( USBHS_SetupReqIndex == 0x0100 ) ||
                                ( USBHS_SetupReqIndex == 0x0200 ) ||
                                ( USBHS_SetupReqIndex == 0x0300 ) ||
                                ( USBHS_SetupReqIndex == 0x0400 ) )
                            {
                                /* Set the flag and wait for the status to be uploaded before proceeding with the actual operation */
                                USBHS_Test_Flag |= 0x80;
                            }
                        }
                        else
                        {
                            errflag = 0xFF;
                        }
                    }
                    else if( ( USBHS_SetupReqType & USB_REQ_RECIP_MASK ) == USB_REQ_RECIP_ENDP )
                    {
                        /* Set End-point Feature */
                        if( (uint8_t)(USBHS_SetupReqValue&0xFF) == USB_REQ_FEAT_ENDP_HALT )
                        {
                            switch((uint8_t)(USBHS_SetupReqIndex&0xFF) )
                            {
                                case ( DEF_UEP_OUT | DEF_UEP1 ) :
                                    USBHSD->UEP1_RX_CTRL = ( USBHSD->UEP1_RX_CTRL & ~USBHS_UEP_R_RES_MASK ) | USBHS_UEP_R_RES_STALL;
                                    break;

                                case ( DEF_UEP_IN | DEF_UEP2 ):
                                    USBHSD->UEP2_TX_CTRL = ( USBHSD->UEP2_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_STALL;
                                    break;

                                case ( DEF_UEP_IN | DEF_UEP3 ):
                                    USBHSD->UEP3_TX_CTRL = ( USBHSD->UEP3_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_STALL;
                                    break;

                                case ( DEF_UEP_IN | DEF_UEP4 ):
                                    USBHSD->UEP4_TX_CTRL = ( USBHSD->UEP4_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_STALL;
                                    break;

                                case ( DEF_UEP_IN | DEF_UEP5 ):
                                    USBHSD->UEP5_TX_CTRL = ( USBHSD->UEP5_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_STALL;
                                    break;

                                case ( DEF_UEP_IN | DEF_UEP6 ):
                                    USBHSD->UEP6_TX_CTRL = ( USBHSD->UEP6_TX_CTRL & ~USBHS_UEP_T_RES_MASK ) | USBHS_UEP_T_RES_STALL;
                                    break;

                                case ( DEF_UEP_OUT | DEF_UEP7 ):
                                    USBHSD->UEP7_RX_CTRL = ( USBHSD->UEP7_RX_CTRL & ~USBHS_UEP_R_RES_MASK ) | USBHS_UEP_R_RES_STALL;
                                    break;
                                default:
                                    errflag = 0xFF;
                                    break;
                            }
                        }
                        else
                        {
                            errflag = 0xFF;
                        }
                    }
                    else
                    {
                        errflag = 0xFF;
                    }
                    break;

                /* This request allows the host to select another setting for the specified interface  */
                case USB_GET_INTERFACE:
                    USBHS_EP0_Buf[0] = 0x00;
                    if ( USBHS_SetupReqLen > 1 )
                    {
                        USBHS_SetupReqLen = 1;
                    }
                    break;
                case USB_SET_INTERFACE:
                    break;

                /* host get status of specified device/interface/end-points */
                case USB_GET_STATUS:
                    USBHS_EP0_Buf[0] = 0x00;
                    USBHS_EP0_Buf[1] = 0x00;
                    if( ( USBHS_SetupReqType & USB_REQ_RECIP_MASK ) == USB_REQ_RECIP_ENDP )
                    {
                        if((uint8_t)(USBHS_SetupReqIndex&0xFF) == ( DEF_UEP_OUT | DEF_UEP1 ) )
                        {
                            if( ( USBHSD->UEP1_RX_CTRL & USBHS_UEP_R_RES_MASK ) == USBHS_UEP_R_RES_STALL )
                            {
                                USBHS_EP0_Buf[ 0 ] = 0x01;
                            }
                        }
                        else if((uint8_t)(USBHS_SetupReqIndex&0xFF) == (DEF_UEP2 | DEF_UEP_IN))
                        {
                            if( ( USBHSD->UEP2_TX_CTRL & USBHS_UEP_T_RES_MASK ) == USBHS_UEP_T_RES_STALL )
                            {
                                USBHS_EP0_Buf[ 0 ] = 0x01;
                            }
                        }
                        else if((uint8_t)(USBHS_SetupReqIndex&0xFF) == (DEF_UEP3 | DEF_UEP_IN))
                        {
                            if( ( USBHSD->UEP3_TX_CTRL & USBHS_UEP_T_RES_MASK ) == USBHS_UEP_T_RES_STALL )
                            {
                                USBHS_EP0_Buf[ 0 ] = 0x01;
                            }
                        }
                        else if((uint8_t)(USBHS_SetupReqIndex&0xFF) == (DEF_UEP4 | DEF_UEP_IN))
                        {
                            if( ( USBHSD->UEP4_TX_CTRL & USBHS_UEP_T_RES_MASK ) == USBHS_UEP_T_RES_STALL )
                            {
                                USBHS_EP0_Buf[ 0 ] = 0x01;
                            }
                        }
                        else if((uint8_t)(USBHS_SetupReqIndex&0xFF) == (DEF_UEP5 | DEF_UEP_IN))
                        {
                            if( ( USBHSD->UEP5_TX_CTRL & USBHS_UEP_T_RES_MASK ) == USBHS_UEP_T_RES_STALL )
                            {
                                USBHS_EP0_Buf[ 0 ] = 0x01;
                            }
                        }
                        else if((uint8_t)(USBHS_SetupReqIndex&0xFF) == (DEF_UEP6 | DEF_UEP_IN))
                        {
                            if( ( USBHSD->UEP6_TX_CTRL & USBHS_UEP_T_RES_MASK ) == USBHS_UEP_T_RES_STALL )
                            {
                                USBHS_EP0_Buf[ 0 ] = 0x01;
                            }
                        }
                        else if((uint8_t)(USBHS_SetupReqIndex&0xFF) == (DEF_UEP_OUT | DEF_UEP7))
                        {
                            if( ( USBHSD->UEP7_RX_CTRL & USBHS_UEP_R_RES_MASK ) == USBHS_UEP_R_RES_STALL )
                            {
                                USBHS_EP0_Buf[ 0 ] = 0x01;
                            }
                        }
                    }
                    else if( ( USBHS_SetupReqType & USB_REQ_RECIP_MASK ) == USB_REQ_RECIP_DEVICE )
                    {
                          if( USBHS_DevSleepStatus & 0x01 )
                          {
                              USBHS_EP0_Buf[ 0 ] = 0x02;
                          }
                          else
                          {
                              USBHS_EP0_Buf[ 0 ] = 0x00;
                          }
                    }

                    if ( USBHS_SetupReqLen > 2 )
                    {
                        USBHS_SetupReqLen = 2;
                    }
                    break;

                default:
                    errflag = 0xFF;
                    break;
            }
        }

        /* errflag = 0xFF means a request not support or some errors occurred, else correct */
        if( errflag == 0xFF )
        {
            /* if one request not support, return stall */
            USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_STALL;
            USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_STALL;
        }
        else
        {
            /* end-point 0 data Tx/Rx */
            if( USBHS_SetupReqType & DEF_UEP_IN )
            {
                len = ( USBHS_SetupReqLen > DEF_USBD_UEP0_SIZE ) ? DEF_USBD_UEP0_SIZE : USBHS_SetupReqLen;
                USBHS_SetupReqLen -= len;
                USBHSD->UEP0_TX_LEN = len;
                USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_ACK;
            }
            else
            {
                if( USBHS_SetupReqLen == 0 )
                {
                    USBHSD->UEP0_TX_LEN = 0;
                    USBHSD->UEP0_TX_CTRL = USBHS_UEP_T_TOG_DATA1 | USBHS_UEP_T_RES_ACK;
                }
                else
                {
                    USBHSD->UEP0_RX_CTRL = USBHS_UEP_R_TOG_DATA1 | USBHS_UEP_R_RES_ACK;
                }
            }
        }
        USBHSD->INT_FG = USBHS_UIF_SETUP_ACT;
    }
    else if( intflag & USBHS_UIF_BUS_RST )
    {
        /* usb reset interrupt processing */
        USBHS_DevConfig = 0;
        USBHS_DevAddr = 0;
        USBHS_DevSleepStatus = 0;
        USBHS_DevEnumStatus = 0;
        USBHSD->DEV_AD = 0;
        USBHS_Device_Endp_Init( );
        USBHSD->INT_FG = USBHS_UIF_BUS_RST;
    }
    else if( intflag & USBHS_UIF_SUSPEND )
    {
        /* usb suspend interrupt processing */
        USBHSD->INT_FG = USBHS_UIF_SUSPEND;
        Delay_Us(10);
        if ( USBHSD->MIS_ST & USBHS_UMS_SUSPEND )
        {
            USBHS_DevSleepStatus |= 0x02;
            if( USBHS_DevSleepStatus == 0x03 )
            {
                /* Handling usb sleep here */

            }
        }
        else
        {
            USBHS_DevSleepStatus &= ~0x02;
        }
    }
    else
    {
        /* other interrupts */
        USBHSD->INT_FG = intflag;
    }
}

/*********************************************************************
 * @fn      USBHS_Send_Resume
 *
 * @brief   Send usb k signal, Wake up usb host
 *
 * @return  none
 */
void USBHS_Send_Resume( void )
{
    USBHSH->HOST_CTRL |= USBHS_UH_REMOTE_WKUP;
    Delay_Ms( 5 );
    USBHSH->HOST_CTRL &= ~USBHS_UH_REMOTE_WKUP;
    Delay_Ms( 1 );
}
