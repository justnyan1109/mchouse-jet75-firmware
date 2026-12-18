/* Hall sensor matrix acquisition (board topology in board.h).
 *
 * Hardware access is done through the API layer:
 *   api_gpio  analog inputs + bank-select outputs (PC0..PC2)
 *   api_adc   dual ADC regular simultaneous one-shot scanner (DMA, software trigger)
 *
 * This module keeps board topology, the rank-index permutation, the 4-sample moving
 * average filter and the bank sequencing state machine. 80 keys = 8 banks x 5 ranks
 * x 2 ADCs.  The software-triggered dual sequence delivers ranks in natural stock
 * keymap order; sensor_process() permutes ADC2/high-half samples to the established
 * scan layout (the same layout as the old TIM4-triggered firmware and cfgd profiles),
 * so all higher layers (keymap actions, per-key settings, combos, LED matrix) keep
 * their existing index semantics.
 */
#include "api/api.h"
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

static const api_adc_dual_cfg_t adc_cfg = {
    SENSOR_RANKS,
    adc1_channels,
    adc2_channels
};

static void sensor_start_bank( uint8_t b )
{
    api_gpio_write_masked( (GPIO_TypeDef *)BOARD_HALL_BANK_GPIO_BASE,
                           BOARD_HALL_BANK_MASK, (uint32_t)b );
    api_adc_dual_scan_start( &dma_buf[ b ][ 0 ] );
    cur_bank = b;
    cur_active = 1;
    wait_loops = 0;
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
            int idx = 2 * ( (int)b * SENSOR_RANKS + r ) + h;
            /* Software-triggered dual scan returns ranks in natural stock keymap order
             * (idx == keymap index).  Map to the established scan layout used by the key
             * engine/cfgd, where ADC2/high-half keys sit one rank later (+2). */
            int k = ( idx & 1 ) ? ( idx + 2 ) % SENSOR_KEYS : idx;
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

    /* analog inputs + bank-select/control outputs (same as the stock init) */
    api_gpio_config_ain( GPIOA, BOARD_HALL_AIN_GPIOA_MASK );
    api_gpio_config_ain( GPIOC, BOARD_HALL_AIN_GPIOC_MASK );
    api_gpio_config_ain( GPIOB, BOARD_HALL_AIN_GPIOB_MASK );
    api_gpio_config_out_pp( GPIOC, BOARD_GPIO_OUT_C_MASK, BOARD_GPIO_OUT_C_HIGH, 0 );
    api_gpio_config_out_pp( GPIOA, BOARD_GPIO_OUT_A_MASK & ~BOARD_GPIO_OUT_A_FAST,
                            BOARD_GPIO_OUT_A_HIGH, 0 );
    api_gpio_config_out_pp( GPIOA, BOARD_GPIO_OUT_A_FAST, BOARD_GPIO_OUT_A_HIGH, 1 );

    api_adc_dual_init( &adc_cfg );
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
    if( api_adc_dual_scan_done( ) )
    {
        uint8_t b = cur_bank;
        api_adc_dual_scan_abort( );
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
        api_adc_dual_scan_abort( );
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
    uint32_t hw[ 12 ];
    api_adc_dual_debug( hw );
    out[ 0 ] = sensor_scans;
    out[ 1 ] = sensor_errors;
    out[ 2 ] = hw[ 0 ];
    out[ 3 ] = hw[ 1 ];
    out[ 4 ] = hw[ 2 ];
    out[ 5 ] = hw[ 3 ];
    out[ 6 ] = hw[ 4 ];
    out[ 7 ] = hw[ 5 ];
    out[ 8 ] = hw[ 6 ];
    out[ 9 ] = hw[ 7 ];
    out[ 10 ] = hw[ 8 ];
    out[ 11 ] = hw[ 9 ];
}
