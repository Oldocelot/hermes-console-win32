/* avatar.h — pop-out puppet window for the Hermes agent cast.
 *
 * A small always-available companion window (~340x400) that renders an
 * animated 2D face for the active agent in the same green-phosphor CRT style
 * as the console. Double-buffered pure-GDI painting: void background, faint
 * scanlines, the character face (drawn by AVATAR_CAST[idx].draw from
 * avatar_cast.h), and a name plate with an expression LED.
 *
 * Unity build: included by main.c only. Owns its own window class, wndproc
 * and 33 ms animation timer. main.c drives it through four calls:
 *   avatar_toggle()        — F8: create/show/hide
 *   avatar_is_open()
 *   avatar_set_agent(idx)  — switch cast member 0..5
 *   avatar_notify_state(x) — map App state to an AvatarExpression
 *   avatar_destroy()       — teardown on app exit
 */
#ifndef HERMES_AVATAR_H
#define HERMES_AVATAR_H

#include "avatar_cast.h"

#ifndef CLEARTYPE_QUALITY               /* older SDK headers gate this on WINVER */
#define CLEARTYPE_QUALITY 5
#endif

#define AV_WND_CLASS   L"HermesAvatarWindow"
#define AV_CLIENT_W    340
#define AV_CLIENT_H    400
#define AV_TIMER_ID    77
#define AV_TIMER_MS    33
#define AV_PLATE_H     56

/* palette (matches theme.h phosphor rationing: green primary, amber think,
 * red failure) */
#define AV_C_VOID      RGB(4, 12, 6)
#define AV_C_SCAN      RGB(8, 20, 10)
#define AV_C_BRIGHT    RGB(57, 255, 136)
#define AV_C_DIM       RGB(28, 110, 58)
#define AV_C_PLATE     RGB(6, 18, 9)
#define AV_C_AMBER     RGB(255, 176, 32)
#define AV_C_RED       RGB(255, 64, 64)
#define AV_C_LED_IDLE  RGB(20, 150, 75)
#define AV_C_LED_SLEEP RGB(12, 60, 30)

typedef struct {
    HWND        hwnd;
    int         castIdx;        /* 0..AVATAR_COUNT-1 — manual/main selection */
    int         speakIdx;       /* cast currently speaking, or -1 = none     */
    int         subnetCount;    /* registered subagents (0..6)               */
    unsigned    subnetMask;     /* bit i lit green when subagent i is active */
    int         memCount;       /* memory file count                         */
    int         lookDir;        /* -1 = auto, 0..7 = forced look angle N..NW */
    AvatarPose  pose;
    /* animation targets / bookkeeping */
    float       pupilTX, pupilTY;
    float       browT, mouthT;
    unsigned    nextBlinkAt;    /* frame when the next blink starts */
    int         blinkPhase;     /* >0: frames left in the current blink */
    int         shakeFrames;    /* ERROR: horizontal jitter countdown */
    int         visible;
    int         classRegistered;
    HFONT       fontName, fontSmall;
} AvatarWin;

static AvatarWin g_avatar = { .speakIdx = -1, .lookDir = -1, .memCount = -1 };

#if defined(__GNUC__)
#define AV_API static __attribute__((unused))
#else
#define AV_API static
#endif

AV_API void avatar_look_dir(int dir);
static void avatar_notify_state(int expression);

/* The face actually on screen: a speaking subagent overrides the manually
 * cycled cast until the turn ends and main.c clears the override. */
static int avatar__display_idx(void) {
    int idx = (g_avatar.speakIdx >= 0) ? g_avatar.speakIdx : g_avatar.castIdx;
    if (idx < 0) idx = 0;
    if (idx >= AVATAR_COUNT) idx = AVATAR_COUNT - 1;
    return idx;
}

/* --------------------------------------------------------------- helpers */

/* Cheap deterministic hash — Knuth multiplicative. Gives per-frame noise
 * without dragging rand() state around. */
static unsigned avatar__hash(unsigned x) {
    x *= 2654435761u;
    x ^= x >> 16;
    return x;
}

