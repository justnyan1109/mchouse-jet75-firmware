/* cfgd - embedded WebView2 desktop window for Windows (C, minimal COM vtables).
 * HTTP server runs in a worker thread; the UI thread owns a normal Win32 window with a
 * WebView2 controller filling its client area. WebView2Loader.dll is loaded dynamically
 * from the cfgd directory (bundled next to cfgd.exe). If WebView2 is unavailable, falls back
 * to an Edge/Chrome app-mode window (still no browser tab/address bar), never a regular tab. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

#include "webview_win.h"
#include "http.h"

#define MAINWND_CLASS L"CfGdMainWindow"
#define APP_TITLE     L"cfgd — Jet79 / Jet75-II"
#define APP_TITLE_RU  L"cfgd — панель настроек клавиатуры"

/* ---- minimal WebView2 COM declarations (vtable order matches WebView2.h) ---- */
typedef struct ICoreWebView2 ICoreWebView2;
typedef struct ICoreWebView2Controller ICoreWebView2Controller;
typedef struct ICoreWebView2Environment ICoreWebView2Environment;

typedef struct
{
    void *qi, *addref, *release;
    HRESULT (STDMETHODCALLTYPE *CreateCoreWebView2Controller)( ICoreWebView2Environment *env, HWND parent, void *handler );
} IWVEnvVtbl;
struct ICoreWebView2Environment { const IWVEnvVtbl *lpVtbl; };

typedef struct
{
    void *qi, *addref, *release;
    HRESULT (STDMETHODCALLTYPE *get_IsVisible)( ICoreWebView2Controller *c, BOOL *v );
    HRESULT (STDMETHODCALLTYPE *put_IsVisible)( ICoreWebView2Controller *c, BOOL v );
    HRESULT (STDMETHODCALLTYPE *get_Bounds)( ICoreWebView2Controller *c, RECT *r );
    HRESULT (STDMETHODCALLTYPE *put_Bounds)( ICoreWebView2Controller *c, RECT r );
    void *pad[ 18 ];                    /* indices 7..24: zoom, focus, events, parent window, Close */
    HRESULT (STDMETHODCALLTYPE *get_CoreWebView2)( ICoreWebView2Controller *c, ICoreWebView2 **wv );
} IWVControllerVtbl;
struct ICoreWebView2Controller { const IWVControllerVtbl *lpVtbl; };

typedef struct
{
    void *qi, *addref, *release;
    HRESULT (STDMETHODCALLTYPE *get_Settings)( ICoreWebView2 *wv, void **settings ); /* index 3 */
    void *get_Source;                   /* index 4 */
    HRESULT (STDMETHODCALLTYPE *Navigate)( ICoreWebView2 *wv, LPCWSTR uri ); /* index 5 */
} IWVWebViewVtbl;
struct ICoreWebView2 { const IWVWebViewVtbl *lpVtbl; };

/* ICoreWebView2Settings3 vtable (indices 3..24, base ICoreWebView2Settings + accelerator keys) */
typedef struct
{
    void *qi, *addref, *release;
    void *method[ 22 ];                 /* indices 3..24 */
} IWVSettingsVtbl;

typedef struct
{
    void *qi, *addref, *release;
    HRESULT (STDMETHODCALLTYPE *Invoke)( void *This, HRESULT hr, void *arg );
} IWVHandlerVtbl;

typedef struct { const IWVHandlerVtbl *lpVtbl; LONG ref; int kind; } wv_handler_t;

typedef HRESULT (STDMETHODCALLTYPE *PFN_CreateEnv)( LPCWSTR browserFolder, LPCWSTR userDataFolder,
                                                    void *options, void *handler );

/* Make the process per-monitor DPI aware before any window / WebView2 is created.
 * Without this Windows virtualizes the window (blurry bitmap scaling + oversized UI). */
