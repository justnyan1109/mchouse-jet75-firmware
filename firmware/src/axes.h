/* Virtual analog axes: map a Hall key's depth to mouse relative delta or gamepad axis. */
#ifndef _AXES_H_
#define _AXES_H_

#include <stdint.h>

#define AXES_COUNT          4u
#define AXIS_SRC_NONE       0xFFu
#define AXIS_DEPTH_MAX      1600u

/* Axis targets: mouse relative motion (report id 5) or gamepad -127..127 (report id 6). */
#define AXIS_TARGET_MOUSE_X     0u
#define AXIS_TARGET_MOUSE_Y     1u
#define AXIS_TARGET_MOUSE_WHEEL 2u
#define AXIS_TARGET_GPAD_X      3u
#define AXIS_TARGET_GPAD_Y      4u
#define AXIS_TARGET_GPAD_Z      5u
#define AXIS_TARGET_GPAD_RZ     6u
#define AXIS_TARGET_COUNT       7u

/* 10-byte per-axis configuration (shared across profiles; stored in own flash blob J75A v1).
 * Wire layout: [enabled, source, target, curve, invert, max_output, deadzone u16 LE, range u16 LE]. */
typedef struct __attribute__((packed))
{
    uint8_t  enabled;     /* 0/1 */
    uint8_t  source;      /* scan index 0..79, 0xFF = none */
    uint8_t  target;      /* AXIS_TARGET_* */
    uint8_t  curve;       /* 0 linear, 1 soft, 2 hard, 3 S-curve */
    uint8_t  invert;      /* 0/1 */
    uint8_t  max_output;  /* 1..127: mouse units per 8 ms tick / gamepad deflection */
    uint16_t deadzone;    /* depth units 0..1600 (400 = 1 mm) */
    uint16_t range;       /* saturation depth units 1..1600 (> deadzone when enabled) */
} axis_cfg_t;

typedef char axis_cfg_size_check[ ( sizeof( axis_cfg_t ) == 10u ) ? 1 : -1 ];

void axes_init( void );
void axes_tick( uint32_t now_ms );          /* call every main-loop iteration (~8 ms update) */

/* Get/set one RAM axis config. set validates all fields and returns 0 on success, -1 invalid. */
int  axes_get_config( uint8_t index, axis_cfg_t *out );
int  axes_set_config( uint8_t index, const axis_cfg_t *cfg );
int  axes_save( void );                     /* write J75A blob to flash, 0 on success */

/* Shared curve helper (used by proto/UI docs): map depth to preset curve output 0..1600. */
uint32_t axes_curve_apply( uint32_t d, uint8_t curve );

#endif /* _AXES_H_ */
