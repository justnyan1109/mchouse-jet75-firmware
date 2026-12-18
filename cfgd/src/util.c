#include "util.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

/* ---- string builder ---- */

void sb_init( sb_t *b )
{
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
}

void sb_free( sb_t *b )
{
    free( b->p );
    b->p = NULL;
    b->len = b->cap = 0;
}

void sb_clear( sb_t *b )
{
    b->len = 0;
    if( b->p ) b->p[ 0 ] = '\0';
}

static void sb_reserve( sb_t *b, size_t extra )
{
    if( b->len + extra + 1 <= b->cap )
    {
        return;
    }
    size_t ncap = b->cap ? b->cap * 2 : 256;
    while( ncap < b->len + extra + 1 )
    {
        ncap *= 2;
    }
    char *np = (char *)realloc( b->p, ncap );
    if( !np )
    {
        return; /* out of memory: keep old buffer (should not happen in practice) */
    }
    b->p = np;
    b->cap = ncap;
}

void sb_putc( sb_t *b, char c )
{
    sb_reserve( b, 1 );
    if( b->p )
    {
        b->p[ b->len++ ] = c;
        b->p[ b->len ] = '\0';
    }
}

void sb_putn( sb_t *b, const char *s, size_t n )
{
    sb_reserve( b, n );
    if( b->p && n )
    {
        memcpy( b->p + b->len, s, n );
        b->len += n;
        b->p[ b->len ] = '\0';
    }
}

void sb_puts( sb_t *b, const char *s )
{
    if( s ) sb_putn( b, s, strlen( s ) );
}

void sb_printf( sb_t *b, const char *fmt, ... )
{
    va_list ap, ap2;
    va_start( ap, fmt );
    va_copy( ap2, ap );
    int n = vsnprintf( NULL, 0, fmt, ap );
    va_end( ap );
    if( n > 0 )
    {
        sb_reserve( b, (size_t)n );
        if( b->p )
        {
            vsnprintf( b->p + b->len, (size_t)n + 1, fmt, ap2 );
            b->len += (size_t)n;
        }
    }
    va_end( ap2 );
}

void sb_put_json_str( sb_t *b, const char *s )
{
    sb_putc( b, '"' );
    if( s )
    {
        for( ; *s; s++ )
        {
            unsigned char c = (unsigned char)*s;
            switch( c )
            {
                case '"':  sb_puts( b, "\\\"" ); break;
                case '\\': sb_puts( b, "\\\\" ); break;
                case '\n': sb_puts( b, "\\n" ); break;
                case '\r': sb_puts( b, "\\r" ); break;
                case '\t': sb_puts( b, "\\t" ); break;
                default:
                    if( c < 0x20 )
                    {
                        sb_printf( b, "\\u%04x", c );
                    }
                    else
                    {
                        sb_putc( b, (char)c );
                    }
                    break;
            }
        }
    }
    sb_putc( b, '"' );
}

/* ---- files ---- */

char *read_file( const char *path, size_t *len_out )
{
    FILE *f = fopen( path, "rb" );
    if( !f )
    {
        return NULL;
    }
    if( fseek( f, 0, SEEK_END ) != 0 )
    {
        fclose( f );
        return NULL;
    }
    long sz = ftell( f );
    if( sz < 0 )
    {
        fclose( f );
        return NULL;
    }
    rewind( f );
    char *buf = (char *)malloc( (size_t)sz + 1 );
    if( !buf )
    {
        fclose( f );
        return NULL;
    }
    size_t rd = fread( buf, 1, (size_t)sz, f );
    fclose( f );
    buf[ rd ] = '\0';
    if( len_out ) *len_out = rd;
    return buf;
}

int write_file( const char *path, const void *data, size_t len )
{
    FILE *f = fopen( path, "wb" );
    if( !f ) return -1;
    size_t wr = fwrite( data, 1, len, f );
    fclose( f );
    return ( wr == len ) ? 0 : -1;
}

int path_exists( const char *path )
{
    FILE *f = fopen( path, "rb" );
    if( f )
    {
        fclose( f );
        return 1;
    }
    return 0;
}

const char *path_basename( const char *path )
{
    const char *a = strrchr( path, '/' );
    const char *b = strrchr( path, '\\' );
    const char *p = a > b ? a : b;
    return p ? p + 1 : path;
}

