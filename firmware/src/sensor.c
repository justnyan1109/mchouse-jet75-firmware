/* Hall sensor matrix acquisition (board topology in board.h).
 *
 * ADC1 + ADC2 run in dual regular simultaneous mode, 5 ranked channels each (scan mode,
 * single conversion per software trigger). Each trigger converts 5 pairs = 10 keys and
 * DMA1_Channel1 moves the 5 packed u32 results (ADC1 low / ADC2 high) into RAM. We drive
 * the banks from sensor_task(): select bank on PC0..PC2, arm DMA to that bank's buffer,
 * write SWSTART, and collect the words when the DMA transfer-complete flag is set.
 */
#include "ch32v30x.h"
#include "ch32v30x_rcc.h"
#include "ch32v30x_gpio.h"
#include "ch32v30x_adc.h"
#include "ch32v30x_dma.h"
#include "ch32v30x_tim.h"
#include "board.h"
#include "sensor.h"

static uint32_t __attribute__((aligned(4))) dma_buf[ SENSOR_BANKS ][ SENSOR_RANKS ];

volatile uint16_t sensor_val[ SENSOR_KEYS ];
volatile uint16_t sensor_raw[ SENSOR_KEYS ];
volatile uint32_t sensor_scans;
volatile uint32_t sensor_errors = 0;

static uint16_t hist[ SENSOR_KEYS ][ 4 ];
static uint32_t hist_sum[ SENSOR_KEYS ];
static uint8_t  hist_pos[ SENSOR_KEYS ];
static uint8_t  sensor_inited;
static uint8_t  cur_active;
static uint8_t  cur_bank;
static uint8_t  next_bank;
static uint32_t wait_loops;

static const uint8_t adc1_channels[ SENSOR_RANKS ] = { 14, 0, 4, 6, 3 };
static const uint8_t adc2_channels[ SENSOR_RANKS ] = { 7, 1, 15, 2, 8 };

static void gpio_out_init( GPIO_TypeDef *port, uint32_t mask, uint32_t high_mask, uint32_t fast_mask )
{
    GPIO_InitTypeDef gi;
    if( mask & ~fast_mask )
    {
        gi.GPIO_Pin = (uint16_t)( mask & ~fast_mask );
        gi.GPIO_Speed = GPIO_Speed_2MHz;
        gi.GPIO_Mode = GPIO_Mode_Out_PP;
        GPIO_Init( port, &gi );
        if( high_mask & gi.GPIO_Pin ) GPIO_SetBits( port, gi.GPIO_Pin );
        else GPIO_ResetBits( port, gi.GPIO_Pin );
    }
    if( mask & fast_mask )
    {
        gi.GPIO_Pin = (uint16_t)( mask & fast_mask );
        gi.GPIO_Speed = GPIO_Speed_50MHz;
        gi.GPIO_Mode = GPIO_Mode_Out_PP;
        GPIO_Init( port, &gi );
        if( high_mask & gi.GPIO_Pin ) GPIO_SetBits( port, gi.GPIO_Pin );
        else GPIO_ResetBits( port, gi.GPIO_Pin );
    }
}

static void gpio_ain_init( GPIO_TypeDef *port, uint32_t mask )
{
    GPIO_InitTypeDef gi;
    gi.GPIO_Pin = (uint16_t)mask;
    gi.GPIO_Speed = GPIO_Speed_2MHz;
    gi.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init( port, &gi );
}

static void sensor_start_bank( uint8_t b )
{
    GPIO_TypeDef *bank_port = (GPIO_TypeDef *)BOARD_HALL_BANK_GPIO_BASE;
    uint32_t odr = bank_port->OUTDR;

    odr = ( odr & ~(uint32_t)BOARD_HALL_BANK_MASK ) | (uint32_t)b;
    bank_port->OUTDR = odr;

    DMA1_Channel1->CFGR &= ~1u;                 /* disable channel */
    DMA1->INTFCR = 0x0Fu;                        /* clear channel 1 flags (GL,TC,HT,TE) */
    DMA1_Channel1->MADDR = (uint32_t)&dma_buf[ b ][ 0 ];
    DMA1_Channel1->CNTR = SENSOR_RANKS;
    DMA1_Channel1->CFGR |= 1u;                  /* enable channel */

    cur_bank = b;
    cur_active = 1;
    wait_loops = 0;

    /* trigger the 5-rank dual conversion sequence once with TIM4 CC4.  TIM4 is stopped inline
       right after the compare event (one-shot, ~1 us): if the timer kept running, a delayed
       main loop (flash save with interrupts disabled > 32.7 ms timer period) would produce an
       extra trigger and permanently shift the ADC/DMA stream by one slot. */
    ADC1->CTLR2 |= 0x00100000u;
    TIM4->CTLR1 &= ~1u;
    TIM4->CNT = 0;
    TIM4->INTFR = 0;
    TIM4->CTLR1 |= 1u;
    {
        uint32_t guard = 2000u;
        while( ( TIM4->INTFR & 0x0010u ) == 0 && --guard != 0u ) { }   /* CC4IF */
    }
    TIM4->CTLR1 &= ~1u;
    TIM4->INTFR = 0;
}

