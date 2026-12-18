/* api_time.h - 1 ms system tick, uptime and blocking delays (TIM2 + debug cycle counter). */
#ifndef API_TIME_H
#define API_TIME_H

#include <stdint.h>

/* Configure TIM2 as a 1 ms periodic tick (96 MHz / 96 / 1000). */
void api_time_init( void );

/* Milliseconds since api_time_init(), wraps every ~49.7 days. */
uint32_t api_time_ms( void );

/* Blocking delays (use the WCH cycle counter via debug.c). */
void api_time_delay_us( uint32_t us );
void api_time_delay_ms( uint32_t ms );

#endif /* API_TIME_H */
