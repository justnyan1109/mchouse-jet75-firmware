#include "json.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct jval
{
    jtype_t t;
    double num;
    char *str;
    jval_t **items;
    char **keys;
    int n;
};

typedef struct
{
    const char *p;
    int depth;
    int error;
} parser_t;

static jval_t *new_val( jtype_t t )
{
    jval_t *v = (jval_t *)calloc( 1, sizeof( jval_t ) );
    if( v ) v->t = t;
    return v;
}

void json_free( jval_t *v )
{
    if( !v ) return;
    free( v->str );
    for( int i = 0; i < v->n; i++ )
    {
        if( v->keys ) free( v->keys[ i ] );
        json_free( v->items[ i ] );
    }
    free( v->items );
    free( v->keys );
    free( v );
}

static void skip_ws( parser_t *ps )
{
    while( *ps->p == ' ' || *ps->p == '\t' || *ps->p == '\r' || *ps->p == '\n' )
    {
        ps->p++;
    }
}

static int hex4( const char *p, unsigned *out )
{
    unsigned v = 0;
    for( int i = 0; i < 4; i++ )
    {
        char c = p[ i ];
        v <<= 4;
        if( c >= '0' && c <= '9' ) v |= (unsigned)( c - '0' );
        else if( c >= 'a' && c <= 'f' ) v |= (unsigned)( c - 'a' + 10 );
        else if( c >= 'A' && c <= 'F' ) v |= (unsigned)( c - 'A' + 10 );
        else return -1;
    }
    *out = v;
    return 0;
}

static void put_utf8( char **buf, size_t *len, size_t *cap, unsigned cp )
{
    char tmp[ 4 ];
    int n = 0;
    if( cp < 0x80 )
    {
        tmp[ n++ ] = (char)cp;
    }
    else if( cp < 0x800 )
    {
        tmp[ n++ ] = (char)( 0xC0 | ( cp >> 6 ) );
        tmp[ n++ ] = (char)( 0x80 | ( cp & 0x3F ) );
    }
    else if( cp < 0x10000 )
    {
        tmp[ n++ ] = (char)( 0xE0 | ( cp >> 12 ) );
        tmp[ n++ ] = (char)( 0x80 | ( ( cp >> 6 ) & 0x3F ) );
        tmp[ n++ ] = (char)( 0x80 | ( cp & 0x3F ) );
    }
    else
    {
        tmp[ n++ ] = (char)( 0xF0 | ( cp >> 18 ) );
        tmp[ n++ ] = (char)( 0x80 | ( ( cp >> 12 ) & 0x3F ) );
        tmp[ n++ ] = (char)( 0x80 | ( ( cp >> 6 ) & 0x3F ) );
        tmp[ n++ ] = (char)( 0x80 | ( cp & 0x3F ) );
    }
    if( *len + (size_t)n + 1 > *cap )
    {
        size_t nc = *cap ? *cap * 2 : 32;
        while( nc < *len + (size_t)n + 1 ) nc *= 2;
        char *nb = (char *)realloc( *buf, nc );
        if( !nb ) return;
        *buf = nb;
        *cap = nc;
    }
    memcpy( *buf + *len, tmp, (size_t)n );
    *len += (size_t)n;
}

static char *parse_string( parser_t *ps )
{
    if( *ps->p != '"' )
    {
        ps->error = 1;
        return NULL;
    }
    ps->p++;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    put_utf8( &buf, &len, &cap, 0 ); /* ensure non-NULL */
    len = 0;
    if( buf ) buf[ 0 ] = '\0';
    while( *ps->p && *ps->p != '"' )
    {
        unsigned char c = (unsigned char)*ps->p++;
        if( c == '\\' )
        {
            char e = *ps->p++;
            unsigned cp;
            switch( e )
            {
                case '"': cp = '"'; break;
                case '\\': cp = '\\'; break;
                case '/': cp = '/'; break;
                case 'b': cp = '\b'; break;
                case 'f': cp = '\f'; break;
                case 'n': cp = '\n'; break;
                case 'r': cp = '\r'; break;
                case 't': cp = '\t'; break;
                case 'u':
                    if( hex4( ps->p, &cp ) != 0 )
                    {
                        ps->error = 1;
                        free( buf );
                        return NULL;
                    }
                    ps->p += 4;
                    if( cp >= 0xD800 && cp <= 0xDBFF && ps->p[ 0 ] == '\\' && ps->p[ 1 ] == 'u' )
                    {
                        unsigned lo;
                        if( hex4( ps->p + 2, &lo ) == 0 && lo >= 0xDC00 && lo <= 0xDFFF )
                        {
                            cp = 0x10000 + ( ( cp - 0xD800 ) << 10 ) + ( lo - 0xDC00 );
                            ps->p += 6;
                        }
                    }
                    break;
                default:
                    ps->error = 1;
                    free( buf );
                    return NULL;
            }
            put_utf8( &buf, &len, &cap, cp );
        }
        else
        {
            put_utf8( &buf, &len, &cap, c );
        }
    }
    if( *ps->p != '"' )
    {
        ps->error = 1;
        free( buf );
        return NULL;
    }
    ps->p++;
    if( buf ) buf[ len ] = '\0';
    return buf;
}

