/* cdc.h - supplemental USB CDC ACM host channel (framed binary protocol).
 *
 * The CDC virtual COM port is independent of the HID config protocol and is intended for
 * continuous debug/telemetry streaming and PC-offloaded features (e.g. host-generated RGB
 * frames). Frames: A5 5A | type | len u16 LE | payload[len] | crc16 CCITT-FALSE (LE over
 * type, len and payload). Host request types have bit7 = 0, responses use type | 0x80,
 * unsolicited depth telemetry uses 0xB0 (see tools/cdc_cli.py and docs/PROTOCOL.md).
 */
#ifndef _CDC_H_
#define _CDC_H_

#include <stdint.h>

void cdc_init( void );
void cdc_tick( uint32_t now_ms );       /* call every main-loop iteration */
/* Queue one outgoing frame (main context only). Returns 0 on success, -1 if not ready/full. */
int  cdc_send_frame( uint8_t type, const uint8_t *payload, uint16_t len );

#endif /* _CDC_H_ */
