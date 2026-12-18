/* Per-key RGB LED output for Jet75-II: two I2C LED controllers on I2C2 (PB10/PB11).
 * Port of the stock V1.16 LED transport:
 *   - init sequence: stock 0xadea (same blob sent to both chips, 0x6C and 0x63);
 *   - on-mask: stock 0xb092/0xb258 (bit-packed 82 LEDs x 3 channels, first 24 bytes);
 *   - frame: stock 0xaf52/0xacd2/0xb1d2 (2 banks x 0x148 bytes, byte per RGB channel,
 *     sent in 18-byte chunks with commands C5FF / 00FE / 1FFE / 00FD).
 * The frame transfer is split into small steps (one chunk per leds_service call) so the
 * Hall sensor polling in the main loop is not blocked for the whole ~13 ms bank transfer. */
#include "ch32v30x.h"
#include "ch32v30x_gpio.h"
#include "ch32v30x_rcc.h"
#include "ch32v30x_i2c.h"
#include "leds.h"

#include "leds_map.inc"                 /* led_init_blob[180], led_map[82] (board-specific) */

#define LED_ADDR_A        0x6Cu         /* 7-bit addresses on I2C2 */
#define LED_ADDR_B        0x63u
#define LED_BANKS         2
#define LED_STRIDE        0x200u        /* per-bank channel buffer size (stock layout) */
#define LED_BYTES_SENT    0x148u        /* channel indices 0x000..0x147 are used */
#define LED_CHUNK         18u
#define LED_CHUNKS        18u           /* 14 chunks (0x00..0xFB) + 4 chunks (0x100..0x147) */

static uint8_t led_frame[ LED_BANKS ][ LED_STRIDE ];
static uint8_t led_mask[ LED_BANKS ][ 24 ];
static uint8_t frame_dirty[ LED_BANKS ];
static uint8_t mask_dirty[ LED_BANKS ];
static uint32_t i2c_errors;
static uint32_t frames_sent;

/* chunked frame transfer state */
static uint8_t tx_active;               /* 0 = idle, 1 = sending a bank */
static uint8_t tx_bank;
static uint8_t tx_chunk;

static uint8_t bank_addr( uint8_t bank )
{
    return bank ? LED_ADDR_B : LED_ADDR_A;
}

/* ---- I2C2 master write (polling, same sequence as stock 0xb384) ---- */
static int i2c_wait( uint32_t event )
{
    uint32_t t = 5000u;
    while( I2C_CheckEvent( I2C2, event ) == NoREADY )
    {
        if( --t == 0u )
        {
            return -1;
        }
    }
    return 0;
}

static int led_i2c_write( uint8_t addr7, const uint8_t *buf, uint16_t len )
{
    uint32_t t = 5000u;
    uint16_t i;
    uint8_t addr8 = (uint8_t)( ( addr7 << 1 ) & 0xFEu );

    while( I2C_GetFlagStatus( I2C2, I2C_FLAG_BUSY ) != RESET )
    {
        if( --t == 0u )
        {
            i2c_errors++;
            return -1;
        }
    }
    I2C_GenerateSTART( I2C2, ENABLE );
    if( i2c_wait( I2C_EVENT_MASTER_MODE_SELECT ) != 0 )
    {
        I2C_GenerateSTOP( I2C2, ENABLE );
        i2c_errors++;
        return -1;
    }
    I2C_Send7bitAddress( I2C2, addr8, I2C_Direction_Transmitter );
    if( i2c_wait( I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED ) != 0 )
    {
        I2C_GenerateSTOP( I2C2, ENABLE );
        i2c_errors++;
        return -1;
    }
    for( i = 0; i < len; i++ )
    {
        I2C_SendData( I2C2, buf[ i ] );
        if( i2c_wait( I2C_EVENT_MASTER_BYTE_TRANSMITTING ) != 0 )
        {
            I2C_GenerateSTOP( I2C2, ENABLE );
            i2c_errors++;
            return -1;
        }
    }
    I2C_GenerateSTOP( I2C2, ENABLE );
    return 0;
}

static int led_write16( uint8_t addr7, uint16_t v )
{
    uint8_t b[ 2 ];
    b[ 0 ] = (uint8_t)( v & 0xFFu );
    b[ 1 ] = (uint8_t)( v >> 8 );
    return led_i2c_write( addr7, b, 2u );
}

