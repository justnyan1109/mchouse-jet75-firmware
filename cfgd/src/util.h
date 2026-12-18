/* cfgd - small cross-platform utilities (string builder, files, hex, time) */
#ifndef CFGD_UTIL_H
#define CFGD_UTIL_H

#include <stddef.h>
#include <stdint.h>

/* ---- dynamic string buffer ---- */
typedef struct
{
    char *p;
    size_t len;
    size_t cap;
} sb_t;

void sb_init( sb_t *b );
void sb_free( sb_t *b );
void sb_clear( sb_t *b );
void sb_putc( sb_t *b, char c );
void sb_putn( sb_t *b, const char *s, size_t n );
void sb_puts( sb_t *b, const char *s );
void sb_printf( sb_t *b, const char *fmt, ... );
void sb_put_json_str( sb_t *b, const char *s );      /* adds "quoted, escaped" JSON string */

/* ---- files ---- */
char *read_file( const char *path, size_t *len_out ); /* malloc'd, NUL-terminated; NULL on error */
int write_file( const char *path, const void *data, size_t len );
int path_exists( const char *path );
int get_exe_dir( char *buf, size_t sz );              /* directory of the running executable, no trailing slash */
/* Resolve a data file (e.g. "web/index.html") relative to: explicit override dir, CWD, exe dir,
   exe dir/.., exe dir/../.. . Returns 0 on found (writes full path), -1 otherwise. */
int resolve_data_file( const char *override_dir, const char *rel, char *out, size_t out_sz );
const char *path_basename( const char *path );

/* ---- hex / numbers ---- */
int hex2bytes( const char *hex, uint8_t *out, int max ); /* returns byte count or -1 */
void bytes2hex( const uint8_t *in, int n, char *out );   /* out must hold 2n+1 chars */
int parse_u32( const char *s, uint32_t *out );           /* "0x..." or decimal; 0 on ok */

/* ---- time ---- */
uint64_t now_ms( void );
void sleep_ms( int ms );

#endif /* CFGD_UTIL_H */
