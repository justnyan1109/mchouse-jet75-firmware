/* api_time.c - TIM2 1 ms tick and delay wrappers. */
#include "api_time.h"
#include "ch32v30x.h"
#include "ch32v30x_tim.h"
#include "ch32v30x_misc.h"
#include "debug.h"

static volatile uint32_t g_tick_ms;

void api_time_init( void )
{
    TIM_TimeBaseInitTypeDef tb;
    NVIC_InitTypeDef ni;

    RCC_APB1PeriphClockCmd( RCC_APB1Periph_TIM2, ENABLE );
    tb.TIM_Prescaler = 95;                 /* 96 MHz / 96 = 1 MHz */
    tb.TIM_CounterMode = TIM_CounterMode_Up;
    tb.TIM_Period = 999;                   /* 1 kHz update */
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

/* TIM2 update interrupt: increments the millisecond uptime counter. */
void TIM2_IRQHandler( void ) __attribute__( ( interrupt( "machine" ) ) );
void TIM2_IRQHandler( void )
{
    if( TIM_GetITStatus( TIM2, TIM_IT_Update ) != RESET )
    {
        TIM_ClearITPendingBit( TIM2, TIM_IT_Update );
        g_tick_ms++;
    }
}

uint32_t api_time_ms( void )
{
    return g_tick_ms;
}

void api_time_delay_us( uint32_t us )
{
    Delay_Us( us );
}

void api_time_delay_ms( uint32_t ms )
{
    Delay_Ms( ms );
}