static float avatar__hash01(unsigned x) {
    return (float)(avatar__hash(x) & 0xFFFF) / 65535.0f;
}

static void avatar__set_caption(void) {
    const AvatarDef *d = &AVATAR_CAST[avatar__display_idx()];
    char cap[128];
    _snprintf(cap, sizeof(cap), "%s \xE2\x80\x94 %s", d->name, d->role);
    cap[sizeof(cap) - 1] = '\0';
    if (g_avatar.hwnd) {
        WCHAR wcap[128];
        MultiByteToWideChar(CP_UTF8, 0, cap, -1, wcap, 128);
        SetWindowTextW(g_avatar.hwnd, wcap);
    }
}

static void avatar__cycle(int dir) {
    g_avatar.castIdx = (g_avatar.castIdx + dir + AVATAR_COUNT) % AVATAR_COUNT;
    avatar__set_caption();
    if (g_avatar.hwnd) InvalidateRect(g_avatar.hwnd, NULL, FALSE);
}

/* 8-directional pupil look target table: N, NE, E, SE, S, SW, W, NW */
static const float AV_LOOK_TABLE[8][2] = {
    {  0.0f, -0.8f },  /* 0: N  */
    {  0.7f, -0.7f },  /* 1: NE */
    {  0.8f,  0.0f },  /* 2: E  */
    {  0.7f,  0.7f },  /* 3: SE */
    {  0.0f,  0.8f },  /* 4: S  */
    { -0.7f,  0.7f },  /* 5: SW */
    { -0.8f,  0.0f },  /* 6: W  */
    { -0.7f, -0.7f }   /* 7: NW */
};

/* ------------------------------------------------------------- animation */

