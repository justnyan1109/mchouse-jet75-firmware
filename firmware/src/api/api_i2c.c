/* api_i2c.c - CH32V30x I2C master write (polling, same sequence as stock 0xb384). */
#include "api_i2c.h"
#include "ch32v30x_rcc.h"
#include "ch32v30x_gpio.h"
#include "ch32v30x_i2c.h"

static I2C_TypeDef *s_i2c;

static int i2c_wait( uint32_t event )
{
    uint32_t t = 5000u;
    while( I2C_CheckEvent( s_i2c, event ) == NoREADY )
    {
        if( --t == 0u ) return -1;
    }
    return 0;
}

void api_i2c_init( const api_i2c_cfg_t *cfg )
{
    GPIO_InitTypeDef gi;
    I2C_InitTypeDef ii;

    if( !cfg || !cfg->inst ) return;
    s_i2c = cfg->inst;

    RCC_APB2PeriphClockCmd( cfg->rcc_gpio, ENABLE );
    RCC_APB1PeriphClockCmd( cfg->rcc_i2c, ENABLE );

    gi.GPIO_Pin = (uint16_t)( cfg->scl_pin | cfg->sda_pin );
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    gi.GPIO_Mode = GPIO_Mode_AF_OD;
    GPIO_Init( cfg->gpio, &gi );

    I2C_DeInit( cfg->inst );
    ii.I2C_ClockSpeed = cfg->speed_hz;
    ii.I2C_Mode = I2C_Mode_I2C;
    ii.I2C_DutyCycle = I2C_DutyCycle_2;
    ii.I2C_OwnAddress1 = (uint16_t)( (uint16_t)cfg->own_addr7 << 1 );
    ii.I2C_Ack = I2C_Ack_Enable;
    ii.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init( cfg->inst, &ii );
    I2C_Cmd( cfg->inst, ENABLE );
    I2C_AcknowledgeConfig( cfg->inst, ENABLE );
}

int api_i2c_write( uint8_t addr7, const uint8_t *buf, uint16_t len )
{
    uint32_t t = 5000u;
    uint16_t i;
    uint8_t addr8 = (uint8_t)( ( addr7 << 1 ) & 0xFEu );

    if( !s_i2c ) return -1;
    while( I2C_GetFlagStatus( s_i2c, I2C_FLAG_BUSY ) != RESET )
    {
        if( --t == 0u ) return -1;
    }
    I2C_GenerateSTART( s_i2c, ENABLE );
    if( i2c_wait( I2C_EVENT_MASTER_MODE_SELECT ) != 0 )
    {
        I2C_GenerateSTOP( s_i2c, ENABLE );
        return -1;
    }
    I2C_Send7bitAddress( s_i2c, addr8, I2C_Direction_Transmitter );
    if( i2c_wait( I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED ) != 0 )
    {
        I2C_GenerateSTOP( s_i2c, ENABLE );
        return -1;
    }
    for( i = 0; i < len; i++ )
    {
        I2C_SendData( s_i2c, buf[ i ] );
        /* Stock 0xb384 waits for BTF (MASTER_BYTE_TRANSMITTED), not just TXE:
         * waiting only for TXE leaves the last byte in flight when STOP is
         * generated, so the tail of every transfer (mask values, frame data)
         * was being truncated/aborted by the LED controllers. */
        if( i2c_wait( I2C_EVENT_MASTER_BYTE_TRANSMITTED ) != 0 )
        {
            I2C_GenerateSTOP( s_i2c, ENABLE );
            return -1;
        }
    }
    I2C_GenerateSTOP( s_i2c, ENABLE );
    return 0;
}