static void sensor_process( uint8_t b )
{
    uint32_t *w = dma_buf[ b ];
    int r;
    for( r = 0; r < SENSOR_RANKS; r++ )
    {
        uint16_t lo = (uint16_t)( w[ r ] & 0xFFFFu );
        uint16_t hi = (uint16_t)( w[ r ] >> 16 );
        uint16_t v[ 2 ];
        int h;
        v[ 0 ] = lo;
        v[ 1 ] = hi;
        for( h = 0; h < 2; h++ )
        {
            int k = 2 * ( (int)b * SENSOR_RANKS + r ) + h;
            uint16_t raw = v[ h ];
            uint8_t p = hist_pos[ k ];
            hist_sum[ k ] -= hist[ k ][ p ];
            hist[ k ][ p ] = raw;
            hist_sum[ k ] += raw;
            hist_pos[ k ] = (uint8_t)( ( p + 1 ) & 3 );
            sensor_raw[ k ] = raw;
            sensor_val[ k ] = (uint16_t)( ( hist_sum[ k ] + 2u ) >> 2 );
        }
    }
}

void sensor_init( void )
{
    ADC_InitTypeDef ai;
    DMA_InitTypeDef di;
    int i;

    for( i = 0; i < SENSOR_KEYS; i++ )
    {
        sensor_val[ i ] = 0;
        sensor_raw[ i ] = 0;
        hist_sum[ i ] = 0;
        hist_pos[ i ] = 0;
    }
    sensor_scans = 0;
    sensor_errors = 0;
    next_bank = 0;
    cur_active = 0;

    RCC_AHBPeriphClockCmd( RCC_AHBPeriph_DMA1, ENABLE );
    RCC_APB2PeriphClockCmd( RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB | RCC_APB2Periph_GPIOC |
                            RCC_APB2Periph_ADC1 | RCC_APB2Periph_ADC2, ENABLE );
    RCC_APB1PeriphClockCmd( RCC_APB1Periph_TIM4, ENABLE );
    RCC_ADCCLKConfig( RCC_PCLK2_Div8 );

    /* TIM4 CC4 = ADC regular trigger source: 96 MHz / 48 = 2 MHz, CCR4 = 2 (1 us after start) */
    {
        TIM_TimeBaseInitTypeDef tb;
        TIM_OCInitTypeDef oc;
        TIM_TimeBaseStructInit( &tb );
        tb.TIM_Prescaler = 47;
        tb.TIM_CounterMode = TIM_CounterMode_Up;
        tb.TIM_Period = 0xFFFE;
        tb.TIM_ClockDivision = TIM_CKD_DIV1;
        TIM_TimeBaseInit( TIM4, &tb );
        TIM_OCStructInit( &oc );
        oc.TIM_OCMode = TIM_OCMode_PWM1;
        oc.TIM_OutputState = TIM_OutputState_Enable;
        oc.TIM_Pulse = 2;
        oc.TIM_OCPolarity = TIM_OCPolarity_High;
        TIM_OC4Init( TIM4, &oc );
        TIM4->INTFR = 0;
        TIM_Cmd( TIM4, DISABLE );
    }

    /* analog inputs + board control outputs (same as the stock init) */
    gpio_ain_init( GPIOA, BOARD_HALL_AIN_GPIOA_MASK );
    gpio_ain_init( GPIOC, BOARD_HALL_AIN_GPIOC_MASK );
    gpio_ain_init( GPIOB, BOARD_HALL_AIN_GPIOB_MASK );
    gpio_out_init( GPIOC, BOARD_GPIO_OUT_C_MASK, BOARD_GPIO_OUT_C_HIGH, 0 );
    gpio_out_init( GPIOA, BOARD_GPIO_OUT_A_MASK, BOARD_GPIO_OUT_A_HIGH, BOARD_GPIO_OUT_A_FAST );

    /* DMA1 channel 1: ADC1->RDATAR -> dma_buf[bank][5], 32-bit words */
    DMA_DeInit( DMA1_Channel1 );
    di.DMA_PeripheralBaseAddr = (uint32_t)&ADC1->RDATAR;
    di.DMA_MemoryBaseAddr = (uint32_t)&dma_buf[ 0 ][ 0 ];
    di.DMA_DIR = DMA_DIR_PeripheralSRC;
    di.DMA_BufferSize = SENSOR_RANKS;
    di.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
    di.DMA_MemoryInc = DMA_MemoryInc_Enable;
    di.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Word;
    di.DMA_MemoryDataSize = DMA_MemoryDataSize_Word;
    di.DMA_Mode = DMA_Mode_Normal;
    di.DMA_Priority = DMA_Priority_VeryHigh;
    di.DMA_M2M = DMA_M2M_Disable;
    DMA_Init( DMA1_Channel1, &di );
    DMA_Cmd( DMA1_Channel1, DISABLE );
    DMA1->INTFCR = 0x0Fu;

    /* ADC1 + ADC2: dual regular simultaneous, scan of 5 ranks, software triggered */
    ADC_DeInit( ADC1 );
    ADC_DeInit( ADC2 );
    ai.ADC_Mode = ADC_Mode_RegSimult;
    ai.ADC_ScanConvMode = ENABLE;
    ai.ADC_ContinuousConvMode = DISABLE;
    ai.ADC_ExternalTrigConv = ADC_ExternalTrigConv_T4_CC4;
    ai.ADC_DataAlign = ADC_DataAlign_Right;
    ai.ADC_NbrOfChannel = SENSOR_RANKS;
    ai.ADC_OutputBuffer = ADC_OutputBuffer_Disable;
    ai.ADC_Pga = ADC_Pga_1;
    ADC_Init( ADC1, &ai );
    ADC_Init( ADC2, &ai );
    for( i = 0; i < (int)SENSOR_RANKS; i++ )
    {
        ADC_RegularChannelConfig( ADC1, adc1_channels[ i ], (uint8_t)( i + 1 ), ADC_SampleTime_13Cycles5 );
        ADC_RegularChannelConfig( ADC2, adc2_channels[ i ], (uint8_t)( i + 1 ), ADC_SampleTime_13Cycles5 );
    }
    ADC_DMACmd( ADC1, ENABLE );
    ADC_Cmd( ADC1, ENABLE );
    ADC_BufferCmd( ADC1, DISABLE );
    ADC_Cmd( ADC2, ENABLE );
    ADC_BufferCmd( ADC2, DISABLE );

    ADC_ResetCalibration( ADC1 );
    while( ADC_GetResetCalibrationStatus( ADC1 ) ) { }
    ADC_StartCalibration( ADC1 );
    while( ADC_GetCalibrationStatus( ADC1 ) ) { }
    ADC_ResetCalibration( ADC2 );
    while( ADC_GetResetCalibrationStatus( ADC2 ) ) { }
    ADC_StartCalibration( ADC2 );
    while( ADC_GetCalibrationStatus( ADC2 ) ) { }
    ADC2->CTLR2 |= 0x00100000u;                 /* EXTTRIG on the slave as well (stock does this) */

    sensor_inited = 1;
}