static void avatar__step(void) {
    AvatarPose *p = &g_avatar.pose;
    p->frame++;

    /* -- blink scheduling: random gap of 2-5 s (60-150 frames @30fps), ramp
     *    0->1->0 across ~5 frames. SLEEP and ERROR override below. */
    if (g_avatar.nextBlinkAt == 0)
        g_avatar.nextBlinkAt = p->frame + 60 + (avatar__hash(p->frame + 17) % 90);
    if (g_avatar.blinkPhase == 0 && p->frame >= g_avatar.nextBlinkAt) {
        g_avatar.blinkPhase = 5;
        g_avatar.nextBlinkAt = p->frame + 60 + (avatar__hash(p->frame) % 90);
    }
    if (g_avatar.blinkPhase > 0) {
        /* phase 5,4,3,2,1 -> blink 0.4, 0.8, 1.0, 0.8, 0.4 */
        static const float ramp[6] = { 0.0f, 0.4f, 0.8f, 1.0f, 0.8f, 0.4f };
        p->blink = ramp[g_avatar.blinkPhase];
        g_avatar.blinkPhase--;
    } else {
        p->blink = 0.0f;
    }

    /* -- per-expression behaviour */
    g_avatar.mouthT = 0.0f;
    g_avatar.browT  = 0.0f;
    switch (p->expression) {
    case AVX_SLEEP:
        p->blink = 1.0f;                     /* eyes shut, no blink cycle */
        g_avatar.blinkPhase = 0;
        g_avatar.pupilTX = 0.0f;
        g_avatar.pupilTY = 0.3f;
        break;
    case AVX_THINK:
        /* look up-left with a slow wander */
        g_avatar.pupilTX = -0.6f + 0.25f * (float)sin((double)p->frame * 0.045);
        g_avatar.pupilTY = -0.5f + 0.20f * (float)cos((double)p->frame * 0.031);
        g_avatar.browT   = 0.4f;
        break;
    case AVX_TALK:
        /* lip flap: pseudo-random open amount every 2 frames */
        g_avatar.mouthT = avatar__hash01(p->frame / 2u);
        g_avatar.pupilTX = 0.0f;
        g_avatar.pupilTY = 0.0f;
        break;
    case AVX_HAPPY:
        g_avatar.browT   = 1.0f;
        g_avatar.mouthT  = 0.35f;
        g_avatar.pupilTX = 0.0f;
        g_avatar.pupilTY = -0.15f;
        break;
    case AVX_LAUGH:
        p->blink = 0.45f;                    /* eyes squinted/curved */
        g_avatar.blinkPhase = 0;
        g_avatar.browT   = 0.8f;
        g_avatar.mouthT  = 0.6f + 0.25f * (float)sin((double)p->frame * 0.35); /* wide mouth open with bounce animation */
        g_avatar.pupilTX = 0.0f;
        g_avatar.pupilTY = -0.1f;
        break;
    case AVX_SAD:
        p->blink = 0.25f;                    /* droopy eyes */
        g_avatar.browT   = -0.6f;            /* inner brows raised up */
        g_avatar.mouthT  = -0.4f;            /* mouth curved down */
        g_avatar.pupilTX = 0.0f;
        g_avatar.pupilTY = 0.35f;
        break;
    case AVX_ANGRY:
        p->blink = 0.2f;                     /* tight narrow eyes */
        g_avatar.browT   = -1.0f;            /* sharp V-shaped brows */
        g_avatar.mouthT  = 0.0f;             /* clenched teeth/thin line mouth */
        g_avatar.pupilTX = 0.0f;
        g_avatar.pupilTY = 0.0f;
        break;
    case AVX_SURPRISED:
        p->blink = 0.0f;                     /* wide eyes */
        g_avatar.blinkPhase = 0;
        g_avatar.browT   = 1.0f;             /* high brows */
        g_avatar.mouthT  = 0.7f;             /* open 'O' mouth */
        g_avatar.pupilTX = 0.0f;
        g_avatar.pupilTY = 0.0f;
        break;
    case AVX_ERROR:
        p->blink = 0.0f;                     /* eyes wide */
        g_avatar.blinkPhase = 0;
        g_avatar.browT   = -1.0f;
        g_avatar.pupilTX = 0.0f;
        g_avatar.pupilTY = 0.0f;
        break;
    case AVX_IDLE:
    default: {
        /* occasional glance: every ~3 s pick a small random look target,
         * drifting back to center between glances */
        unsigned slot = p->frame / 90u;
        if ((avatar__hash(slot) & 3u) == 0u) {   /* 1-in-4 slots glance */
            g_avatar.pupilTX = avatar__hash01(slot * 7u + 1u) * 1.4f - 0.7f;
            g_avatar.pupilTY = avatar__hash01(slot * 13u + 5u) * 0.8f - 0.4f;
        } else {
            g_avatar.pupilTX = 0.0f;
            g_avatar.pupilTY = 0.0f;
        }
        break;
    }
    }

    /* Forced 8-direction look angle override (dirs 0..7) */
    if (g_avatar.lookDir >= 0 && g_avatar.lookDir <= 7) {
        g_avatar.pupilTX = AV_LOOK_TABLE[g_avatar.lookDir][0];
        g_avatar.pupilTY = AV_LOOK_TABLE[g_avatar.lookDir][1];
    }

    /* -- ease pose toward targets */
    p->pupilX += (g_avatar.pupilTX - p->pupilX) * 0.2f;
    p->pupilY += (g_avatar.pupilTY - p->pupilY) * 0.2f;
    p->browRaise += (g_avatar.browT - p->browRaise) * 0.25f;
    if (p->expression == AVX_TALK)
        p->mouth = g_avatar.mouthT;          /* flap is instant, not eased */
    else
        p->mouth += (g_avatar.mouthT - p->mouth) * 0.3f;

    if (g_avatar.shakeFrames > 0) g_avatar.shakeFrames--;
}

/* --------------------------------------------------------------- painting */

