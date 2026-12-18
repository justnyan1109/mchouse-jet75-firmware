/* cfgd - keyboard macro JSON <-> packed device format helpers.
 *
 * Packed macro_def_t (276 bytes, little-endian):
 *   [count u8][pad 3][name 16][32 steps x 8 bytes]
 * Step bytes: {op, flags, a, b, x, y, wheel, aux}.
 */
#ifndef CFGD_MACROS_H
#define CFGD_MACROS_H

#include <stddef.h>
#include <stdint.h>
#include "json.h"
#include "util.h"

#define CFGD_MACRO_DEF_SIZE    276
#define CFGD_MACRO_NAME_LEN    16
#define CFGD_MACRO_MAX_STEPS   32
#define CFGD_MACRO_STEPS_OFF   20
#define CFGD_MACRO_STEP_SIZE   8

/* Build a packed macro definition from a JSON array of steps. Returns 0 on success,
 * -1 on invalid input with a human-readable message in err. */
int macro_build_from_json( const jval_t *steps, const char *name, int max_steps, int name_len,
                           uint8_t out[ CFGD_MACRO_DEF_SIZE ], char *err, size_t err_sz );

/* Append {"slot":N,"count":N,"name":"...","steps":[...]} to a JSON string builder. */
void macro_append_slot_json( sb_t *j, int slot, const uint8_t *raw, int max_steps, int name_len );

#endif /* CFGD_MACROS_H */
