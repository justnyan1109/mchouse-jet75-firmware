#include "http.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define SOCK_INVALID INVALID_SOCKET
#define sock_close closesocket
#else
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define SOCK_INVALID (-1)
#define sock_close close
#endif

#define REQ_MAX ( 256 * 1024 )

static const char *status_text( int code )
{
    switch( code )
    {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 422: return "Unprocessable Entity";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        case 504: return "Gateway Timeout";
        default: return "OK";
    }
}

static void set_reply( http_req_t *r, int status, const char *ctype, const void *data, size_t len )
{
    r->status = status;
    snprintf( r->content_type, sizeof( r->content_type ), "%s", ctype ? ctype : "application/json" );
    sb_clear( r->out );
    if( len > 0 && data ) sb_putn( r->out, (const char *)data, len );
}

void http_reply_json( http_req_t *r, int status, const char *json )
{
    set_reply( r, status, "application/json; charset=utf-8", json, json ? strlen( json ) : 0 );
}

void http_reply_text( http_req_t *r, int status, const char *content_type, const char *text )
{
    set_reply( r, status, content_type, text, text ? strlen( text ) : 0 );
}

void http_reply_bytes( http_req_t *r, int status, const char *content_type, const void *data, size_t len )
{
    set_reply( r, status, content_type, data, len );
}

void http_reply_error( http_req_t *r, int status, const char *message )
{
    sb_t j;
    sb_init( &j );
    sb_puts( &j, "{\"ok\":false,\"error\":" );
    sb_put_json_str( &j, message ? message : "error" );
    sb_puts( &j, "}" );
    set_reply( r, status, "application/json; charset=utf-8", j.p, j.len );
    sb_free( &j );
}

static int send_all( sock_t s, const char *buf, size_t len )
{
    size_t off = 0;
    while( off < len )
    {
        int n = send( s, buf + off, (int)( len - off ), 0 );
        if( n <= 0 ) return -1;
        off += (size_t)n;
    }
    return 0;
}

static int find_header_end( const char *buf, size_t len )
{
    for( size_t i = 0; i + 3 < len; i++ )
    {
        if( buf[ i ] == '\r' && buf[ i + 1 ] == '\n' && buf[ i + 2 ] == '\r' && buf[ i + 3 ] == '\n' )
        {
            return (int)( i + 4 );
        }
    }
    return -1;
}

static int ci_equal( const char *a, const char *b, size_t n )
{
    for( size_t i = 0; i < n; i++ )
    {
        int ca = tolower( (unsigned char)a[ i ] );
        int cb = tolower( (unsigned char)b[ i ] );
        if( ca != cb ) return 0;
    }
    return 1;
}

static size_t header_value( const char *headers, size_t hlen, const char *name, char *out, size_t out_sz )
{
    size_t nlen = strlen( name );
    size_t i = 0;
    while( i < hlen )
    {
        size_t line_end = i;
        while( line_end + 1 < hlen && !( headers[ line_end ] == '\r' && headers[ line_end + 1 ] == '\n' ) ) line_end++;
        if( line_end - i > nlen && ci_equal( headers + i, name, nlen ) && headers[ i + nlen ] == ':' )
        {
            size_t v = i + nlen + 1;
            while( v < line_end && ( headers[ v ] == ' ' || headers[ v ] == '\t' ) ) v++;
            size_t e = line_end;
            while( e > v && ( headers[ e - 1 ] == ' ' || headers[ e - 1 ] == '\t' ) ) e--;
            size_t c = e - v;
            if( c >= out_sz ) c = out_sz - 1;
            memcpy( out, headers + v, c );
            out[ c ] = '\0';
            return c;
        }
        i = line_end + 2;
        if( i <= 1 ) break;
    }
    if( out_sz ) out[ 0 ] = '\0';
    return 0;
}

extern char g_api_token[ 65 ];

static int token_equals( const char *a, const char *b )
{
    size_t la = strlen( a ), lb = strlen( b );
    if( la != lb || la == 0 ) return 0;
    unsigned char d = 0;
    for( size_t i = 0; i < la; i++ ) d |= (unsigned char)( a[ i ] ^ b[ i ] );
    return d == 0;
}

/* accepts X-CFGD-Token header, Authorization: Bearer <token>, or ?token=<token> */
static int api_authorized( const char *reqbuf, size_t hdr_end, const char *query )
{
    if( !g_api_token[ 0 ] ) return 1;
    char v[ 160 ];
    header_value( reqbuf, hdr_end, "X-CFGD-Token", v, sizeof( v ) );
    if( v[ 0 ] && token_equals( v, g_api_token ) ) return 1;
    header_value( reqbuf, hdr_end, "Authorization", v, sizeof( v ) );
    if( v[ 0 ] )
    {
        char *p = v;
        if( ( p[ 0 ] == 'B' || p[ 0 ] == 'b' ) && ( p[ 1 ] == 'e' || p[ 1 ] == 'E' ) &&
            ( p[ 2 ] == 'a' || p[ 2 ] == 'A' ) && ( p[ 3 ] == 'r' || p[ 3 ] == 'R' ) &&
            ( p[ 4 ] == 'e' || p[ 4 ] == 'E' ) && ( p[ 5 ] == 'r' || p[ 5 ] == 'R' ) && p[ 6 ] == ' ' )
        {
            p += 7;
            if( token_equals( p, g_api_token ) ) return 1;
        }
    }
    if( query && query[ 0 ] )
    {
        const char *p = strstr( query, "token=" );
        if( p && ( p == query || p[ -1 ] == '&' ) )
        {
            p += 6;
            char qv[ 128 ];
            size_t n = 0;
            while( p[ n ] && p[ n ] != '&' && n + 1 < sizeof( qv ) ) { qv[ n ] = p[ n ]; n++; }
            qv[ n ] = 0;
            if( token_equals( qv, g_api_token ) ) return 1;
        }
    }
    return 0;
}