static void avatar__paint(HDC dc, RECT client) {
    int w = client.right - client.left;
    int h = client.bottom - client.top;
    const AvatarDef *def = &AVATAR_CAST[avatar__display_idx()];
    const AvatarPose *p = &g_avatar.pose;

    /* background */
    HBRUSH voidBrush = CreateSolidBrush(AV_C_VOID);
    FillRect(dc, &client, voidBrush);
    DeleteObject(voidBrush);

    /* face region (everything above the name plate) */
    RECT face = { 0, 0, w, h - AV_PLATE_H };

    /* ERROR shake: jitter the face rect horizontally for ~20 frames.
     * SLEEP bob: slow vertical drift. */
    if (g_avatar.shakeFrames > 0) {
        int dx = ((int)(avatar__hash(p->frame) & 4u) - 2);
        face.left += dx; face.right += dx;
    } else if (p->expression == AVX_SLEEP) {
        int dy = (int)(4.0 * sin((double)p->frame * 0.05));
        face.top += dy; face.bottom += dy;
    }

    def->draw(dc, face, p);

    /* faint scanlines every 3 px over the whole client (face included) */
    {
        HPEN scan = CreatePen(PS_SOLID, 1, AV_C_SCAN);
        HPEN oldP = (HPEN)SelectObject(dc, scan);
        int prevRop = SetROP2(dc, R2_COPYPEN);
        for (int y = 0; y < h; y += 3) {
            MoveToEx(dc, 0, y, NULL);
            LineTo(dc, w, y);
        }
        SetROP2(dc, prevRop);
        SelectObject(dc, oldP);
        DeleteObject(scan);
    }

    /* cast counter, top-right: "3/6" */
    {
        char num[16];
        _snprintf(num, sizeof(num), "%d/%d", avatar__display_idx() + 1, AVATAR_COUNT);
        num[sizeof(num) - 1] = '\0';
        int oldMode = SetBkMode(dc, TRANSPARENT);
        COLORREF oldCol = SetTextColor(dc, AV_C_DIM);
        HFONT oldF = (HFONT)SelectObject(dc, g_avatar.fontSmall);
        SIZE sz;
        GetTextExtentPoint32A(dc, num, (int)strlen(num), &sz);
        TextOutA(dc, w - sz.cx - 8, 6, num, (int)strlen(num));
        SelectObject(dc, oldF);
        SetTextColor(dc, oldCol);
        SetBkMode(dc, oldMode);
    }

    /* name plate bar */
    {
        RECT plate = { 0, h - AV_PLATE_H, w, h };
        HBRUSH plateBrush = CreateSolidBrush(AV_C_PLATE);
        FillRect(dc, &plate, plateBrush);
        DeleteObject(plateBrush);

        /* top border line */
        HPEN border = CreatePen(PS_SOLID, 1, AV_C_DIM);
        HPEN oldP = (HPEN)SelectObject(dc, border);
        MoveToEx(dc, 0, plate.top, NULL);
        LineTo(dc, w, plate.top);
        SelectObject(dc, oldP);
        DeleteObject(border);

        int oldMode = SetBkMode(dc, TRANSPARENT);

        /* expression status LED */
        COLORREF led;
        switch (p->expression) {
        case AVX_TALK:      led = AV_C_BRIGHT;        break;
        case AVX_HAPPY:     led = AV_C_BRIGHT;        break;
        case AVX_LAUGH:     led = AV_C_BRIGHT;        break;
        case AVX_THINK:     led = AV_C_AMBER;         break;
        case AVX_SURPRISED: led = AV_C_AMBER;         break;
        case AVX_ERROR:     led = AV_C_RED;           break;
        case AVX_ANGRY:     led = AV_C_RED;           break;
        case AVX_SLEEP:     led = AV_C_LED_SLEEP;     break;
        case AVX_SAD:       led = RGB(100, 150, 255); break;
        case AVX_IDLE:
        default:            led = AV_C_LED_IDLE;      break;
        }
        {
            HBRUSH lb = CreateSolidBrush(led);
            HPEN   lp = CreatePen(PS_SOLID, 1, led);
            HBRUSH oldB2 = (HBRUSH)SelectObject(dc, lb);
            HPEN   oldP2 = (HPEN)SelectObject(dc, lp);
            int ly = plate.top + AV_PLATE_H / 2;
            Ellipse(dc, 12, ly - 4, 20, ly + 4);
            SelectObject(dc, oldB2);
            SelectObject(dc, oldP2);
            DeleteObject(lb);
            DeleteObject(lp);
        }

        /* name (bright) + persona archetype (dim) + MEM count */
        {
            HFONT oldF = (HFONT)SelectObject(dc, g_avatar.fontName);
            SetTextColor(dc, AV_C_BRIGHT);
            TextOutA(dc, 30, plate.top + 8, def->name, (int)strlen(def->name));
            SelectObject(dc, g_avatar.fontSmall);
            SetTextColor(dc, AV_C_DIM);
            char roleBuf[128];
            if (g_avatar.memCount >= 0) {
                _snprintf(roleBuf, sizeof(roleBuf), "ARCHETYPE: %s | MEM: %d", def->role, g_avatar.memCount);
            } else {
                _snprintf(roleBuf, sizeof(roleBuf), "ARCHETYPE: %s", def->role);
            }
            roleBuf[sizeof(roleBuf) - 1] = '\0';
            TextOutA(dc, 30, plate.top + 32, roleBuf, (int)strlen(roleBuf));
            SelectObject(dc, oldF);
        }

        /* SUBNET strip — one tiny square per registered subagent, lit bright
         * green while that subagent is active. Right-aligned in the plate's
         * upper band so it reads as a link status cluster. */
        if (g_avatar.subnetCount > 0) {
            int n = g_avatar.subnetCount;
            if (n > 6) n = 6;
            int sq = 10, gap = 4;
            int x0 = w - 10 - n * (sq + gap) + gap;
            int y0 = plate.top + 7;
            HFONT oldF = (HFONT)SelectObject(dc, g_avatar.fontSmall);
            SetTextColor(dc, AV_C_DIM);
            {
                const char *tag = "SUBNET";
                SIZE tsz;
                GetTextExtentPoint32A(dc, tag, (int)strlen(tag), &tsz);
                TextOutA(dc, x0 - tsz.cx - 8, y0 - 1, tag, (int)strlen(tag));
            }
            SelectObject(dc, oldF);
            for (int i = 0; i < n; i++) {
                int lit = (g_avatar.subnetMask >> i) & 1u;
                RECT sqr = { x0 + i * (sq + gap), y0,
                             x0 + i * (sq + gap) + sq, y0 + sq };
                HBRUSH fillB = CreateSolidBrush(lit ? AV_C_BRIGHT : AV_C_PLATE);
                FillRect(dc, &sqr, fillB);
                DeleteObject(fillB);
                HBRUSH frameB = CreateSolidBrush(lit ? AV_C_BRIGHT : AV_C_DIM);
                FrameRect(dc, &sqr, frameB);
                DeleteObject(frameB);
            }
        }

        /* cycle hint, right-aligned along the plate's lower band */
        {
            /* keep to ASCII — TextOutA garbles UTF-8 arrow glyphs */
            const char *hint = "< > CYCLE";
            HFONT oldF = (HFONT)SelectObject(dc, g_avatar.fontSmall);
            SetTextColor(dc, AV_C_DIM);
            SIZE sz;
            GetTextExtentPoint32A(dc, hint, (int)strlen(hint), &sz);
            int hy = g_avatar.subnetCount > 0 ? plate.top + AV_PLATE_H - sz.cy - 6
                                              : plate.top + (AV_PLATE_H - sz.cy) / 2;
            TextOutA(dc, w - sz.cx - 10, hy, hint, (int)strlen(hint));
            SelectObject(dc, oldF);
        }

        SetBkMode(dc, oldMode);
    }
}

