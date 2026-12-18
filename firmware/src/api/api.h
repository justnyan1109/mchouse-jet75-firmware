/* api.h - hardware abstraction layer for the Jet75-II custom firmware.
 *
 * Layer map:
 *   api_system  core clock, reset, IWDG watchdog
 *   api_time    1 ms timestamp + delays
 *   api_gpio    pin configuration and masked port access
 *   api_adc     dual ADC regular-simultaneous one-shot scanner (DMA + TIM4 CC4)
 *   api_i2c     blocking I2C master write
 *   api_flash   internal flash page erase/program/write
 *   api_usb     USBHS composite device bring-up + enumeration state + CDC ACM transport
 *
 * Higher-level modules (features/services) build on these primitives:
 *   board.h (topology/profile) -> sensor (Hall matrix) -> keys (key engine/HID)
 *   settings (flash blob) -> keys/lighting; leds (I2C controllers) -> lighting
 *   hid (EP transport) -> proto (vendor protocol) -> cfgd JSON API
 */
#ifndef API_H
#define API_H

#define API_HAL_VERSION 1

#include "api_irq.h"
#include "api_system.h"
#include "api_time.h"
#include "api_gpio.h"
#include "api_adc.h"
#include "api_i2c.h"
#include "api_flash.h"
#include "api_usb.h"

#endif /* API_H */