void sensor_task( void )
{
    if( !sensor_inited ) return;
    if( !cur_active )
    {
        sensor_start_bank( next_bank );
        return;
    }
    if( DMA1->INTFR & 0x02u )                    /* TCIF1: 5 words transferred */
    {
        uint8_t b = cur_bank;
        DMA1_Channel1->CFGR &= ~1u;
        DMA1->INTFCR = 0x0Fu;
        sensor_process( b );
        cur_active = 0;
        next_bank = (uint8_t)( ( b + 1u ) % SENSOR_BANKS );
        if( next_bank == 0 ) sensor_scans++;
        sensor_start_bank( next_bank );
        return;
    }
    if( ++wait_loops > 200000u )
    {
        /* timeout: retrigger the same bank */
        sensor_errors++;
        DMA1_Channel1->CFGR &= ~1u;
        DMA1->INTFCR = 0x0Fu;
        cur_active = 0;
        next_bank = cur_bank;
    }
}

int sensor_ready( void )
{
    return sensor_scans > 0 ? 1 : 0;
}

void sensor_debug( uint32_t out[ 12 ] )
{
    out[ 0 ] = sensor_scans;
    out[ 1 ] = sensor_errors;
    out[ 2 ] = DMA1_Channel1->CFGR;
    out[ 3 ] = DMA1_Channel1->CNTR;
    out[ 4 ] = DMA1->INTFR;
    out[ 5 ] = ADC1->STATR;
    out[ 6 ] = ADC1->CTLR2;
    out[ 7 ] = ADC1->RDATAR;
    out[ 8 ] = ADC2->CTLR2;
    out[ 9 ] = ADC1->RSQR1;
    out[ 10 ] = TIM4->CNT;
    out[ 11 ] = ( (uint32_t)ADC2->STATR << 16 ) | ( TIM4->CTLR1 & 0xFFFFu );
}
