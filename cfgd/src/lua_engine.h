/* cfgd - host-side Lua lighting effect engine (Lua 5.4 embedded, live colours over HID) */
#ifndef CFGD_LUA_ENGINE_H
#define CFGD_LUA_ENGINE_H

#include <stddef.h>
#include "profile.h"

#define SCRIPT_MAX_PARAMS 16

typedef struct
{
    char name[ 40 ];
    double min, max, def, step;
    char label[ 64 ];
} script_param_def_t;

typedef struct
{
    char name[ 40 ];
    double value;
} script_param_val_t;

/* Script parameter definitions (from global `params` table of the script). */
int lua_script_params( const char *scripts_dir, const char *name,
                       script_param_def_t *defs, int max_defs, char *err, size_t err_sz );

/* Starts the effect thread (stops any previous one). Returns 0 on success. */
int lua_engine_start( const profile_t *pf, const char *scripts_dir, const char *name,
                      const script_param_val_t *vals, int nvals, char *err, size_t err_sz );
void lua_engine_stop( void );
int lua_engine_running( void );
/* Live host-fed metrics exposed to scripts as ctx.host.audio / .cpu / .temp (0..1). */
void lua_engine_set_host( double audio, double cpu, double temp );
void lua_engine_status( char *name, size_t name_sz, int *running, double *fps,
                        char *error, size_t err_sz );
/* Recent print()/log lines written by the running script (empty-terminated). */
void lua_engine_get_log( char *out, size_t out_sz );

#endif /* CFGD_LUA_ENGINE_H */