static void i2c2_init( void )
{
    GPIO_InitTypeDef gi;
    I2C_InitTypeDef ii;

    RCC_APB2PeriphClockCmd( RCC_APB2Periph_GPIOB, ENABLE );
    RCC_APB1PeriphClockCmd( RCC_APB1Periph_I2C2, ENABLE );

    /* PB10 = SCL, PB11 = SDA, alternate function open-drain (same as stock) */
    gi.GPIO_Pin = GPIO_Pin_10 | GPIO_Pin_11;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    gi.GPIO_Mode = GPIO_Mode_AF_OD;
    GPIO_Init( GPIOB, &gi );

    I2C_DeInit( I2C2 );
    ii.I2C_ClockSpeed = 400000;
    ii.I2C_Mode = I2C_Mode_I2C;
    ii.I2C_DutyCycle = I2C_DutyCycle_2;
    ii.I2C_OwnAddress1 = 0xA0;
    ii.I2C_Ack = I2C_Ack_Enable;
    ii.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init( I2C2, &ii );
    I2C_Cmd( I2C2, ENABLE );
    I2C_AcknowledgeConfig( I2C2, ENABLE );
}

/* Stock 0xadea: controller configuration sequence (180 bytes as 16-bit writes,
 * then 60 bytes, then commands/pairs and 0xFD). */
static void led_send_config( uint8_t addr7 )
{
    uint8_t b[ 2 ];
    int i;

    led_write16( addr7, 0xC5FFu );
    led_write16( addr7, 0x00FEu );
    for( i = 0; i < (int)sizeof( led_init_blob ); i++ )
    {
        b[ 0 ] = led_init_blob[ i ];
        b[ 1 ] = 0;
        led_i2c_write( addr7, b, 2u );
    }
    led_write16( addr7, 0xC5FFu );
    led_write16( addr7, 0x01FEu );
    for( i = 0; i < 0x3C; i++ )
    {
        b[ 0 ] = led_init_blob[ i ];
        b[ 1 ] = 0;
        led_i2c_write( addr7, b, 2u );
    }
    led_write16( addr7, 0x0360u );
    led_write16( addr7, 0x9061u );
    led_write16( addr7, 0x7762u );
    led_write16( addr7, 0x2263u );
    for( i = 0x49; i <= 0x5A; i++ )
    {
        b[ 0 ] = (uint8_t)i;
        b[ 1 ] = 0x90u;
        led_i2c_write( addr7, b, 2u );
    }
    led_write16( addr7, 0x00FDu );
}

/* Set all R/G/B bits for the on-mask (stock 0xb092 with r=g=b=1 for every LED). */
static void mask_set_all_on( void )
{
    int i, c;
    for( i = 0; i < 82; i++ )
    {
        const led_map_t *m = &led_map[ i ];
        uint16_t ch[ 3 ];
        ch[ 0 ] = m->r;
        ch[ 1 ] = m->g;
        ch[ 2 ] = m->b;
        for( c = 0; c < 3; c++ )
        {
            uint16_t p = ch[ c ];
            uint16_t byte_idx = p >> 3;
            if( byte_idx < sizeof( led_mask[ 0 ] ) )
            {
                led_mask[ m->bank ][ byte_idx ] |= (uint8_t)( 1u << ( p & 7u ) );
            }
        }
    }
    mask_dirty[ 0 ] = 1;
    mask_dirty[ 1 ] = 1;
}

/* Stock 0xb258: send the 24-byte on-mask registers (0..23) for one bank. */
static void send_mask( uint8_t bank )
{
    uint8_t b[ 2 ];
    uint8_t r;
    if( !mask_dirty[ bank ] )
    {
        return;
    }
    led_write16( bank_addr( bank ), 0xC5FFu );
    led_write16( bank_addr( bank ), 0x01FEu );
    for( r = 0; r < 24u; r++ )
    {
        b[ 0 ] = r;
        b[ 1 ] = led_mask[ bank ][ r ];
        led_i2c_write( bank_addr( bank ), b, 2u );
    }
    mask_dirty[ bank ] = 0;
}