static void enable_dpi_awareness( void )
{
    HMODULE u32 = GetModuleHandleW( L"user32.dll" );
    if( u32 )
    {
        typedef BOOL (WINAPI *SetDpiCtxFn)( HANDLE );
        SetDpiCtxFn fn = (SetDpiCtxFn)(void *)GetProcAddress( u32, "SetProcessDpiAwarenessContext" );
        if( fn && fn( (HANDLE)(LONG_PTR)-4 ) ) return;      /* PER_MONITOR_AWARE_V2 */
    }
    HMODULE shcore = LoadLibraryW( L"shcore.dll" );
    if( shcore )
    {
        typedef HRESULT (WINAPI *SetDpiAwareFn)( int );
        SetDpiAwareFn fn = (SetDpiAwareFn)(void *)GetProcAddress( shcore, "SetProcessDpiAwareness" );
        if( fn && SUCCEEDED( fn( 2 ) ) ) return;            /* PROCESS_PER_MONITOR_DPI_AWARE */
    }
    if( u32 )
    {
        typedef BOOL (WINAPI *SetDpiAwareFn2)( void );
        SetDpiAwareFn2 fn = (SetDpiAwareFn2)(void *)GetProcAddress( u32, "SetProcessDPIAware" );
        if( fn ) fn( );
    }
}

static HWND g_hwnd;
static ICoreWebView2Environment *g_env;
static ICoreWebView2Controller *g_controller;
static ICoreWebView2 *g_webview;
static wchar_t g_url_w[ 512 ];
static volatile int *g_stop_flag;
static volatile LONG g_wv_failed;

#include <stdarg.h>
#include <stdlib.h>
static void wv_log( const char *fmt, ... )
{
    if( !getenv( "CFGD_WEBVIEW_DEBUG" ) ) return;
    char buf[ 512 ];
    va_list ap;
    va_start( ap, fmt );
    vsnprintf( buf, sizeof( buf ), fmt, ap );
    va_end( ap );
    FILE *f = fopen( "cfgd_webview.log", "a" );
    if( f ) { fprintf( f, "[%lu ms tid=%lu] %s\n", (unsigned long)GetTickCount( ), (unsigned long)GetCurrentThreadId( ), buf ); fclose( f ); }
}

static void apply_bounds( void )
{
    if( !g_controller || !g_hwnd ) return;
    RECT rc;
    GetClientRect( g_hwnd, &rc );
    HRESULT hr = g_controller->lpVtbl->put_Bounds( g_controller, rc );
    wv_log( "put_Bounds %ld,%ld,%ld,%ld -> 0x%08lx", rc.left, rc.top, rc.right, rc.bottom, (unsigned long)hr );
}

/* ---- handler COM object helpers ---- */
static ULONG STDMETHODCALLTYPE h_addref( void *This );
static const GUID IID_IUnknown_ = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID IID_EnvHandler_ = { 0x4e8a3389, 0xc9d8, 0x4bd2, { 0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d } };
static const GUID IID_CtrlHandler_ = { 0x6c4819f3, 0xc9b7, 0x4260, { 0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c } };