static void set_socket_timeouts( sock_t c )
{
#ifdef _WIN32
    DWORD rv = 3000, sv = 8000;
    setsockopt( c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&rv, sizeof( rv ) );
    setsockopt( c, SOL_SOCKET, SO_SNDTIMEO, (const char *)&sv, sizeof( sv ) );
#else
    struct timeval rv, sv;
    rv.tv_sec = 3; rv.tv_usec = 0;
    sv.tv_sec = 8; sv.tv_usec = 0;
    setsockopt( c, SOL_SOCKET, SO_RCVTIMEO, &rv, sizeof( rv ) );
    setsockopt( c, SOL_SOCKET, SO_SNDTIMEO, &sv, sizeof( sv ) );
#endif
}

static void send_http_response( sock_t c, http_req_t *r, sb_t *out )
{
    sb_t hdr;
    sb_init( &hdr );
    sb_printf( &hdr, "HTTP/1.1 %d %s\r\n", r->status, status_text( r->status ) );
    sb_printf( &hdr, "Content-Type: %s\r\n", r->content_type[ 0 ] ? r->content_type : "application/octet-stream" );
    sb_printf( &hdr, "Content-Length: %zu\r\n", out->len );
    sb_puts( &hdr, "Cache-Control: no-store\r\n" );
    sb_puts( &hdr, "Connection: close\r\n\r\n" );
    if( send_all( c, hdr.p, hdr.len ) == 0 && out->len > 0 ) send_all( c, out->p, out->len );
    sb_free( &hdr );
}

static void reject_client( sock_t c, http_req_t *r, int status, const char *msg )
{
    sb_t out;
    sb_init( &out );
    r->out = &out;
    http_reply_error( r, status, msg );
    send_http_response( c, r, &out );
    sb_free( &out );
}

static void handle_client( sock_t c, const http_route_t *routes, int n_routes, void *user )
{
    char *reqbuf = (char *)malloc( REQ_MAX + 1 );
    if( !reqbuf ) return;
    set_socket_timeouts( c );
    size_t have = 0;
    int hdr_end = -1;
    while( have < REQ_MAX )
    {
        int n = recv( c, reqbuf + have, (int)( REQ_MAX - have ), 0 );
        if( n <= 0 ) break;
        have += (size_t)n;
        reqbuf[ have ] = '\0';
        hdr_end = find_header_end( reqbuf, have );
        if( hdr_end >= 0 ) break;
    }
    if( hdr_end < 0 )
    {
        free( reqbuf );
        return;
    }
    char *line_end = strstr( reqbuf, "\r\n" );
    char *sp1 = strchr( reqbuf, ' ' );
    char *sp2 = sp1 ? strchr( sp1 + 1, ' ' ) : NULL;
    if( !line_end || !sp1 || sp1 > line_end || !sp2 || sp2 > line_end )
    {
        free( reqbuf );
        return;
    }

    http_req_t r;
    memset( &r, 0, sizeof( r ) );
    r.user = user;
    size_t mlen = (size_t)( sp1 - reqbuf );
    if( mlen >= sizeof( r.method ) ) mlen = sizeof( r.method ) - 1;
    memcpy( r.method, reqbuf, mlen );
    r.method[ mlen ] = '\0';
    size_t plen = (size_t)( sp2 - ( sp1 + 1 ) );
    if( plen >= sizeof( r.path ) ) plen = sizeof( r.path ) - 1;
    memcpy( r.path, sp1 + 1, plen );
    r.path[ plen ] = '\0';
    char *q = strchr( r.path, '?' );
    if( q )
    {
        snprintf( r.query, sizeof( r.query ), "%s", q + 1 );
        *q = '\0';
    }
    else r.query[ 0 ] = '\0';

    /* Authenticate API routes from headers/query BEFORE consuming a request body. */
    int authorized = 1;
    if( g_api_token[ 0 ] && strncmp( r.path, "/api/", 5 ) == 0 )
    {
        authorized = api_authorized( reqbuf, (size_t)hdr_end, r.query );
    }
    if( !authorized )
    {
        reject_client( c, &r, 401, "unauthorized: provide API token via X-CFGD-Token header, Authorization: Bearer, or ?token=" );
        free( reqbuf );
        return;
    }

    char clen_s[ 32 ];
    header_value( reqbuf, (size_t)hdr_end, "Content-Length", clen_s, sizeof( clen_s ) );
    size_t clen = 0;
    if( clen_s[ 0 ] )
    {
        for( const char *p = clen_s; *p; p++ )
        {
            if( *p < '0' || *p > '9' )
            {
                reject_client( c, &r, 400, "bad Content-Length" );
                free( reqbuf );
                return;
            }
        }
        clen = (size_t)strtoul( clen_s, NULL, 10 );
    }
    if( clen > REQ_MAX - (size_t)hdr_end )
    {
        reject_client( c, &r, 413, "payload too large (max 262144 bytes)" );
        free( reqbuf );
        return;
    }
    while( have < (size_t)hdr_end + clen )
    {
        int n = recv( c, reqbuf + have, (int)( (size_t)hdr_end + clen - have ), 0 );
        if( n <= 0 ) break;
        have += (size_t)n;
    }
    if( have < (size_t)hdr_end + clen )
    {
        reject_client( c, &r, 400, "incomplete request body" );
        free( reqbuf );
        return;
    }
    reqbuf[ have ] = '\0';
    r.body = reqbuf + hdr_end;
    r.body_len = clen;
    if( clen && memchr( r.body, 0, clen ) )
    {
        reject_client( c, &r, 400, "NUL byte in request body" );
        free( reqbuf );
        return;
    }

    sb_t out;
    sb_init( &out );
    r.out = &out;
    r.status = 0;
    for( int i = 0; i < n_routes; i++ )
    {
        const http_route_t *rt = &routes[ i ];
        if( strcmp( rt->path, "*" ) != 0 && strcmp( rt->path, r.path ) != 0 ) continue;
        if( strcmp( rt->method, "*" ) != 0 && strcmp( rt->method, r.method ) != 0 ) continue;
        {
            extern char g_last_req[ 300 ];
            /* never store the query string: ?token=... must not leak into crash logs */
            snprintf( g_last_req, 300, "%s %s len=%zu", r.method, r.path, r.body_len );
        }
        rt->fn( &r );
        if( r.status != 0 ) break;
    }
    if( r.status == 0 ) http_reply_error( &r, 404, "not found" );
    send_http_response( c, &r, &out );
    sb_free( &out );
    free( reqbuf );
}

