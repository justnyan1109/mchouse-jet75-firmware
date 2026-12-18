/* api_gpio.c - CH32V30x GPIO helper implementation. */
#include "api_gpio.h"
#include "ch32v30x_gpio.h"
#include "ch32v30x_rcc.h"

/* Enable the APB2 clock gate for a GPIO port before touching its registers.
 * Without this, GPIO configuration writes are silently ignored: during the HAL
 * refactor the explicit RCC_APB2Periph_GPIOA|GPIOB|GPIOC enable was lost, so
 * PA11/PA12 (board control outputs, high) stayed floating inputs and the LED
 * controllers never powered up even though I2C frames were ACKed. */
static void gpio_clock_enable( GPIO_TypeDef *port )
{
    uint32_t periph = 0;
    if( port == GPIOA ) periph = RCC_APB2Periph_GPIOA;
    else if( port == GPIOB ) periph = RCC_APB2Periph_GPIOB;
    else if( port == GPIOC ) periph = RCC_APB2Periph_GPIOC;
    else if( port == GPIOD ) periph = RCC_APB2Periph_GPIOD;
#ifdef GPIOE
    else if( port == GPIOE ) periph = RCC_APB2Periph_GPIOE;
#endif
    if( periph != 0u )
    {
        RCC_APB2PeriphClockCmd( periph, ENABLE );
        (void)RCC->APB2PCENR;           /* read-back settles the clock gate */
    }
}

void api_gpio_config_ain( GPIO_TypeDef *port, uint32_t pins )
{
    GPIO_InitTypeDef gi;
    if( pins == 0u ) return;
    gpio_clock_enable( port );
    gi.GPIO_Pin = (uint16_t)pins;
    gi.GPIO_Speed = GPIO_Speed_2MHz;
    gi.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init( port, &gi );
}

void api_gpio_config_out_pp( GPIO_TypeDef *port, uint32_t pins, uint32_t initial_high, int fast )
{
    GPIO_InitTypeDef gi;
    if( pins == 0u ) return;
    gpio_clock_enable( port );
    gi.GPIO_Pin = (uint16_t)pins;
    gi.GPIO_Speed = fast ? GPIO_Speed_50MHz : GPIO_Speed_2MHz;
    gi.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init( port, &gi );
    if( initial_high & pins ) GPIO_SetBits( port, (uint16_t)( initial_high & pins ) );
    if( ( ~initial_high ) & pins ) GPIO_ResetBits( port, (uint16_t)( ( ~initial_high ) & pins ) );
}

void api_gpio_config_af_od( GPIO_TypeDef *port, uint32_t pins, int fast )
{
    GPIO_InitTypeDef gi;
    if( pins == 0u ) return;
    gpio_clock_enable( port );
    gi.GPIO_Pin = (uint16_t)pins;
    gi.GPIO_Speed = fast ? GPIO_Speed_50MHz : GPIO_Speed_2MHz;
    gi.GPIO_Mode = GPIO_Mode_AF_OD;
    GPIO_Init( port, &gi );
}

void api_gpio_write_masked( GPIO_TypeDef *port, uint32_t mask, uint32_t value )
{
    uint32_t odr = port->OUTDR;
    odr = ( odr & ~mask ) | ( value & mask );
    port->OUTDR = odr;
}

uint32_t api_gpio_read( GPIO_TypeDef *port, uint32_t mask )
{
    return ( (uint32_t)port->INDR ) & mask;
}
