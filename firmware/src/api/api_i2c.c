/* api_i2c.c - CH32V30x I2C master write (blocking + interrupt-driven async).
 *
 * Blocking api_i2c_write() follows the stock 0xb384 sequence (wait BTF after each byte)
 * and is used for one-time LED controller configuration at boot.
 *
 * api_i2c_write_async() drives the same byte sequence from the I2C2 event/error interrupts
 * using BTF interrupts only (no BUF/TXE interrupt): the main loop keeps running Hall scans
 * while the LED controller receives a 2/19-byte chunk, instead of blocking ~0.5 ms per
 * transaction. Only one async transfer is active at a time; the caller keeps the buffer
 * alive and polls busy/result.
 */
#include "api_i2c.h"
#include "ch32v30x_rcc.h"
#include "ch32v30x_gpio.h"
#include "ch32v30x_i2c.h"
#include "ch32v30x_misc.h"

/* Raw STAR1/STAR2 bits (see ch32v30x_i2c.h / reference manual). */
#define I2C_SR1_SB        0x0001u
#define I2C_SR1_ADDR      0x0002u
#define I2C_SR1_BTF       0x0004u
#define I2C_SR1_AF        0x0400u
#define I2C_SR1_ARLO      0x0200u
#define I2C_SR1_BERR      0x0100u
#define I2C_SR1_OVR       0x0800u
#define I2C_SR2_BUSY      0x0002u
#define I2C_IT_EVT_ERR    ( (uint16_t)( I2C_IT_EVT | I2C_IT_ERR ) )
#define I2C_ERR_FLAGS     ( I2C_SR1_AF | I2C_SR1_ARLO | I2C_SR1_BERR | I2C_SR1_OVR )

static I2C_TypeDef *s_i2c;

static volatile uint8_t s_async_busy;
static volatile int8_t  s_async_result;
static const uint8_t  *s_async_buf;
static uint16_t s_async_len;
static uint16_t s_async_idx;
static uint8_t  s_async_addr8;

static int i2c_wait( uint32_t event )
{
    uint32_t t = 5000u;
    while( I2C_CheckEvent( s_i2c, event ) == NoREADY )
    {
        if( --t == 0u ) return -1;
    }
    return 0;
}

static void async_finish( int result )
{
    if( !s_i2c ) return;
    s_i2c->CTLR2 &= (uint16_t)~I2C_IT_EVT_ERR;
    s_async_busy = 0;
    s_async_result = (int8_t)result;
}

void api_i2c_init( const api_i2c_cfg_t *cfg )
{
    GPIO_InitTypeDef gi;
    I2C_InitTypeDef ii;
    NVIC_InitTypeDef ni;

    if( !cfg || !cfg->inst ) return;
    s_i2c = cfg->inst;
    s_async_busy = 0;
    s_async_result = 0;

    RCC_APB2PeriphClockCmd( cfg->rcc_gpio, ENABLE );
    RCC_APB1PeriphClockCmd( cfg->rcc_i2c, ENABLE );

    gi.GPIO_Pin = (uint16_t)( cfg->scl_pin | cfg->sda_pin );
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    gi.GPIO_Mode = GPIO_Mode_AF_OD;
    GPIO_Init( cfg->gpio, &gi );

    I2C_DeInit( cfg->inst );
    ii.I2C_ClockSpeed = cfg->speed_hz;
    ii.I2C_Mode = I2C_Mode_I2C;
    /* Stock 0xb348 stores 0x40000000 (Mode=0, DutyCycle=0x4000 = 16:9 fast mode). */
    ii.I2C_DutyCycle = I2C_DutyCycle_16_9;
    ii.I2C_OwnAddress1 = (uint16_t)( (uint16_t)cfg->own_addr7 << 1 );
    ii.I2C_Ack = I2C_Ack_Enable;
    ii.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init( cfg->inst, &ii );
    I2C_Cmd( cfg->inst, ENABLE );
    I2C_AcknowledgeConfig( cfg->inst, ENABLE );

    /* Runtime LED frames use interrupt-driven master writes on I2C2 (see leds.c). */
    if( cfg->inst == I2C2 )
    {
        ni.NVIC_IRQChannel = I2C2_EV_IRQn;
        ni.NVIC_IRQChannelPreemptionPriority = 2;
        ni.NVIC_IRQChannelSubPriority = 0;
        ni.NVIC_IRQChannelCmd = ENABLE;
        NVIC_Init( &ni );
        ni.NVIC_IRQChannel = I2C2_ER_IRQn;
        ni.NVIC_IRQChannelPreemptionPriority = 2;
        ni.NVIC_IRQChannelSubPriority = 0;
        ni.NVIC_IRQChannelCmd = ENABLE;
        NVIC_Init( &ni );
    }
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
        /* Stock 0xb384 waits for BTF (MASTER_BYTE_TRANSMITTED) after every byte
         * before sending the next byte or STOP. */
        if( i2c_wait( I2C_EVENT_MASTER_BYTE_TRANSMITTED ) != 0 )
        {
            I2C_GenerateSTOP( s_i2c, ENABLE );
            return -1;
        }
    }
    I2C_GenerateSTOP( s_i2c, ENABLE );
    return 0;
}

