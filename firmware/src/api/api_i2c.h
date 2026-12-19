/* api_i2c.h - blocking I2C master write abstraction (CH32V30x).
 *
 * Single configured bus is enough for the keyboard (I2C2 -> two LED
 * controllers).  The config keeps clock gates and pins explicit so another
 * board can move the bus without touching driver code.
 */
#ifndef API_I2C_H
#define API_I2C_H

#include <stdint.h>
#include "ch32v30x.h"

typedef struct
{
    I2C_TypeDef *inst;          /* e.g. I2C2 */
    uint32_t rcc_i2c;           /* RCC_APB1Periph_I2C2 */
    uint32_t rcc_gpio;          /* RCC_APB2Periph_GPIOB */
    GPIO_TypeDef *gpio;         /* GPIOB */
    uint32_t scl_pin;           /* GPIO_Pin_10 */
    uint32_t sda_pin;           /* GPIO_Pin_11 */
    uint32_t speed_hz;          /* 400000 */
    uint8_t own_addr7;          /* 0x50 (7-bit) */
} api_i2c_cfg_t;

/* Enable clocks, configure pins AF open-drain and initialise the master. */
void api_i2c_init( const api_i2c_cfg_t *cfg );

/* Blocking master write to 7-bit address. Returns 0 on success, -1 on timeout/error. */
int api_i2c_write( uint8_t addr7, const uint8_t *buf, uint16_t len );

/* Interrupt-driven (non-blocking) master write for runtime LED frames. The buffer must
 * stay valid until the transfer finishes. Returns 0 started, -1 invalid/error, -2 busy
 * (another async transfer active or bus still busy after STOP: retry later). Completion is
 * polled with api_i2c_async_busy()/api_i2c_async_result(). Only one transfer at a time. */
int  api_i2c_write_async( uint8_t addr7, const uint8_t *buf, uint16_t len );
int  api_i2c_async_busy( void );
int  api_i2c_async_result( void );            /* 0 ok, -1 NACK/bus error (valid when !busy) */
void api_i2c_async_abort( void );             /* STOP + disable IRQ, marks result -1 */

#endif /* API_I2C_H */
