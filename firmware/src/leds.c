/* Per-key RGB LED output for Jet75-II: two I2C LED controllers on I2C2 (PB10/PB11).
 * Port of the stock V1.16 LED transport:
 *   - init sequence: stock 0xadea (same blob sent to both chips, 0x6C and 0x63);
 *   - on-mask: stock 0xb092/0xb258 (bit-packed 82 LEDs x 3 channels, first 24 bytes);
 *   - frame: stock 0xaf52/0xacd2/0xb1d2 (2 banks x 0x148 bytes, byte per RGB channel,
 *     sent in 18-byte chunks with commands C5FF / 00FE / 1FFE / 00FD).
 * The frame transfer is split into small steps (one chunk per leds_service call) so the
 * Hall sensor polling in the main loop is not blocked for the whole ~13 ms bank transfer. */
#include "api/api.h"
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

/* chunked frame transfer state: one non-blocking I2C transaction at a time */
#define TX_IDLE     0u
#define TX_BP_A     1u                  /* bank prefix write16 C5FF */
#define TX_BP_B     2u                  /* bank prefix write16 00FE */
#define TX_P_A      3u                  /* chunk prefix write16 C5FF */
#define TX_P_B      4u                  /* chunk prefix write16 00FE / 01FE */
#define TX_DATA     5u                  /* 19-byte chunk packet */
#define TX_FIN      6u                  /* bank commit write16 00FD */
static uint8_t tx_active;               /* bank frame in progress */
static uint8_t tx_busy;                 /* async I2C transaction outstanding */
static uint8_t tx_bank;
static uint8_t tx_chunk;
static uint8_t tx_state;
static uint8_t tx_word[ 2 ];
static uint8_t tx_pkt[ 19 ];

static uint8_t bank_addr( uint8_t bank )
{
    return bank ? LED_ADDR_B : LED_ADDR_A;
}

/* Count I2C transport failures locally; the bus itself lives in api_i2c. */
static int led_i2c_write( uint8_t addr7, const uint8_t *buf, uint16_t len )
{
    if( api_i2c_write( addr7, buf, len ) != 0 )
    {
        i2c_errors++;
        return -1;
    }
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
    const api_i2c_cfg_t cfg = {
        I2C2, RCC_APB1Periph_I2C2, RCC_APB2Periph_GPIOB, GPIOB,
        GPIO_Pin_10, GPIO_Pin_11, 400000u, 0x50u
    };
    api_i2c_init( &cfg );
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
    tx_busy = 0;
    tx_state = TX_IDLE;
    tx_chunk = 0;
    mask_set_all_on( );
    send_mask( 0 );
    send_mask( 1 );
}

void leds_off( void )
{
    int i;
    api_i2c_async_abort( );
    for( i = 0; i < (int)sizeof( led_frame ); i++ ) ( (uint8_t *)led_frame )[ i ] = 0;
    frame_dirty[ 0 ] = frame_dirty[ 1 ] = 1;
    tx_active = 0;                      /* abandon any partially sent frame; service sends black */
    tx_busy = 0;
    tx_state = TX_IDLE;
    tx_chunk = 0;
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
    return tx_active || tx_busy || frame_dirty[ 0 ] || frame_dirty[ 1 ];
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

/* Fill tx_word for a little-endian 16-bit controller command. */
static void set_word( uint16_t v )
{
    tx_word[ 0 ] = (uint8_t)( v & 0xFFu );
    tx_word[ 1 ] = (uint8_t)( v >> 8 );
}

/* Call from main loop. Drives the stock LED frame protocol (bank prefix C5FF/00FE, 18
 * chunks of C5FF + 00FE/01FE + 18 data bytes, final 00FD) as a sequence of non-blocking
 * interrupt-driven I2C writes, alternating dirty banks. Hall scans continue while the
 * LED controllers receive each 2/19-byte transaction. */
void leds_service( void )
{
    static uint8_t prefer;
    uint8_t addr7;
    int rc;

    if( !tx_active )
    {
        uint8_t b;
        if( !frame_dirty[ prefer ] && !frame_dirty[ prefer ^ 1u ] )
        {
            return;
        }
        b = frame_dirty[ prefer ] ? prefer : (uint8_t)( prefer ^ 1u );
        prefer ^= 1u;
        tx_bank = b;
        tx_chunk = 0;
        tx_state = TX_BP_A;
        tx_active = 1;
        tx_busy = 0;
    }

    if( tx_busy )
    {
        if( api_i2c_async_busy( ) ) return;
        tx_busy = 0;
        if( api_i2c_async_result( ) != 0 )
        {
            i2c_errors++;
            tx_active = 0;              /* restart this bank from the beginning next call */
            tx_state = TX_IDLE;
            return;
        }
        switch( tx_state )
        {
            case TX_BP_A: tx_state = TX_BP_B; break;
            case TX_BP_B: tx_state = TX_P_A; tx_chunk = 0; break;
            case TX_P_A:  tx_state = TX_P_B; break;
            case TX_P_B:  tx_state = TX_DATA; break;
            case TX_DATA:
                tx_chunk++;
                tx_state = ( tx_chunk >= LED_CHUNKS ) ? TX_FIN : TX_P_A;
                break;
            case TX_FIN:
                frame_dirty[ tx_bank ] = 0;
                frames_sent++;
                tx_active = 0;
                tx_state = TX_IDLE;
                return;
            default:
                tx_active = 0;
                tx_state = TX_IDLE;
                return;
        }
    }

    addr7 = bank_addr( tx_bank );
    switch( tx_state )
    {
        case TX_BP_A:
        case TX_P_A:
            set_word( 0xC5FFu );
            rc = api_i2c_write_async( addr7, tx_word, 2u );
            break;
        case TX_BP_B:
            set_word( 0x00FEu );
            rc = api_i2c_write_async( addr7, tx_word, 2u );
            break;
        case TX_P_B:
            set_word( tx_chunk < 14u ? 0x00FEu : 0x01FEu );
            rc = api_i2c_write_async( addr7, tx_word, 2u );
            break;
        case TX_DATA:
        {
            uint8_t k;
            uint16_t src_off;
            int i;
            if( tx_chunk < 14u )
            {
                k = tx_chunk;
                src_off = (uint16_t)( k * LED_CHUNK );
            }
            else
            {
                k = (uint8_t)( tx_chunk - 14u );
                src_off = (uint16_t)( 0x100u + (uint16_t)( k * LED_CHUNK ) );
            }
            tx_pkt[ 0 ] = (uint8_t)src_off;
            for( i = 0; i < (int)LED_CHUNK; i++ )
            {
                tx_pkt[ 1 + i ] = led_frame[ tx_bank ][ src_off + i ];
            }
            rc = api_i2c_write_async( addr7, tx_pkt, (uint16_t)sizeof( tx_pkt ) );
            break;
        }
        case TX_FIN:
            set_word( 0x00FDu );
            rc = api_i2c_write_async( addr7, tx_word, 2u );
            break;
        default:
            tx_active = 0;
            tx_state = TX_IDLE;
            return;
    }
    if( rc == 0 )
    {
        tx_busy = 1;
    }
    else if( rc == -2 )
    {
        /* bus still busy after the previous STOP: retry this transaction next call */
    }
    else
    {
        i2c_errors++;
        tx_active = 0;
        tx_state = TX_IDLE;
    }
}
