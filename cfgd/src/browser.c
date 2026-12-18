#include "browser.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>

int open_browser( const char *url )
{
    HINSTANCE r = ShellExecuteA( NULL, "open", url, NULL, NULL, SW_SHOWNORMAL );
    return ( (INT_PTR)r > 32 ) ? 0 : -1;
}
#else
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int open_browser( const char *url )
{
    static const char *browsers[] = {
        "xdg-open", "sensible-browser", "x-www-browser", "google-chrome", "chromium", "firefox", NULL
    };
    pid_t pid = fork( );
    if( pid < 0 ) return -1;
    if( pid == 0 )
    {
        /* child: detach stdio so the server's terminal stays clean */
        if( !freopen( "/dev/null", "r", stdin ) ) { /* ignore */ }
        if( !freopen( "/dev/null", "w", stdout ) ) { /* ignore */ }
        if( !freopen( "/dev/null", "w", stderr ) ) { /* ignore */ }
        for( int i = 0; browsers[ i ]; i++ )
        {
            execlp( browsers[ i ], browsers[ i ], url, (char *)NULL );
        }
        _exit( 127 );
    }
    return 0;
}
#endif
