/* cfgd - tiny HTTP/1.1 server (single-threaded, select-based, Windows + Linux) */
#ifndef CFGD_HTTP_H
#define CFGD_HTTP_H

#include <stddef.h>
#include "util.h"

typedef struct
{
    char method[ 8 ];
    char path[ 256 ];
    char query[ 256 ];
    const char *body;
    size_t body_len;

    /* filled by handler */
    int status;
    char content_type[ 64 ];
    sb_t *out;
    void *user;           /* application context (set by http_run) */
} http_req_t;

typedef void (*http_handler_fn)( http_req_t *req );

typedef struct
{
    const char *method;   /* "GET", "POST" or "*" */
    const char *path;     /* exact path or "*" catch-all */
    http_handler_fn fn;
} http_route_t;

/* Blocking server loop. stop flag is polled every ~500 ms. Returns 0 on clean stop. */
int http_run( const char *bind_addr, int port, const http_route_t *routes, int n_routes,
              void *user, volatile int *stop );

void http_reply_json( http_req_t *r, int status, const char *json );
void http_reply_error( http_req_t *r, int status, const char *message );
void http_reply_text( http_req_t *r, int status, const char *content_type, const char *text );
void http_reply_bytes( http_req_t *r, int status, const char *content_type, const void *data, size_t len );

#endif /* CFGD_HTTP_H */
