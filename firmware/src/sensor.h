/* Hall sensor matrix: ADC1+ADC2 dual regular simultaneous scan over 8 banks x 5 ranks. */
#ifndef _SENSOR_H_
#define _SENSOR_H_

#include <stdint.h>
#include "board.h"

#define SENSOR_KEYS   BOARD_HALL_KEYS
#define SENSOR_BANKS  BOARD_HALL_BANKS
#define SENSOR_RANKS  BOARD_HALL_RANKS

/* latest filtered (4-sample average) and raw ADC values per key index (0..79) */
extern volatile uint16_t sensor_val[ SENSOR_KEYS ];
extern volatile uint16_t sensor_raw[ SENSOR_KEYS ];
extern volatile uint32_t sensor_scans;    /* completed full bank cycles */
extern volatile uint32_t sensor_errors;   /* conversion timeouts */

void sensor_init( void );
void sensor_task( void );                  /* poll DMA result / start next bank */
int  sensor_ready( void );                 /* >0 once at least one full scan completed */
void sensor_debug( uint32_t out[ 12 ] );   /* debug register snapshot */

#endif /* _SENSOR_H_ */
