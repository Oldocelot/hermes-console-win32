/* main.c — Hermes Console: a native desktop client for the local Hermes agent.
 *
 * Layout is declared with Clay (https://github.com/nicbarker/clay) and painted
 * through Clay's Win32 GDI renderer. The agent itself runs as a child process
 * speaking JSON-RPC over stdio.
 *
 * Unity build: everything is compiled as one translation unit, which keeps the
 * renderer's file-scope `inline` definitions linkable under GCC's C99 rules. */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>     /* REFIID etc. — shellapi.h (pulled in by app.h) needs
                          * these even under WIN32_LEAN_AND_MEAN */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>

#include "../vendor/clay_renderer_gdi.c"

#define CLAY_IMPLEMENTATION
#include "../vendor/clay.h"

#include "app.h"
#include "ui.h"
/* Avatar pop-out (F8). Bottom-bar hint chip lives in ui.h (owned by the UI
 * workstream) — add an 'F8 AVATAR' chip there when that file is next open. */
#include "avatar.h"

#define WND_CLASS  L"HermesConsoleWindow"
#define TIMER_TICK 1
#define TICK_MS    30

static App      g_app;
static HFONT    g_fonts[F_COUNT];
static HWND     g_hwnd;
static int      g_debugMode;
static WCHAR    g_pendingSurrogate;
static float    g_dpiScale = 1.0f;

/* ------------------------------------------------------------------ fonts */

static HFONT make_font(const char *family, int pixelHeight, int weight) {
    int h = -(int)(pixelHeight * g_dpiScale + 0.5f);
    return CreateFontA(h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, family);
}

static void create_fonts(void) {
    /* Consolas ships with every supported Windows and carries the terminal
     * feel the interface is going for. Courier New is the safety net. */
    const char *face = "Consolas";
    HDC dc = GetDC(NULL);
    if (dc) {
        HFONT probe = make_font(face, 15, FW_NORMAL);
        HFONT prev = (HFONT)SelectObject(dc, probe);
        char actual[64] = { 0 };
        GetTextFaceA(dc, sizeof(actual), actual);
        SelectObject(dc, prev);
        DeleteObject(probe);
        ReleaseDC(NULL, dc);
        if (_stricmp(actual, face) != 0) face = "Courier New";
    }

    g_fonts[F_BODY]       = make_font(face, 15, FW_NORMAL);
    g_fonts[F_BOLD]       = make_font(face, 15, FW_BOLD);
    g_fonts[F_SMALL]      = make_font(face, 12, FW_NORMAL);
    g_fonts[F_SMALL_BOLD] = make_font(face, 12, FW_BOLD);
    g_fonts[F_TITLE]      = make_font(face, 21, FW_BOLD);
    g_fonts[F_MONO]       = make_font(face, 13, FW_NORMAL);
}

/* ------------------------------------------------------------ CRT overlay */

/* Full-size premultiplied DIB holding the scanline pattern, composited 1:1.
 *
 * An earlier version stored a single-pixel-wide column and let AlphaBlend
 * stretch it across the window. That is much cheaper, but GDI does not blend a
 * stretched per-pixel-alpha source faithfully — it crushed every colour to
 * roughly a sixth of its value. Blitting at 1:1 is the only reliable form, so
 * the surface is built at window size and rebuilt only on resize. */
static HDC     g_scanDC;
static HBITMAP g_scanBmp;
static int     g_scanW, g_scanH;

