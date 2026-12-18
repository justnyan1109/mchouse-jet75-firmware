/* api_adc.h - dual ADC regular simultaneous one-shot scan engine (CH32V30x).
 *
 * Hardware topology: ADC1 + ADC2 in dual regular simultaneous mode, scan over
 * `ranks` pairs of channels, single conversion sequence per trigger.  Each trigger
 * makes `ranks` packed 32-bit words { ADC1 low16 | ADC2 high16 } in the destination
 * buffer via DMA1 Channel 1.  The trigger is a single software start (SWSTART with
 * EXTSEL=None), not a timer: there is no extra-trigger source that could shift the
 * ADC->DMA stream by one word during flash-save interrupt blackouts.
 *
 * With the software trigger the dual sequence delivers ranks in natural stock
 * keymap order; sensor.c maps that order to the established scan layout.
 */
#ifndef API_ADC_H
#define API_ADC_H

#include <stdint.h>

typedef struct
{
    uint8_t ranks;                 /* 1..8 ranked pairs */
    const uint8_t *ch_primary;     /* ADC1 channel numbers, ranks entries */
    const uint8_t *ch_secondary;   /* ADC2 channel numbers, ranks entries */
} api_adc_dual_cfg_t;

/* Enable clocks, configure DMA1_Channel1, ADC1/ADC2 and calibrate. */
void api_adc_dual_init( const api_adc_dual_cfg_t *cfg );

/* Arm DMA for `dst_words` (at least cfg->ranks 32-bit words, 4-byte aligned)
 * and fire one dual conversion sequence with a single software start. */
void api_adc_dual_scan_start( uint32_t *dst_words );

/* Non-zero when the last scan's DMA transfer-complete flag is set. */
int api_adc_dual_scan_done( void );

/* Stop DMA and clear channel 1 flags (call after done or on timeout). */
void api_adc_dual_scan_abort( void );

/* Raw register snapshot for protocol diagnostics. */
void api_adc_dual_debug( uint32_t out[ 12 ] );

#endif /* API_ADC_H */