static HRESULT STDMETHODCALLTYPE h_qi( void *This, REFIID riid, void **ppv )
{
    wv_handler_t *h = (wv_handler_t *)This;
    if( !ppv ) return E_POINTER;
    if( IsEqualIID( riid, &IID_IUnknown_ ) ||
        ( h->kind == 0 && IsEqualIID( riid, &IID_EnvHandler_ ) ) ||
        ( h->kind == 1 && IsEqualIID( riid, &IID_CtrlHandler_ ) ) )
    {
        *ppv = This;
        h_addref( This );
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE h_addref( void *This )
{
    return (ULONG)InterlockedIncrement( &( (wv_handler_t *)This )->ref );
}
static ULONG STDMETHODCALLTYPE h_release( void *This )
{
    return (ULONG)InterlockedDecrement( &( (wv_handler_t *)This )->ref );
}

static HRESULT STDMETHODCALLTYPE env_completed_invoke( void *This, HRESULT hr, void *arg );
static HRESULT STDMETHODCALLTYPE ctrl_completed_invoke( void *This, HRESULT hr, void *arg );

static const IWVHandlerVtbl g_env_handler_vtbl = { h_qi, h_addref, h_release, env_completed_invoke };
static const IWVHandlerVtbl g_ctrl_handler_vtbl = { h_qi, h_addref, h_release, ctrl_completed_invoke };
static wv_handler_t g_env_handler = { &g_env_handler_vtbl, 1, 0 };
static wv_handler_t g_ctrl_handler = { &g_ctrl_handler_vtbl, 1, 1 };

static HRESULT STDMETHODCALLTYPE env_completed_invoke( void *This, HRESULT hr, void *arg )
{
    ICoreWebView2Environment *env = (ICoreWebView2Environment *)arg;
    (void)This;
    wv_log( "env_completed hr=0x%08lx env=%p", (unsigned long)hr, (void *)env );
    if( FAILED( hr ) || !env )
    {
        InterlockedExchange( &g_wv_failed, 1 );
        return S_OK;
    }
    g_env = env;
    {
        typedef ULONG (STDMETHODCALLTYPE *AddRefFn)( void * );
        ( (AddRefFn)env->lpVtbl->addref )( env );
    }
    HRESULT r = env->lpVtbl->CreateCoreWebView2Controller( env, g_hwnd, &g_ctrl_handler );
    wv_log( "CreateController -> 0x%08lx", (unsigned long)r );
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ctrl_completed_invoke( void *This, HRESULT hr, void *arg )
{
    ICoreWebView2Controller *ctrl = (ICoreWebView2Controller *)arg;
    (void)This;
    wv_log( "ctrl_completed hr=0x%08lx ctrl=%p hwnd=%p iswin=%d", (unsigned long)hr, (void *)ctrl, (void *)g_hwnd, g_hwnd ? IsWindow( g_hwnd ) : 0 );
    if( FAILED( hr ) || !ctrl )
    {
        InterlockedExchange( &g_wv_failed, 1 );
        return S_OK;
    }
    g_controller = ctrl;
    {
        typedef ULONG (STDMETHODCALLTYPE *AddRefFn)( void * );
        ( (AddRefFn)ctrl->lpVtbl->addref )( ctrl );
    }
    HRESULT vr = ctrl->lpVtbl->put_IsVisible( ctrl, TRUE );
    wv_log( "put_IsVisible -> 0x%08lx", (unsigned long)vr );
    apply_bounds( );
    RECT rb; BOOL vis = 0;
    ctrl->lpVtbl->get_Bounds( ctrl, &rb );
    ctrl->lpVtbl->get_IsVisible( ctrl, &vis );
    wv_log( "controller bounds=%ld,%ld,%ld,%ld visible=%d", rb.left, rb.top, rb.right, rb.bottom, (int)vis );
    HRESULT gr = ctrl->lpVtbl->get_CoreWebView2( ctrl, &g_webview );
    wv_log( "get_CoreWebView2 -> 0x%08lx wv=%p", (unsigned long)gr, (void *)g_webview );
    if( SUCCEEDED( gr ) && g_webview )
    {
        /* app-like window: no context menu / devtools / browser accelerator keys
         * (Ctrl+W, Ctrl+R, F5 etc. must not steal combinations from the combo input) */
        void *settings = NULL;
        if( SUCCEEDED( g_webview->lpVtbl->get_Settings( g_webview, &settings ) ) && settings )
        {
            const IWVSettingsVtbl *sv = *(const IWVSettingsVtbl * const *)settings;
            typedef HRESULT (STDMETHODCALLTYPE *BoolSetter)( void *, BOOL );
            if( sv->method[ 9 ] )  ( (BoolSetter)sv->method[ 9 ] )( settings, FALSE );   /* idx 12: AreDevToolsEnabled */
            if( sv->method[ 11 ] ) ( (BoolSetter)sv->method[ 11 ] )( settings, FALSE );  /* idx 14: AreDefaultContextMenusEnabled */
            if( sv->method[ 21 ] ) ( (BoolSetter)sv->method[ 21 ] )( settings, FALSE );  /* idx 24: AreBrowserAcceleratorKeysEnabled */
            typedef ULONG (STDMETHODCALLTYPE *RelFn)( void * );
            ( (RelFn)sv->release )( settings );
        }
        HRESULT nr = g_webview->lpVtbl->Navigate( g_webview, g_url_w );
        wv_log( "Navigate -> 0x%08lx", (unsigned long)nr );
    }
    return S_OK;
}

/* ---- Edge/Chrome app-mode fallback (if WebView2 runtime is missing) ---- */
static int spawn_app_window( const char *url )
{
    wchar_t url_w[ 512 ];
    MultiByteToWideChar( CP_UTF8, 0, url, -1, url_w, 512 );
    const wchar_t *cands[ ] = {
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
        L"C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe",
        NULL
    };
    for( int i = 0; cands[ i ]; i++ )
    {
        if( GetFileAttributesW( cands[ i ] ) == INVALID_FILE_ATTRIBUTES ) continue;
        wchar_t cmd[ 1200 ];
        swprintf( cmd, 1200, L"\"%ls\" --app=\"%ls\" --window-size=1500,980 --user-data-dir=\"%ls\\cfgd\\edge-app\"",
                  cands[ i ], url_w, _wgetenv( L"LOCALAPPDATA" ) ? _wgetenv( L"LOCALAPPDATA" ) : L"." );
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        memset( &si, 0, sizeof( si ) );
        si.cb = sizeof( si );
        if( CreateProcessW( NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi ) )
        {
            CloseHandle( pi.hThread );
            CloseHandle( pi.hProcess );
            return 0;
        }
    }
    return -1;
}

/* ---- main window ---- */
static void update_webview_bounds( void )
{
    apply_bounds( );
}

static LRESULT CALLBACK main_wnd_proc( HWND h, UINT m, WPARAM w, LPARAM l )
{
    switch( m )
    {
        case WM_SIZE:
            update_webview_bounds( );
            return 0;
        case WM_DPICHANGED:
        {
            const RECT *pr = (const RECT *)l;
            if( pr )
            {
                SetWindowPos( h, NULL, pr->left, pr->top, pr->right - pr->left, pr->bottom - pr->top,
                              SWP_NOZORDER | SWP_NOACTIVATE );
            }
            update_webview_bounds( );
            return 0;
        }
        case WM_SETFOCUS:
            if( g_controller && g_controller->lpVtbl->pad[ 5 ] )
            {
                /* MoveFocus(index 12) is at pad[5] = 7 + 5 */
                typedef HRESULT (STDMETHODCALLTYPE *MoveFocusFn)( ICoreWebView2Controller *, int );
                ( (MoveFocusFn)g_controller->lpVtbl->pad[ 5 ] )( g_controller, 0 );
            }
            return 0;
        case WM_CLOSE:
            wv_log( "WM_CLOSE" );
            DestroyWindow( h );
            return 0;
        case WM_DESTROY:
            wv_log( "WM_DESTROY" );
            if( g_controller )
            {
                /* Close(index 24) = pad[17] */
                typedef HRESULT (STDMETHODCALLTYPE *CloseFn)( ICoreWebView2Controller * );
                if( g_controller->lpVtbl->pad[ 17 ] ) ( (CloseFn)g_controller->lpVtbl->pad[ 17 ] )( g_controller );
            }
            if( g_stop_flag ) *g_stop_flag = 1;
            PostQuitMessage( 0 );
            return 0;
        default:
            return DefWindowProcW( h, m, w, l );
    }
}

static HWND create_main_window( HINSTANCE hinst )
{
    WNDCLASSEXW wc;
    memset( &wc, 0, sizeof( wc ) );
    wc.cbSize = sizeof( wc );
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = main_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW( NULL, (LPCWSTR)IDC_ARROW );
    wc.hbrBackground = CreateSolidBrush( RGB( 15, 17, 21 ) );
    wc.lpszClassName = MAINWND_CLASS;
    RegisterClassExW( &wc );
    int sw = GetSystemMetrics( SM_CXSCREEN ), sh = GetSystemMetrics( SM_CYSCREEN );
    int ww = 1500, wh = 980;
    if( ww > sw - 40 ) ww = sw - 40;
    if( wh > sh - 80 ) wh = sh - 80;
    return CreateWindowExW( 0, MAINWND_CLASS, APP_TITLE_RU,
                            WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                            ( sw - ww ) / 2, ( sh - wh ) / 2, ww, wh,
                            NULL, NULL, hinst, NULL );
}

/* ---- server worker thread ---- */
typedef struct
{
    const char *bind;
    int port;
    const http_route_t *routes;
    int n_routes;
    void *user;
    volatile int *stop;
    volatile LONG done;
    int rc;
} srv_arg_t;

static DWORD WINAPI server_thread( LPVOID p )
{
    srv_arg_t *a = (srv_arg_t *)p;
    a->rc = http_run( a->bind, a->port, a->routes, a->n_routes, a->user, a->stop );
    InterlockedExchange( &a->done, 1 );
    return 0;
}

int run_desktop_ui( const char *url, const char *bind_addr, int port,
                    const http_route_t *routes, int n_routes, void *user, volatile int *stop )
{
    enable_dpi_awareness( );
    srv_arg_t sa;
    memset( &sa, 0, sizeof( sa ) );
    sa.bind = bind_addr;
    sa.port = port;
    sa.routes = routes;
    sa.n_routes = n_routes;
    sa.user = user;
    sa.stop = stop;

    HANDLE th = CreateThread( NULL, 0, server_thread, &sa, 0, NULL );
    if( !th ) return 2;
    /* wait briefly: if the server thread already finished, the port bind failed */
    for( int i = 0; i < 30 && !sa.done; i++ ) Sleep( 10 );
    if( sa.done )
    {
        WaitForSingleObject( th, 1000 );
        CloseHandle( th );
        return sa.rc == 0 ? 0 : 2;
    }

    MultiByteToWideChar( CP_UTF8, 0, url, -1, g_url_w, 512 );
    g_stop_flag = stop;

    HINSTANCE hinst = GetModuleHandleW( NULL );
    HRESULT co = CoInitializeEx( NULL, COINIT_APARTMENTTHREADED );
    wv_log( "CoInitializeEx -> 0x%08lx", (unsigned long)co );
    g_hwnd = create_main_window( hinst );
    if( !g_hwnd )
    {
        *stop = 1;
        WaitForSingleObject( th, 2000 );
        CloseHandle( th );
        return 2;

    }
    ShowWindow( g_hwnd, SW_SHOWMAXIMIZED );
    UpdateWindow( g_hwnd );

    /* locate WebView2Loader.dll next to cfgd.exe */
    wchar_t exe[ 1024 ];
    GetModuleFileNameW( NULL, exe, 1024 );
    wchar_t *slash = wcsrchr( exe, L'\\' );
    if( slash ) slash[ 1 ] = 0;
    wchar_t loader_path[ 1200 ];
    swprintf( loader_path, 1200, L"%lsWebView2Loader.dll", exe );
    HMODULE loader = LoadLibraryW( loader_path );
    wv_log( "loader path used; module=%p err=%lu", (void *)loader, (unsigned long)GetLastError( ) );
    if( !loader ) loader = LoadLibraryW( L"WebView2Loader.dll" );

    int wv_started = 0;
    if( loader )
    {
        PFN_CreateEnv create_env = (PFN_CreateEnv)(void *)GetProcAddress( loader, "CreateCoreWebView2EnvironmentWithOptions" );
        if( create_env )
        {
            wchar_t data_dir[ 1024 ];
            const wchar_t *lad = _wgetenv( L"LOCALAPPDATA" );
            if( lad && lad[ 0 ] )
                swprintf( data_dir, 1024, L"%ls\\cfgd\\WebView2", lad );
            else
                swprintf( data_dir, 1024, L"%ls\\cfgd\\WebView2", _wgetenv( L"TEMP" ) ? _wgetenv( L"TEMP" ) : L"." );
            HRESULT hr = create_env( NULL, data_dir, NULL, &g_env_handler );
            wv_log( "create_env -> 0x%08lx data_dir=%ls", (unsigned long)hr, data_dir );
            if( SUCCEEDED( hr ) ) wv_started = 1;
        }
    }

    MSG msg;
    if( wv_started )
    {
        wv_log( "enter message loop hwnd=%p", (void *)g_hwnd );
        while( GetMessageW( &msg, NULL, 0, 0 ) > 0 )
        {
            TranslateMessage( &msg );
            DispatchMessageW( &msg );
        }
        wv_log( "message loop ended" );
    }
    else
    {
        /* no WebView2: Edge/Chrome app-mode window (still no browser tab UI) */
        if( spawn_app_window( url ) == 0 )
        {
            /* keep server alive until the app window process is closed: find child process is hard;
             * wait for a WM_CLOSE on our hidden window? We simply keep our window minimized/hidden and
             * let the user close cfgd from tray/console; instead show our own wait window. */
            ShowWindow( g_hwnd, SW_HIDE );
            while( GetMessageW( &msg, NULL, 0, 0 ) > 0 )
            {
                TranslateMessage( &msg );
                DispatchMessageW( &msg );
            }
        }
        else
        {
            wchar_t msg_w[ 700 ];
            swprintf( msg_w, 700, L"WebView2 не найден и Edge/Chrome не найдены.\nОткройте вручную:\n%ls", g_url_w );
            MessageBoxW( g_hwnd, msg_w, L"cfgd", MB_OK | MB_ICONERROR );
        }
    }

    if( !*stop ) *stop = 1;
    if( WaitForSingleObject( th, 20000 ) == WAIT_OBJECT_0 ) CloseHandle( th );
    if( loader ) FreeLibrary( loader );
    if( SUCCEEDED( co ) ) CoUninitialize( );
    return 0;
}