static jval_t *parse_value( parser_t *ps );

static jval_t *parse_array( parser_t *ps )
{
    jval_t *v = new_val( J_ARR );
    if( !v ) { ps->error = 1; return NULL; }
    ps->p++; /* [ */
    skip_ws( ps );
    if( *ps->p == ']' )
    {
        ps->p++;
        return v;
    }
    for( ;; )
    {
        skip_ws( ps );
        jval_t *item = parse_value( ps );
        if( !item ) { json_free( v ); return NULL; }
        jval_t **ni = (jval_t **)realloc( v->items, (size_t)( v->n + 1 ) * sizeof( jval_t * ) );
        if( !ni ) { json_free( item ); json_free( v ); ps->error = 1; return NULL; }
        v->items = ni;
        v->items[ v->n++ ] = item;
        skip_ws( ps );
        if( *ps->p == ',' )
        {
            ps->p++;
            continue;
        }
        if( *ps->p == ']' )
        {
            ps->p++;
            return v;
        }
        ps->error = 1;
        json_free( v );
        return NULL;
    }
}

static jval_t *parse_object( parser_t *ps )
{
    jval_t *v = new_val( J_OBJ );
    if( !v ) { ps->error = 1; return NULL; }
    ps->p++; /* { */
    skip_ws( ps );
    if( *ps->p == '}' )
    {
        ps->p++;
        return v;
    }
    for( ;; )
    {
        skip_ws( ps );
        char *key = parse_string( ps );
        if( !key ) { json_free( v ); return NULL; }
        skip_ws( ps );
        if( *ps->p != ':' )
        {
            free( key );
            ps->error = 1;
            json_free( v );
            return NULL;
        }
        ps->p++;
        skip_ws( ps );
        jval_t *item = parse_value( ps );
        if( !item )
        {
            free( key );
            json_free( v );
            return NULL;
        }
        jval_t **ni = (jval_t **)realloc( v->items, (size_t)( v->n + 1 ) * sizeof( jval_t * ) );
        char **nk = (char **)realloc( v->keys, (size_t)( v->n + 1 ) * sizeof( char * ) );
        if( !ni || !nk )
        {
            free( key );
            json_free( item );
            if( ni ) v->items = ni;
            if( nk ) v->keys = nk;
            json_free( v );
            ps->error = 1;
            return NULL;
        }
        v->items = ni;
        v->keys = nk;
        v->keys[ v->n ] = key;
        v->items[ v->n ] = item;
        v->n++;
        skip_ws( ps );
        if( *ps->p == ',' )
        {
            ps->p++;
            continue;
        }
        if( *ps->p == '}' )
        {
            ps->p++;
            return v;
        }
        ps->error = 1;
        json_free( v );
        return NULL;
    }
}

