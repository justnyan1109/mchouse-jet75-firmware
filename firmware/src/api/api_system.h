/* api_system.h - core clock, reset and watchdog abstraction (CH32V30x / QingKe V4).
 *
 * This module is the only place that should touch the machine reset register,
 * IWDG and core clock setup.  Board-independent: timing values are passed by
 * the caller (normally from boards/<board>/board.h).
 */
#ifndef API_SYSTEM_H
#define API_SYSTEM_H

#include <stdint.h>
#include <stddef.h>

/* Initialise core clock cache and the cycle/delay counter. Call first in main(). */
void api_system_init( void );

/* Enable independent watchdog. prescaler = IWDG_Prescaler_* value,
 * reload = 12-bit reload value (LSI 40 kHz). */
void api_system_watchdog_init( uint8_t prescaler, uint16_t reload );
void api_system_watchdog_feed( void );

/* Software system reset (PFIC reset request on WCH QingKe). Does not return. */
void api_system_reset( void ) __attribute__( ( noreturn ) );

/* Enter sleep until the next interrupt (weak hint for future low-power modes). */
void api_system_wfi( void );

#endif /* API_SYSTEM_H */
