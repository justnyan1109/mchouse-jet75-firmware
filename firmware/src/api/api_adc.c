/* api_adc.c - dual regular simultaneous ADC scanner (CH32V30x).
 *
 * See api_adc.h for the contract.  This file owns all CH32V30x ADC/DMA/TIM4
 * register details for the analog matrix; high-level code just starts a scan
 * into its own buffer, polls for completion and aborts on timeout.
 */
#include "api_adc.h"
#include "ch32v30x.h"
#include "ch32v30x_rcc.h"
#include "ch32v30x_adc.h"
#include "ch32v30x_dma.h"
#include "ch32v30x_tim.h"

static uint8_t s_ranks;
static uint8_t s_inited;

void api_adc_dual_init( const api_adc_dual_cfg_t *cfg )
{
    ADC_InitTypeDef ai;
    DMA_InitTypeDef di;
    TIM_TimeBaseInitTypeDef tb;
    TIM_OCInitTypeDef oc;
    int i;

    if( !cfg || !cfg->ch_primary || !cfg->ch_secondary ) return;
    if( cfg->ranks == 0u || cfg->ranks > 8u ) return;
    s_ranks = cfg->ranks;

    RCC_AHBPeriphClockCmd( RCC_AHBPeriph_DMA1, ENABLE );
    RCC_APB2PeriphClockCmd( RCC_APB2Periph_ADC1 | RCC_APB2Periph_ADC2, ENABLE );
    RCC_APB1PeriphClockCmd( RCC_APB1Periph_TIM4, ENABLE );
    RCC_ADCCLKConfig( RCC_PCLK2_Div8 );

    /* TIM4 CC4 = ADC regular trigger source: 96 MHz / 48 = 2 MHz, CCR4 = 2 (1 us). */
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

    /* DMA1 channel 1: ADC1->RDATAR -> destination buffer, 32-bit words. */
    DMA_DeInit( DMA1_Channel1 );
    di.DMA_PeripheralBaseAddr = (uint32_t)&ADC1->RDATAR;
    di.DMA_MemoryBaseAddr = 0;
    di.DMA_DIR = DMA_DIR_PeripheralSRC;
    di.DMA_BufferSize = s_ranks;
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

    /* ADC1 + ADC2: dual regular simultaneous, scan of ranks, TIM4 CC4 trigger. */
    ADC_DeInit( ADC1 );
    ADC_DeInit( ADC2 );
    ai.ADC_Mode = ADC_Mode_RegSimult;
    ai.ADC_ScanConvMode = ENABLE;
    ai.ADC_ContinuousConvMode = DISABLE;
    ai.ADC_ExternalTrigConv = ADC_ExternalTrigConv_T4_CC4;
    ai.ADC_DataAlign = ADC_DataAlign_Right;
    ai.ADC_NbrOfChannel = s_ranks;
    ai.ADC_OutputBuffer = ADC_OutputBuffer_Disable;
    ai.ADC_Pga = ADC_Pga_1;
    ADC_Init( ADC1, &ai );
    ADC_Init( ADC2, &ai );
    for( i = 0; i < (int)s_ranks; i++ )
    {
        ADC_RegularChannelConfig( ADC1, cfg->ch_primary[ i ], (uint8_t)( i + 1 ), ADC_SampleTime_13Cycles5 );
        ADC_RegularChannelConfig( ADC2, cfg->ch_secondary[ i ], (uint8_t)( i + 1 ), ADC_SampleTime_13Cycles5 );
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
    ADC2->CTLR2 |= 0x00100000u;     /* slave also gets TIM4 CC4 as external trigger */

    s_inited = 1;
}

void api_adc_dual_scan_start( uint32_t *dst_words )
{
    if( !s_inited || !dst_words ) return;

    DMA1_Channel1->CFGR &= ~1u;
    DMA1->INTFCR = 0x0Fu;
    DMA1_Channel1->MADDR = (uint32_t)dst_words;
    DMA1_Channel1->CNTR = s_ranks;
    DMA1_Channel1->CFGR |= 1u;

    /* One-shot TIM4 CC4 pulse; stop the timer immediately after CC4IF to avoid
       extra triggers after long interrupt-disabled sections (e.g. flash save). */
    ADC1->CTLR2 |= 0x00100000u;
    TIM4->CTLR1 &= ~1u;
    TIM4->CNT = 0;
    TIM4->INTFR = 0;
    TIM4->CTLR1 |= 1u;
    {
        uint32_t guard = 2000u;
        while( ( TIM4->INTFR & 0x0010u ) == 0 && --guard != 0u ) { }
    }
    TIM4->CTLR1 &= ~1u;
    TIM4->INTFR = 0;
}

int api_adc_dual_scan_done( void )
{
    return ( DMA1->INTFR & 0x02u ) ? 1 : 0;
}

void api_adc_dual_scan_abort( void )
{
    DMA1_Channel1->CFGR &= ~1u;
    DMA1->INTFCR = 0x0Fu;
}

void api_adc_dual_debug( uint32_t out[ 12 ] )
{
    out[ 0 ] = DMA1_Channel1->CFGR;
    out[ 1 ] = DMA1_Channel1->CNTR;
    out[ 2 ] = DMA1->INTFR;
    out[ 3 ] = ADC1->STATR;
    out[ 4 ] = ADC1->CTLR2;
    out[ 5 ] = ADC1->RDATAR;
    out[ 6 ] = ADC2->CTLR2;
    out[ 7 ] = ADC1->RSQR1;
    out[ 8 ] = TIM4->CNT;
    out[ 9 ] = ( (uint32_t)ADC2->STATR << 16 ) | ( TIM4->CTLR1 & 0xFFFFu );
    out[ 10 ] = 0;
    out[ 11 ] = 0;
}