static void build_scanlines(int width, int height) {
    if (g_scanDC && g_scanW == width && g_scanH == height) return;
    if (g_scanBmp) { DeleteObject(g_scanBmp); g_scanBmp = NULL; }
    if (g_scanDC)  { DeleteDC(g_scanDC);      g_scanDC = NULL; }
    g_scanW = g_scanH = 0;
    if (width <= 0 || height <= 0) return;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = width;
    bi.bmiHeader.biHeight      = -height;      /* top-down */
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    HDC screen = GetDC(NULL);
    g_scanDC  = CreateCompatibleDC(screen);
    g_scanBmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, screen);
    if (!g_scanDC || !g_scanBmp || !bits) return;

    SelectObject(g_scanDC, g_scanBmp);

    /* Every third row is dimmed. The overlay is pure black, so with
     * premultiplied alpha the colour channels stay zero and only alpha
     * carries the effect. */
    unsigned char *px = (unsigned char *)bits;
    for (int y = 0; y < height; y++) {
        unsigned char alpha = (y % 3 == 0) ? 30 : 0;
        unsigned char *row = px + (size_t)y * (size_t)width * 4;
        for (int x = 0; x < width; x++) {
            row[x * 4 + 0] = 0;   /* B */
            row[x * 4 + 1] = 0;   /* G */
            row[x * 4 + 2] = 0;   /* R */
            row[x * 4 + 3] = alpha;
        }
    }
    g_scanW = width;
    g_scanH = height;
}

static void crt_overlay(HDC hdc, int width, int height) {
    /* SETTINGS: the scanline pass is a live toggle — the hook stays installed
     * and simply becomes a no-op when CRT SCANLINES is switched off. */
    if (!g_app.uiSettings.crtOverlay) return;
    build_scanlines(width, height);
    if (!g_scanDC) return;

    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    AlphaBlend(hdc, 0, 0, width, height, g_scanDC, 0, 0, width, height, bf);

    /* A hot line along the very top edge, like a CRT's first scan. */
    RECT top = { 0, 0, width, 1 };
    HBRUSH glow = CreateSolidBrush(RGB(10, 40, 15));
    FillRect(hdc, &top, glow);
    DeleteObject(glow);
}

/* ------------------------------------------------------------------ input */