static jval_t *parse_value( parser_t *ps )
{
    if( ps->depth > 48 )
    {
        ps->error = 1;
        return NULL;
    }
    skip_ws( ps );
    char c = *ps->p;
    if( c == '{' )
    {
        ps->depth++;
        jval_t *v = parse_object( ps );
        ps->depth--;
        return v;
    }
    if( c == '[' )
    {
        ps->depth++;
        jval_t *v = parse_array( ps );
        ps->depth--;
        return v;
    }
    if( c == '"' )
    {
        char *s = parse_string( ps );
        if( !s ) return NULL;
        jval_t *v = new_val( J_STR );
        if( !v ) { free( s ); ps->error = 1; return NULL; }
        v->str = s;
        return v;
    }
    if( strncmp( ps->p, "true", 4 ) == 0 )
    {
        ps->p += 4;
        jval_t *v = new_val( J_BOOL );
        if( v ) v->num = 1;
        return v;
    }
    if( strncmp( ps->p, "false", 5 ) == 0 )
    {
        ps->p += 5;
        jval_t *v = new_val( J_BOOL );
        if( v ) v->num = 0;
        return v;
    }
    if( strncmp( ps->p, "null", 4 ) == 0 )
    {
        ps->p += 4;
        return new_val( J_NULL );
    }
    if( c == '-' || ( c >= '0' && c <= '9' ) )
    {
        char *end = NULL;
        double d = strtod( ps->p, &end );
        if( end == ps->p )
        {
            ps->error = 1;
            return NULL;
        }
        ps->p = end;
        if( !isfinite( d ) )
        {
            ps->error = 1;
            return NULL;
        }
        jval_t *v = new_val( J_NUM );
        if( v ) v->num = d;
        return v;
    }
    ps->error = 1;
    return NULL;
}

jval_t *json_parse( const char *text )
{
    if( !text ) return NULL;
    parser_t ps;
    ps.p = text;
    if( (unsigned char)ps.p[ 0 ] == 0xEF && (unsigned char)ps.p[ 1 ] == 0xBB && (unsigned char)ps.p[ 2 ] == 0xBF )
    {
        ps.p += 3;
    }
    ps.depth = 0;
    ps.error = 0;
    jval_t *v = parse_value( &ps );
    if( !v )
    {
        return NULL;
    }
    skip_ws( &ps );
    if( *ps.p != '\0' )
    {
        json_free( v );
        return NULL;
    }
    return v;
}

jtype_t j_type( const jval_t *v )
{
    return v ? v->t : J_NULL;
}

const jval_t *j_get( const jval_t *obj, const char *key )
{
    if( !obj || obj->t != J_OBJ || !key ) return NULL;
    for( int i = 0; i < obj->n; i++ )
    {
        if( strcmp( obj->keys[ i ], key ) == 0 ) return obj->items[ i ];
    }
    return NULL;
}

const jval_t *j_at( const jval_t *arr, int i )
{
    if( !arr || arr->t != J_ARR || i < 0 || i >= arr->n ) return NULL;
    return arr->items[ i ];
}

const char *j_key( const jval_t *obj, int i )
{
    if( !obj || obj->t != J_OBJ || i < 0 || i >= obj->n ) return NULL;
    return obj->keys[ i ];
}

int j_len( const jval_t *v )
{
    if( !v ) return 0;
    if( v->t == J_ARR || v->t == J_OBJ ) return v->n;
    return 0;
}

const char *j_str( const jval_t *v, const char *def )
{
    if( v && v->t == J_STR && v->str ) return v->str;
    return def;
}

long long j_int( const jval_t *v, long long def )
{
    if( v && v->t == J_NUM )
    {
        if( !isfinite( v->num ) || v->num < -9223372036854775807.0 || v->num > 9223372036854775807.0 ) return def;
        return (long long)v->num;
    }
    if( v && v->t == J_BOOL ) return v->num != 0 ? 1 : 0;
    return def;
}

double j_num( const jval_t *v, double def )
{
    if( v && v->t == J_NUM ) return v->num;
    return def;
}

int j_bool( const jval_t *v, int def )
{
    if( v && v->t == J_BOOL ) return v->num != 0;
    if( v && v->t == J_NUM ) return v->num != 0;
    return def;
}

uint32_t j_u32( const jval_t *v, uint32_t def )
{
    if( !v ) return def;
    if( v->t == J_NUM )
    {
        if( !isfinite( v->num ) || v->num < 0.0 || v->num > 4294967295.0 ) return def;
        return (uint32_t)v->num;
    }
    if( v->t == J_STR )
    {
        char *end = NULL;
        errno = 0;
        unsigned long n = strtoul( v->str, &end, 0 );
        if( errno == 0 && end != v->str && *end == '\0' && n <= 0xFFFFFFFFUL ) return (uint32_t)n;
    }
    return def;
}