int get_exe_dir( char *buf, size_t sz )
{
#ifdef _WIN32
    DWORD n = GetModuleFileNameA( NULL, buf, (DWORD)sz );
    if( n == 0 || n >= sz ) return -1;
    char *s1 = strrchr( buf, '\\' );
    char *s2 = strrchr( buf, '/' );
    char *s = s1 > s2 ? s1 : s2;
    if( s ) *s = '\0';
    return 0;
#else
    ssize_t n = readlink( "/proc/self/exe", buf, sz - 1 );
    if( n <= 0 || (size_t)n >= sz )
    {
        if( !getcwd( buf, sz ) ) return -1;
        return 0;
    }
    buf[ n ] = '\0';
    char *s = strrchr( buf, '/' );
    if( s ) *s = '\0';
    return 0;
#endif
}

static void join_path( char *out, size_t sz, const char *a, const char *b )
{
    if( !a || !a[ 0 ] )
    {
        snprintf( out, sz, "%s", b );
    }
    else
    {
        size_t n = strlen( a );
        int sep = ( a[ n - 1 ] != '/' && a[ n - 1 ] != '\\' );
        snprintf( out, sz, "%s%s%s", a, sep ? "/" : "", b );
    }
}

int resolve_data_file( const char *override_dir, const char *rel, char *out, size_t out_sz )
{
    char candidate[ 1024 ];
    if( override_dir && override_dir[ 0 ] )
    {
        join_path( candidate, sizeof( candidate ), override_dir, rel );
        if( path_exists( candidate ) )
        {
            snprintf( out, out_sz, "%s", candidate );
            return 0;
        }
    }
    if( path_exists( rel ) )
    {
        snprintf( out, out_sz, "%s", rel );
        return 0;
    }
    char exe[ 900 ];
    if( get_exe_dir( exe, sizeof( exe ) ) == 0 )
    {
        static const char *up[] = { "", "/..", "/../..", "/../../.." };
        for( size_t i = 0; i < sizeof( up ) / sizeof( up[ 0 ] ); i++ )
        {
            char base[ 1024 ];
            if( i == 0 ) snprintf( base, sizeof( base ), "%s", exe );
            else snprintf( base, sizeof( base ), "%s%s", exe, up[ i ] );
            join_path( candidate, sizeof( candidate ), base, rel );
            if( path_exists( candidate ) )
            {
                snprintf( out, out_sz, "%s", candidate );
                return 0;
            }
        }
    }
    return -1;
}

/* ---- hex / numbers ---- */

static int hexval( char c )
{
    if( c >= '0' && c <= '9' ) return c - '0';
    if( c >= 'a' && c <= 'f' ) return c - 'a' + 10;
    if( c >= 'A' && c <= 'F' ) return c - 'A' + 10;
    return -1;
}

int hex2bytes( const char *hex, uint8_t *out, int max )
{
    int n = 0;
    int hi = -1;
    if( !hex ) return 0;
    for( ; *hex; hex++ )
    {
        char c = *hex;
        if( c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ':' || c == ',' || c == '-' || c == '_' )
        {
            continue;
        }
        if( c == '0' && ( hex[ 1 ] == 'x' || hex[ 1 ] == 'X' ) )
        {
            hex++;
            continue;
        }
        int v = hexval( c );
        if( v < 0 ) return -1;
        if( hi < 0 )
        {
            hi = v;
        }
        else
        {
            if( n >= max ) return -1;
            out[ n++ ] = (uint8_t)( ( hi << 4 ) | v );
            hi = -1;
        }
    }
    if( hi >= 0 ) return -1; /* odd number of digits */
    return n;
}

void bytes2hex( const uint8_t *in, int n, char *out )
{
    static const char *h = "0123456789abcdef";
    for( int i = 0; i < n; i++ )
    {
        out[ 2 * i ] = h[ in[ i ] >> 4 ];
        out[ 2 * i + 1 ] = h[ in[ i ] & 0x0F ];
    }
    out[ 2 * n ] = '\0';
}

int parse_u32( const char *s, uint32_t *out )
{
    if( !s ) return -1;
    while( *s == ' ' || *s == '\t' ) s++;
    if( !*s ) return -1;
    char *end = NULL;
    errno = 0;
    unsigned long v = strtoul( s, &end, 0 );
    if( errno != 0 || end == s ) return -1;
    while( *end == ' ' || *end == '\t' || *end == '\r' || *end == '\n' ) end++;
    if( *end != '\0' ) return -1;
    *out = (uint32_t)v;
    return 0;
}

uint64_t now_ms( void )
{
#ifdef _WIN32
    return (uint64_t)GetTickCount64( );
#else
    struct timespec ts;
    clock_gettime( CLOCK_MONOTONIC, &ts );
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)( ts.tv_nsec / 1000000 );
#endif
}

void sleep_ms( int ms )
{
#ifdef _WIN32
    Sleep( (DWORD)ms );
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)( ms % 1000 ) * 1000000L;
    nanosleep( &ts, NULL );
#endif
}