static void paste_clipboard(App *a) {
    if (!OpenClipboard(g_hwnd)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        WCHAR *w = (WCHAR *)GlobalLock(h);
        if (w) {
            int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
            if (n > 1) {
                char *utf8 = (char *)malloc((size_t)n);
                if (utf8) {
                    WideCharToMultiByte(CP_UTF8, 0, w, -1, utf8, n, NULL, NULL);
                    /* Strip CR so pasted text does not carry Windows line ends
                     * into the prompt. n - 1 to omit null terminator from length */
                    int len = n - 1;
                    for (int i = 0; i < len; i++) if (utf8[i] == '\r') utf8[i] = ' ';
                    a->caret = str_insert(&a->composer, a->caret, utf8, len);
                    free(utf8);
                }
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
}

/* Resolves a click against the previous frame's layout. */
static void handle_click(App *a) {
    if (a->showHelp) { a->showHelp = 0; return; }
}

static void on_char(App *a, WCHAR unit) {
    /* Reassemble surrogate pairs before converting to UTF-8. */
    WCHAR pair[2];
    int count = 1;
    if (unit >= 0xD800 && unit <= 0xDBFF) { g_pendingSurrogate = unit; return; }
    if (unit >= 0xDC00 && unit <= 0xDFFF && g_pendingSurrogate) {
        pair[0] = g_pendingSurrogate;
        pair[1] = unit;
        count = 2;
        g_pendingSurrogate = 0;
    } else {
        pair[0] = unit;
        g_pendingSurrogate = 0;
    }

    char utf8[8];
    int n = WideCharToMultiByte(CP_UTF8, 0, pair, count, utf8, sizeof(utf8), NULL, NULL);
    if (n > 0) {
        if (a->interactivePending) app_interactive_insert(a, utf8, n);
        else a->caret = str_insert(&a->composer, a->caret, utf8, n);
    }
}

/* Moves the caret one UTF-8 sequence left/right. */
static int caret_step(Str *s, int at, int dir) {
    if (dir < 0) {
        if (at <= 0) return 0;
        at--;
        while (at > 0 && ((unsigned char)s->data[at] & 0xC0) == 0x80) at--;
        return at;
    }
    if (at >= s->len) return s->len;
    at++;
    while (at < s->len && ((unsigned char)s->data[at] & 0xC0) == 0x80) at++;
    return at;
}

/* --------------------------------------------------------------- wndproc */

/* Maps App state to an avatar expression once per tick. Streaming with fresh
 * deltas reads as talking; a turn that just finished earns a short HAPPY
 * beat before settling back to IDLE. Also drives speaking avatar override
 * and the SUBNET strip in avatar.h. */
static void drive_avatar(App *a) {
    static int      prevStreaming;
    static unsigned laughUntil;
    static unsigned angryUntil;
    int expr;
    int lookDir = -1;

    /* Sync main avatar selection from user manual cycling in avatar window. */
    a->mainAvatarIdx = avatar_get_cast();

    /* Speaking avatar override: while streaming or a turn is active, use
     * a->speakingAvatar; otherwise release override (-1). */
    if (a->streaming && a->speakingAvatar >= 0) {
        avatar_set_speaking(a->speakingAvatar);
    } else {
        avatar_set_speaking(-1);
    }

    /* Subnet strip: update count + active mask for subagent indicator LED squares */
    {
        unsigned mask = 0;
        int count = a->subagentCount > 6 ? 6 : a->subagentCount;
        for (int i = 0; i < count; i++) {
            if (a->subagents[i].active) mask |= (1u << i);
        }
        avatar_set_subnet(count, mask);
    }

    /* Update memory file count on avatar plate */
    avatar_set_memory_count(a->memoryCount);

    /* Check for active or recent file / memory scanning or viewing */
    int isFileMemAction = 0;
    if (a->agentActivityCount > 0) {
        AgentActivity *lastAct = &a->agentActivity[a->agentActivityCount - 1];
        if (strcmp(lastAct->action, "FILE_PREVIEW") == 0 ||
            strcmp(lastAct->action, "FILE_VIEW") == 0 ||
            strcmp(lastAct->action, "MODULE_MEMORY") == 0 ||
            strcmp(lastAct->action, "MEMORY_OPEN") == 0 ||
            strstr(lastAct->action, "FILE") != NULL ||
            strstr(lastAct->action, "READ") != NULL ||
            strstr(lastAct->action, "SEARCH") != NULL) {
            isFileMemAction = 1;
        }
    }
    if (a->centerTab == CTAB_FILES || a->railTab == UI_TAB_FILES || a->selectedFileName[0] != '\0') {
        isFileMemAction = 1;
    }
    if (a->streaming && a->blockCount > 0) {
        for (int i = a->blockCount - 1; i >= 0; i--) {
            if (a->blocks[i].kind == BLK_TOOL && !a->blocks[i].done) {
                const char *t = a->blocks[i].title;
                if (strstr(t, "file") || strstr(t, "read") || strstr(t, "search") ||
                    strstr(t, "view") || strstr(t, "memory") || strstr(t, "dir")) {
                    isFileMemAction = 1;
                }
                break;
            }
        }
    }

    if (a->streaming == 0 && prevStreaming) {
        if (a->failed) {
            angryUntil = a->frame + 90;           /* ~3 s of anger on failure/interrupt */
        } else {
            laughUntil = a->frame + 60;           /* ~2 s of laugh on green build / success completion */
        }
    }
    prevStreaming = a->streaming;

    if (a->failed || a->frame < angryUntil)            expr = AVX_ANGRY;
    else if (!a->connected)                            expr = AVX_SAD;
    else if (a->approvalPending)                       expr = AVX_SURPRISED;
    else if (a->streaming && a->thinking[0]) {
        expr = AVX_THINK;
        lookDir = 7; /* NW pupil look direction for reasoning/thinking */
    }
    else if (a->streaming && a->frame - a->lastFrameAt < 30) expr = AVX_TALK;
    else if (a->streaming)                             expr = AVX_THINK;
    else if (a->frame < laughUntil)                    expr = AVX_HAPPY;
    else                                               expr = AVX_IDLE;

    /* Override look direction for file / memory scanning (gaze toward file/memory list direction SE) */
    if (isFileMemAction && (expr == AVX_IDLE || expr == AVX_THINK || expr == AVX_TALK)) {
        lookDir = 3; /* SE */
    }

    avatar_notify_state(expr);
    avatar_look_dir(lookDir);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    App *a = &g_app;

    switch (msg) {
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    case WM_SIZE: {
        RECT rc;
        if (GetClientRect(hwnd, &rc))
            Clay_SetLayoutDimensions((Clay_Dimensions){
                .width  = (float)(rc.right - rc.left),
                .height = (float)(rc.bottom - rc.top) });
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lp;
        mmi->ptMinTrackSize.x = (LONG)(900 * g_dpiScale);
        mmi->ptMinTrackSize.y = (LONG)(560 * g_dpiScale);
        return 0;
    }

    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
        Clay_SetPointerState((Clay_Vector2){ (float)GET_X_LPARAM(lp),
                                             (float)GET_Y_LPARAM(lp) },
                             (wp & MK_LBUTTON) != 0);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;

    case WM_LBUTTONUP:
        Clay_SetPointerState((Clay_Vector2){ (float)GET_X_LPARAM(lp),
                                             (float)GET_Y_LPARAM(lp) }, false);
        handle_click(a);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;

    case WM_MOUSEWHEEL: {
        float delta = (float)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
        /* Scrolling up is an explicit request to stop following the tail;
         * ui_build re-arms following once the view returns to the bottom. */
        if (delta > 0) a->followBottom = 0;
        Clay_UpdateScrollContainers(true,
            (Clay_Vector2){ 0, delta * 48.0f }, (float)TICK_MS / 1000.0f);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_CHAR:
        /* Ignore control characters like \r, \n, \b, \033, \t, paste (\x16) handled in WM_KEYDOWN */
        if (wp >= 32) on_char(a, (WCHAR)wp);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;

    case WM_KEYDOWN: {
        int ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        int shift = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;

        /* Blocking input owns every editing key. Nothing reaches composer,
         * history, shortcuts, or transcript while this overlay is active. */
        if (a->interactivePending) {
            if (wp == VK_ESCAPE) app_interactive_cancel(a);
            else if (wp == VK_RETURN) app_interactive_respond(a, NULL);
            else if (wp == VK_BACK) app_interactive_backspace(a);
            else if (a->interactiveKind == INTERACTIVE_CLARIFY &&
                     wp >= '1' && wp <= '4') {
                int choice = (int)(wp - '1');
                if (choice < a->interactiveChoiceCount)
                    app_interactive_respond(a, a->interactiveChoices[choice]);
            }
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }

        /* Avatar Look Direction: Numpad 1..8 or Ctrl+Arrows change avatar look direction (0..7) */
        if (wp >= VK_NUMPAD1 && wp <= VK_NUMPAD8) {
            avatar_look_dir((int)(wp - VK_NUMPAD1));
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (wp == VK_NUMPAD0 || wp == VK_NUMPAD5 || wp == VK_CLEAR) {
            avatar_look_dir(-1);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (ctrl) {
            if (wp == VK_UP) {
                avatar_look_dir(shift ? 1 : 0); /* 0=N, 1=NE */
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (wp == VK_RIGHT) {
                avatar_look_dir(shift ? 3 : 2); /* 2=E, 3=SE */
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (wp == VK_DOWN) {
                avatar_look_dir(shift ? 5 : 4); /* 4=S, 5=SW */
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (wp == VK_LEFT) {
                avatar_look_dir(shift ? 7 : 6); /* 6=W, 7=NW */
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
        }

        /* F8 toggles the avatar pop-out regardless of gateway/approval state. */
        if (wp == VK_F8) {
            avatar_toggle((HINSTANCE)GetWindowLongPtrW(hwnd, GWLP_HINSTANCE), hwnd);
            return 0;
        }

        /* With no live gateway the only useful action is reconnecting. */
        if (a->failed && !a->connected) {
            if (wp == 'R' || wp == VK_RETURN) app_reconnect(a);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }

        /* An open approval owns the keyboard until it is answered. */
        if (a->approvalPending) {
            if (wp >= '1' && wp <= '4') app_answer_approval(a, (int)wp - '1');
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }

        switch (wp) {
        case VK_RETURN:
            if (shift) { a->caret = str_insert(&a->composer, a->caret, "\n", 1); }
            else       { app_submit(a); }
            break;
        case VK_BACK:
            a->caret = str_backspace(&a->composer, a->caret);
            break;
        case VK_DELETE: {
            int next = caret_step(&a->composer, a->caret, +1);
            if (next > a->caret) str_backspace(&a->composer, next);
            break;
        }
        case VK_LEFT:  a->caret = caret_step(&a->composer, a->caret, -1); break;
        case VK_RIGHT: a->caret = caret_step(&a->composer, a->caret, +1); break;
        case VK_HOME:  a->caret = 0; break;
        case VK_END:   a->caret = a->composer.len; break;
        case VK_TAB:   a->caret = str_insert(&a->composer, a->caret, "    ", 4); break;

        case VK_UP:
            if (ctrl) {
                app_history_prev(a);
            } else {
                a->followBottom = 0;
                Clay_UpdateScrollContainers(true, (Clay_Vector2){ 0, 60 },
                                            (float)TICK_MS / 1000.0f);
            }
            break;
        case VK_DOWN:
            if (ctrl) {
                app_history_next(a);
            } else {
                Clay_UpdateScrollContainers(true, (Clay_Vector2){ 0, -60 },
                                            (float)TICK_MS / 1000.0f);
            }
            break;
        case VK_PRIOR:
            a->followBottom = 0;
            Clay_UpdateScrollContainers(true, (Clay_Vector2){ 0, 320 },
                                        (float)TICK_MS / 1000.0f);
            break;
        case VK_NEXT:
            Clay_UpdateScrollContainers(true, (Clay_Vector2){ 0, -320 },
                                        (float)TICK_MS / 1000.0f);
            break;

        case VK_ESCAPE:
            if (a->showModelPicker)          a->showModelPicker = 0;
            else if (a->activeModule != MOD_NONE) app_module_close(a);
            else if (a->showHelp)            a->showHelp = 0;
            else                             app_interrupt(a);
            break;

        case VK_F1: app_fkey_press(a, 1); break;
        case VK_F2: app_fkey_press(a, 2); break;
        case VK_F3: app_fkey_press(a, 3); break;
        case VK_F4: app_fkey_press(a, 4); break;
        case VK_F5: app_fkey_press(a, 5); break;
        case VK_F6: app_fkey_press(a, 6); break;
        case VK_F7: app_fkey_press(a, 7); break;
        case VK_F12: g_debugMode = !g_debugMode; Clay_SetDebugModeEnabled(g_debugMode); break;

        case 'N': if (ctrl) app_new_session(a); break;
        case 'L': if (ctrl) app_clear_transcript(a); break;
        case 'V': if (ctrl) paste_clipboard(a); break;
        default: break;
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_TIMER:
        if (wp == TIMER_TICK) {
            int wasStreaming = a->streaming;
            a->frame++;
            int dirty = app_pump(a);
            drive_avatar(a);
            /* Turn-complete attention pulse: if the console is behind another
             * window, flash its taskbar button without stealing focus. The
             * transcript skull and avatar expression remain the in-app cues. */
            if (wasStreaming && !a->streaming && GetForegroundWindow() != hwnd) {
                FLASHWINFO fw;
                memset(&fw, 0, sizeof(fw));
                fw.cbSize = sizeof(fw);
                fw.hwnd = hwnd;
                fw.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
                fw.uCount = 3;
                fw.dwTimeout = 0;
                FlashWindowEx(&fw);
            }
            /* SETTINGS: AUTO-OPEN AVATAR — pop the puppet window the moment a
             * session first links up (0 -> 1 transition only). */
            {
                static int prevConnected;
                if (a->connected && !prevConnected &&
                    a->uiSettings.avatarAutoOpen && !avatar_is_open()) {
                    avatar_toggle((HINSTANCE)GetWindowLongPtrW(hwnd, GWLP_HINSTANCE), hwnd);
                }
                prevConnected = a->connected;
            }
            /* Repaint on new data, while a turn streams, or on a caret blink
             * boundary — otherwise the window sits idle and costs nothing. */
            if (dirty || a->streaming || (a->frame % 15) == 0)
                InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;

    case WM_ERASEBKGND:
        return 1;              /* the renderer paints every pixel */

    case WM_PAINT: {
        Clay_RenderCommandArray cmds = ui_build(&g_app, (float)TICK_MS / 1000.0f);
        Clay_Win32_Render(hwnd, cmds, g_fonts);
        return 0;
    }

    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

/* -------------------------------------------------------------- clay glue */

static void on_clay_error(Clay_ErrorData e) {
    char msg[512];
    _snprintf(msg, sizeof(msg), "Clay: %.*s",
              (int)e.errorText.length, e.errorText.chars);
    msg[sizeof(msg) - 1] = '\0';
    OutputDebugStringA(msg);
}

/* ------------------------------------------------------------------- main */

int APIENTRY WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmdLine, int nShow) {
    (void)hPrev; (void)cmdLine;

    HDC screen = GetDC(NULL);
    if (screen) {
        g_dpiScale = (float)GetDeviceCaps(screen, LOGPIXELSY) / 96.0f;
        ReleaseDC(NULL, screen);
    }
    if (g_dpiScale < 1.0f) g_dpiScale = 1.0f;

    memset(&g_app, 0, sizeof(g_app));
    g_app.nextRid = 1;
    g_app.followBottom = 1;
    g_app.autoRevives = 1;
    g_app.fKeyStates.approvalsOn = 1;
    g_app.fKeyStates.openRouterStatus = 1;
    app_ui_settings_init(&g_app);   /* interface toggles must hold their defaults from frame 0 */
    app__copy(g_app.modelName, sizeof(g_app.modelName), "GPT-5.6 HIGH");
    app_init_workspace_files(&g_app);
    app_update_clock(&g_app);
    app_add_activity(&g_app, "SYSTEM_INIT", "Hermes Console Initialized", 0);
    app_begin_turn(&g_app);
    strcpy(g_app.status, "starting gateway...");
    strcpy(g_app.sessionTitle, "");

    create_fonts();

    uint32_t needed = (uint32_t)Clay_MinMemorySize();
    void *arenaMem = malloc(needed);
    if (!arenaMem) return 1;
    Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(needed, arenaMem);

    int startW = (int)(1280 * g_dpiScale), startH = (int)(820 * g_dpiScale);
    Clay_Initialize(arena,
                    (Clay_Dimensions){ (float)startW, (float)startH },
                    (Clay_ErrorHandler){ on_clay_error, NULL });
    Clay_SetMeasureTextFunction(Clay_Win32_MeasureText, g_fonts);
    Clay_Win32_SetRendererFlags(CLAYGDI_RF_ALPHABLEND | CLAYGDI_RF_SMOOTHCORNERS);
    /* HERMES_NO_CRT=1 disables the scanline pass (useful on low-end displays,
     * and as an A/B switch when tuning the palette). */
    if (!getenv("HERMES_NO_CRT")) Clay_Win32_PostRenderHook = crt_overlay;

    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.hInstance     = hInst;
    wc.lpszClassName = WND_CLASS;
    wc.lpfnWndProc   = WndProc;
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.hIcon         = LoadIcon(NULL, IDI_APPLICATION);
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    if (!RegisterClassW(&wc)) return 1;

    RECT rc = { 0, 0, startW, startH };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);

    g_hwnd = CreateWindowW(WND_CLASS, L"Hermes Console",
                           WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           rc.right - rc.left, rc.bottom - rc.top,
                           NULL, NULL, hInst, NULL);
    if (!g_hwnd) return 1;

    if (!gw_start(&g_app.gw)) {
        g_app.failed = 1;
        _snprintf(g_app.status, sizeof(g_app.status), "%s", g_app.gw.lastError);
        g_app.status[sizeof(g_app.status) - 1] = '\0';
    }

    SetTimer(g_hwnd, TIMER_TICK, TICK_MS, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(g_hwnd, TIMER_TICK);
    avatar_destroy();
    gw_stop(&g_app.gw);
    for (int i = 0; i < F_COUNT; i++) if (g_fonts[i]) DeleteObject(g_fonts[i]);
    if (g_scanBmp) DeleteObject(g_scanBmp);
    if (g_scanDC)  DeleteDC(g_scanDC);

    return (int)msg.wParam;
}