int api_i2c_write_async( uint8_t addr7, const uint8_t *buf, uint16_t len )
{
    if( !s_i2c ) return -1;
    if( !buf || len == 0u ) return -1;
    if( s_async_busy ) return -2;
    if( s_i2c->STAR2 & I2C_SR2_BUSY ) return -2;

    s_i2c->CTLR2 &= (uint16_t)~I2C_IT_EVT_ERR;
    /* Clear leftover flags from the previous transfer / STOP. */
    (void)s_i2c->STAR1;
    (void)s_i2c->STAR2;
    (void)s_i2c->DATAR;
    if( s_i2c->STAR1 & I2C_SR1_AF ) s_i2c->STAR1 = (uint16_t)~I2C_SR1_AF;

    s_async_addr8 = (uint8_t)( ( addr7 << 1 ) & 0xFEu );
    s_async_buf = buf;
    s_async_len = len;
    s_async_idx = 0;
    s_async_result = 0;
    s_async_busy = 1;

    s_i2c->CTLR2 |= I2C_IT_EVT_ERR;
    s_i2c->CTLR1 |= 0x0100u;                      /* START */
    return 0;
}

int api_i2c_async_busy( void )
{
    return s_async_busy ? 1 : 0;
}

int api_i2c_async_result( void )
{
    return (int)s_async_result;
}

void api_i2c_async_abort( void )
{
    if( !s_i2c ) return;
    s_i2c->CTLR2 &= (uint16_t)~I2C_IT_EVT_ERR;
    if( s_async_busy )
    {
        s_i2c->CTLR1 |= 0x0200u;                  /* STOP */
        s_i2c->STAR1 = (uint16_t)~I2C_ERR_FLAGS;
        s_async_busy = 0;
        s_async_result = -1;
    }
}

/* I2C2 event interrupt: byte-by-byte master transmitter using BTF events only. */
void I2C2_EV_IRQHandler( void ) __attribute__( ( interrupt( "machine" ) ) );
void I2C2_EV_IRQHandler( void )
{
    uint16_t sr1;
    uint16_t sr2;
    if( !s_i2c || !s_async_busy ) return;
    sr1 = s_i2c->STAR1;
    sr2 = s_i2c->STAR2;
    (void)sr2;

    if( sr1 & I2C_ERR_FLAGS )
    {
        s_i2c->STAR1 = (uint16_t)~I2C_ERR_FLAGS;
        s_i2c->CTLR1 |= 0x0200u;                  /* STOP */
        async_finish( -1 );
        return;
    }
    if( sr1 & I2C_SR1_SB )
    {
        /* Reading STAR1 then writing DATAR clears SB and sends the address byte. */
        s_i2c->DATAR = s_async_addr8;
        return;
    }
    if( sr1 & I2C_SR1_ADDR )
    {
        /* STAR1/STAR2 reads above already cleared ADDR; kick the first data byte. */
        s_async_idx = 0;
        if( s_async_len > 0u )
        {
            s_i2c->DATAR = s_async_buf[ 0 ];
            s_async_idx = 1;
        }
        return;
    }
    if( sr1 & I2C_SR1_BTF )
    {
        if( s_async_idx < s_async_len )
        {
            /* Reading STAR1 then writing DATAR clears BTF and queues the next byte. */
            s_i2c->DATAR = s_async_buf[ s_async_idx++ ];
        }
        else
        {
            s_i2c->CTLR1 |= 0x0200u;              /* STOP after last byte */
            async_finish( 0 );
        }
    }
}

void I2C2_ER_IRQHandler( void ) __attribute__( ( interrupt( "machine" ) ) );
void I2C2_ER_IRQHandler( void )
{
    if( !s_i2c || !s_async_busy ) return;
    (void)s_i2c->STAR1;
    (void)s_i2c->STAR2;
    s_i2c->STAR1 = (uint16_t)~I2C_ERR_FLAGS;
    s_i2c->CTLR1 |= 0x0200u;                      /* STOP */
    async_finish( -1 );
}