void leds_init( void )
{
    i2c2_init( );
    led_send_config( LED_ADDR_A );
    led_send_config( LED_ADDR_B );

    /* zero frame buffers and mark both banks dirty via mask */
    {
        int i;
        for( i = 0; i < (int)sizeof( led_frame ); i++ ) ( (uint8_t *)led_frame )[ i ] = 0;
        for( i = 0; i < (int)sizeof( led_mask ); i++ ) ( (uint8_t *)led_mask )[ i ] = 0;
    }
    frame_dirty[ 0 ] = frame_dirty[ 1 ] = 0;
    mask_dirty[ 0 ] = mask_dirty[ 1 ] = 0;
    tx_active = 0;
    tx_chunk = 0;
    mask_set_all_on( );
    send_mask( 0 );
    send_mask( 1 );
}

void leds_set( uint8_t index, uint8_t r, uint8_t g, uint8_t b )
{
    const led_map_t *m;
    uint8_t *base;
    if( index >= 82u )
    {
        return;
    }
    m = &led_map[ index ];
    base = led_frame[ m->bank ];
    base[ m->r ] = r;
    base[ m->g ] = g;
    base[ m->b ] = b;
    frame_dirty[ m->bank ] = 1;
}

void leds_set_all( uint8_t r, uint8_t g, uint8_t b )
{
    int i;
    for( i = 0; i < 80; i++ )
    {
        leds_set( (uint8_t)i, r, g, b );
    }
}

int leds_busy( void )
{
    return tx_active || frame_dirty[ 0 ] || frame_dirty[ 1 ];
}

uint8_t leds_x( uint8_t matrix )
{
    return matrix < 82u ? led_x[ matrix ] : 0u;
}

uint8_t leds_y( uint8_t matrix )
{
    return matrix < 82u ? led_y[ matrix ] : 0u;
}

uint32_t leds_error_count( void )
{
    return i2c_errors;
}

uint32_t leds_frames_sent( void )
{
    return frames_sent;
}

/* Send one chunk (prefix 0xC5FF + command + 18-byte packet) for the active bank. */
static int send_chunk( uint8_t bank, uint8_t chunk )
{
    uint8_t addr7 = bank_addr( bank );
    uint8_t pkt[ 19 ];
    uint8_t k;
    uint16_t src_off;

    if( chunk < 14u )
    {
        k = chunk;
        src_off = (uint16_t)( k * LED_CHUNK );
        if( led_write16( addr7, 0xC5FFu ) != 0 ) return -1;
        if( led_write16( addr7, 0x00FEu ) != 0 ) return -1;
        pkt[ 0 ] = (uint8_t)src_off;
    }
    else
    {
        k = (uint8_t)( chunk - 14u );
        src_off = (uint16_t)( 0x100u + (uint16_t)( k * LED_CHUNK ) );
        if( led_write16( addr7, 0xC5FFu ) != 0 ) return -1;
        if( led_write16( addr7, 0x01FEu ) != 0 ) return -1;
        pkt[ 0 ] = (uint8_t)( k * LED_CHUNK );
    }
    {
        int i;
        for( i = 0; i < (int)LED_CHUNK; i++ )
        {
            pkt[ 1 + i ] = led_frame[ bank ][ src_off + i ];
        }
    }
    return led_i2c_write( addr7, pkt, (uint16_t)sizeof( pkt ) );
}

/* Call from main loop. Sends at most one chunk (~0.7 ms) per call; alternates banks. */
void leds_service( void )
{
    if( !tx_active )
    {
        /* pick a dirty bank (prefer the one that has waited longer = alternate) */
        static uint8_t prefer;
        uint8_t b;
        if( !frame_dirty[ prefer ] && !frame_dirty[ prefer ^ 1u ] )
        {
            return;
        }
        b = frame_dirty[ prefer ] ? prefer : (uint8_t)( prefer ^ 1u );
        prefer ^= 1u;
        tx_bank = b;
        tx_chunk = 0;
        tx_active = 1;
    }

    if( send_chunk( tx_bank, tx_chunk ) == 0 )
    {
        tx_chunk++;
    }
    if( tx_chunk >= LED_CHUNKS )
    {
        if( led_write16( bank_addr( tx_bank ), 0x00FDu ) == 0 )
        {
            frame_dirty[ tx_bank ] = 0;
            frames_sent++;
        }
        tx_active = 0;
    }
}