/* ---------------------------------------------------------------- wndproc */

static LRESULT CALLBACK avatar__wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        if (wp == AV_TIMER_ID) {
            avatar__step();
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;

    case WM_KEYDOWN:
        if (wp >= VK_NUMPAD1 && wp <= VK_NUMPAD8) {
            avatar_look_dir((int)(wp - VK_NUMPAD1));
            return 0;
        }
        if (wp == VK_NUMPAD0 || wp == VK_NUMPAD5 || wp == VK_CLEAR) {
            avatar_look_dir(-1);
            return 0;
        }
        if (wp >= '0' && wp <= '9') {
            int exp = (int)(wp - '0');
            if (exp >= 0 && exp <= 9) avatar_notify_state(exp);
            return 0;
        }
        switch (wp) {
        case VK_LEFT:   avatar__cycle(-1); break;
        case VK_RIGHT:  avatar__cycle(+1); break;
        case VK_F8:
        case VK_ESCAPE:
            ShowWindow(hwnd, SW_HIDE);
            g_avatar.visible = 0;
            KillTimer(hwnd, AV_TIMER_ID);
            break;
        default: break;
        }
        return 0;

    case WM_LBUTTONDOWN:
        avatar__cycle(+1);                    /* click the face to cycle */
        return 0;

    case WM_ERASEBKGND:
        return 1;                             /* WM_PAINT covers everything */

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC winDC = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left, h = rc.bottom - rc.top;
        if (w > 0 && h > 0) {
            /* double buffer: draw into a memory bitmap, blit once */
            HDC memDC = CreateCompatibleDC(winDC);
            HBITMAP bmp = CreateCompatibleBitmap(winDC, w, h);
            if (memDC && bmp) {
                HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, bmp);
                avatar__paint(memDC, rc);
                BitBlt(winDC, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
                SelectObject(memDC, oldBmp);
            }
            if (bmp)   DeleteObject(bmp);
            if (memDC) DeleteDC(memDC);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_CLOSE:
        /* hide, don't destroy — F8 brings it back with state intact */
        ShowWindow(hwnd, SW_HIDE);
        g_avatar.visible = 0;
        KillTimer(hwnd, AV_TIMER_ID);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, AV_TIMER_ID);
        g_avatar.hwnd = NULL;
        g_avatar.visible = 0;
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

/* -------------------------------------------------------------- public API */

/* Some of the API (is_open, set_agent) is for later avatar phases; mark it
 * so the unity build stays warning-clean until callers arrive. */
#if defined(__GNUC__)
#define AV_API static __attribute__((unused))
#else
#define AV_API static
#endif

AV_API int avatar_is_open(void) {
    return g_avatar.visible && g_avatar.hwnd != NULL;
}

AV_API void avatar_set_agent(int idx) {
    if (idx < 0) idx = 0;
    if (idx >= AVATAR_COUNT) idx = AVATAR_COUNT - 1;
    g_avatar.castIdx = idx;
    avatar__set_caption();
    if (g_avatar.hwnd) InvalidateRect(g_avatar.hwnd, NULL, FALSE);
}

/* The manually cycled cast index — main.c mirrors this into
 * a->mainAvatarIdx after the user cycles with arrows/click, so the model
 * knows which face is "home" when no subagent is speaking. */
AV_API int avatar_get_cast(void) {
    return g_avatar.castIdx;
}

/* Live speaking override: castIdx >= 0 puts that cast member on screen
 * (a subagent taking the mic); < 0 releases the override back to the
 * manual/main selection. Kept separate from castIdx so user cycling is
 * never clobbered by turn traffic. */
AV_API void avatar_set_speaking(int castIdx) {
    int next = (castIdx >= 0 && castIdx < AVATAR_COUNT) ? castIdx : -1;
    if (g_avatar.speakIdx == next) return;
    g_avatar.speakIdx = next;
    avatar__set_caption();
    if (g_avatar.hwnd && g_avatar.visible)
        InvalidateRect(g_avatar.hwnd, NULL, FALSE);
}

/* SUBNET strip state: `count` registered subagents (0..6), bit i of
 * `activeMask` lights square i. Called from main.c each tick. */
AV_API void avatar_set_subnet(int count, unsigned activeMask) {
    if (count < 0) count = 0;
    if (count > 6) count = 6;
    if (g_avatar.subnetCount == count && g_avatar.subnetMask == activeMask) return;
    g_avatar.subnetCount = count;
    g_avatar.subnetMask  = activeMask;
    if (g_avatar.hwnd && g_avatar.visible)
        InvalidateRect(g_avatar.hwnd, NULL, FALSE);
}

AV_API void avatar_set_memory_count(int count) {
    if (g_avatar.memCount == count) return;
    g_avatar.memCount = count;
    if (g_avatar.hwnd && g_avatar.visible)
        InvalidateRect(g_avatar.hwnd, NULL, FALSE);
}

/* 8-Direction Eye/Head Look Angle setter: 0..7 (N, NE, E, SE, S, SW, W, NW) or -1 for auto */
AV_API void avatar_look_dir(int dir) {
    if (dir < -1) dir = -1;
    if (dir > 7)  dir = 7;
    g_avatar.lookDir = dir;
    if (g_avatar.hwnd && g_avatar.visible)
        InvalidateRect(g_avatar.hwnd, NULL, FALSE);
}

/* Called every main-window tick with the AvatarExpression derived from App
 * state. Handles enter-transitions (ERROR/ANGRY shake). */
static void avatar_notify_state(int expression) {
    if (g_avatar.pose.expression == expression) return;
    g_avatar.pose.expression = expression;
    if (expression == AVX_ERROR || expression == AVX_ANGRY) g_avatar.shakeFrames = 20;
    if (g_avatar.hwnd && g_avatar.visible)
        InvalidateRect(g_avatar.hwnd, NULL, FALSE);
}

static void avatar_toggle(HINSTANCE inst, HWND parent) {
    if (g_avatar.hwnd && g_avatar.visible) {
        ShowWindow(g_avatar.hwnd, SW_HIDE);
        g_avatar.visible = 0;
        KillTimer(g_avatar.hwnd, AV_TIMER_ID);
        return;
    }

    if (!g_avatar.hwnd) {
        if (!g_avatar.classRegistered) {
            WNDCLASSW wc;
            memset(&wc, 0, sizeof(wc));
            wc.hInstance     = inst;
            wc.lpszClassName = AV_WND_CLASS;
            wc.lpfnWndProc   = avatar__wndproc;
            wc.style         = CS_HREDRAW | CS_VREDRAW;
            wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
            wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
            if (!RegisterClassW(&wc)) return;
            g_avatar.classRegistered = 1;
        }

        if (!g_avatar.fontName) {
            g_avatar.fontName  = CreateFontA(-18, 0, 0, 0, FW_BOLD, FALSE, FALSE,
                FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, "Consolas");
            g_avatar.fontSmall = CreateFontA(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, "Consolas");
        }

        /* position: near the top-right of the parent window */
        RECT want = { 0, 0, AV_CLIENT_W, AV_CLIENT_H };
        DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
        AdjustWindowRect(&want, style, FALSE);
        int ww = want.right - want.left, wh = want.bottom - want.top;
        int x = CW_USEDEFAULT, y = 0;
        RECT prc;
        if (parent && GetWindowRect(parent, &prc)) {
            x = prc.right - ww - 24;
            y = prc.top + 64;
        }

        g_avatar.hwnd = CreateWindowW(AV_WND_CLASS, L"Avatar", style,
                                      x, y, ww, wh, parent, NULL, inst, NULL);
        if (!g_avatar.hwnd) return;

        g_avatar.pose.expression = AVX_IDLE;
        avatar__set_caption();
    }

    ShowWindow(g_avatar.hwnd, SW_SHOWNOACTIVATE);
    g_avatar.visible = 1;
    SetTimer(g_avatar.hwnd, AV_TIMER_ID, AV_TIMER_MS, NULL);
    InvalidateRect(g_avatar.hwnd, NULL, FALSE);
}

static void avatar_destroy(void) {
    if (g_avatar.hwnd) {
        DestroyWindow(g_avatar.hwnd);
        g_avatar.hwnd = NULL;
    }
    if (g_avatar.fontName)  { DeleteObject(g_avatar.fontName);  g_avatar.fontName = NULL; }
    if (g_avatar.fontSmall) { DeleteObject(g_avatar.fontSmall); g_avatar.fontSmall = NULL; }
    g_avatar.visible = 0;
}

#endif /* HERMES_AVATAR_H */
