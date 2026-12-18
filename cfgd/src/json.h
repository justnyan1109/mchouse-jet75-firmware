/* cfgd - minimal JSON DOM parser (enough for device profiles and API bodies) */
#ifndef CFGD_JSON_H
#define CFGD_JSON_H

#include <stdint.h>

typedef enum
{
    J_NULL = 0,
    J_BOOL,
    J_NUM,
    J_STR,
    J_ARR,
    J_OBJ
} jtype_t;

typedef struct jval jval_t;

jval_t *json_parse( const char *text );
void json_free( jval_t *v );

jtype_t j_type( const jval_t *v );
const jval_t *j_get( const jval_t *obj, const char *key );
const jval_t *j_at( const jval_t *arr, int i );
const char *j_key( const jval_t *obj, int i );     /* i-th key of an object or NULL */
int j_len( const jval_t *v );                      /* array/object length, 0 otherwise */
const char *j_str( const jval_t *v, const char *def );
long long j_int( const jval_t *v, long long def );
double j_num( const jval_t *v, double def );
int j_bool( const jval_t *v, int def );
uint32_t j_u32( const jval_t *v, uint32_t def );   /* accepts number or "0x..." string */

#endif /* CFGD_JSON_H */