int http_run( const char *bind_addr, int port, const http_route_t *routes, int n_routes,
              void *user, volatile int *stop )
{
#ifdef _WIN32
    WSADATA wsa;
    if( WSAStartup( MAKEWORD( 2, 2 ), &wsa ) != 0 )
    {
        fprintf( stderr, "cfgd: WSAStartup failed\n" );
        return -1;
    }
#endif
    sock_t ls = socket( AF_INET, SOCK_STREAM, 0 );
    if( ls == SOCK_INVALID )
    {
        fprintf( stderr, "cfgd: socket() failed\n" );
        return -1;
    }
#ifdef _WIN32
    /* On Windows SO_REUSEADDR would allow several processes to bind the same port at once;
     * use exclusive bind instead so a second instance fails cleanly. */
    BOOL excl = TRUE;
    setsockopt( ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&excl, sizeof( excl ) );
#else
    int yes = 1;
    setsockopt( ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof( yes ) );
#endif
    struct sockaddr_in sa;
    memset( &sa, 0, sizeof( sa ) );
    sa.sin_family = AF_INET;
    sa.sin_port = htons( (unsigned short)port );
    if( !bind_addr || !bind_addr[ 0 ] || strcmp( bind_addr, "localhost" ) == 0 )
    {
        bind_addr = "127.0.0.1";
    }
    if( inet_pton( AF_INET, bind_addr, &sa.sin_addr ) != 1 )
    {
        fprintf( stderr, "cfgd: invalid bind address '%s'\n", bind_addr );
        sock_close( ls );
        return -1;
    }
    if( bind( ls, (struct sockaddr *)&sa, sizeof( sa ) ) != 0 )
    {
        fprintf( stderr, "cfgd: cannot bind %s:%d (port busy - another cfgd instance may be running; "
                         "close it or use --port N)\n", bind_addr, port );
        sock_close( ls );
        return -1;
    }
    if( listen( ls, 16 ) != 0 )
    {
        fprintf( stderr, "cfgd: listen() failed\n" );
        sock_close( ls );
        return -1;
    }
    fprintf( stderr, "cfgd: listening on http://%s:%d/\n", bind_addr, port );
    while( !( stop && *stop ) )
    {
        fd_set rfds;
        FD_ZERO( &rfds );
        FD_SET( ls, &rfds );
        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 500000;
        int pr = select( (int)ls + 1, &rfds, NULL, NULL, &tv );
        if( pr <= 0 ) continue;
        sock_t c = accept( ls, NULL, NULL );
        if( c == SOCK_INVALID ) continue;
        handle_client( c, routes, n_routes, user );
        sock_close( c );
    }
    sock_close( ls );
#ifdef _WIN32
    WSACleanup( );
#endif
    return 0;
}
