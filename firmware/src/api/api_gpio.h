/* api_gpio.h - small GPIO helper layer over WCH StdPeriph (CH32V30x).
 *
 * Keeps pin setup readable in drivers: analog input, push-pull output with
 * initial level, alternate-function open-drain, masked port write.
 */
#ifndef API_GPIO_H
#define API_GPIO_H

#include <stdint.h>
#include "ch32v30x.h"

/* Configure pins as analog input (ADC / low-power). */
void api_gpio_config_ain( GPIO_TypeDef *port, uint32_t pins );

/* Configure pins as push-pull output. initial_high = pins driven high at init.
 * fast = 0 -> 2 MHz, fast != 0 -> 50 MHz. */
void api_gpio_config_out_pp( GPIO_TypeDef *port, uint32_t pins, uint32_t initial_high, int fast );

/* Configure pins as alternate-function open-drain (I2C etc). fast = 0 -> 2 MHz, else 50 MHz. */
void api_gpio_config_af_od( GPIO_TypeDef *port, uint32_t pins, int fast );

/* Atomically replace masked bits in a port output register (read-modify-write). */
void api_gpio_write_masked( GPIO_TypeDef *port, uint32_t mask, uint32_t value );

/* Read input levels masked to pins. */
uint32_t api_gpio_read( GPIO_TypeDef *port, uint32_t mask );

#endif /* API_GPIO_H */
