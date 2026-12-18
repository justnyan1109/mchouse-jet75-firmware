/* api_gpio.c - CH32V30x GPIO helper implementation. */
#include "api_gpio.h"
#include "ch32v30x_gpio.h"

void api_gpio_config_ain( GPIO_TypeDef *port, uint32_t pins )
{
    GPIO_InitTypeDef gi;
    if( pins == 0u ) return;
    gi.GPIO_Pin = (uint16_t)pins;
    gi.GPIO_Speed = GPIO_Speed_2MHz;
    gi.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init( port, &gi );
}

void api_gpio_config_out_pp( GPIO_TypeDef *port, uint32_t pins, uint32_t initial_high, int fast )
{
    GPIO_InitTypeDef gi;
    if( pins == 0u ) return;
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
