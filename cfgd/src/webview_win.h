/* cfgd - embedded desktop window (Windows: WebView2 / Edge Chromium engine in a native window).
 * Starts the HTTP server in a background thread and shows the web panel in its own window
 * (no browser tab / address bar; closing the window stops the server). */
#ifndef CFGD_WEBVIEW_WIN_H
#define CFGD_WEBVIEW_WIN_H

#include "http.h"

int run_desktop_ui( const char *url, const char *bind_addr, int port,
                    const http_route_t *routes, int n_routes, void *user, volatile int *stop );

#endif /* CFGD_WEBVIEW_WIN_H */
