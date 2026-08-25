/* ui.h — the Hermes console layout, declared with Clay.
 *
 * The whole interface is rebuilt every frame from App state; nothing here
 * mutates the model. Structure:
 *
 *   header      wordmark, link LED, model pill
 *   sidebar     session list + new session
 *   transcript   scrolling conversation
 *   rail        telemetry
 *   composer    input well
 *   status      keyboard hints
 */
#ifndef HERMES_UI_H
#define HERMES_UI_H

#include "theme.h"
#include "app.h"

/* Wraps a runtime C string for Clay. The pointer must stay valid until the
 * render commands are consumed, which happens later in the same frame. */
static Clay_String CS(const char *s) {
    Clay_String r;
    r.isStaticallyAllocated = false;
    r.length = s ? (int32_t)strlen(s) : 0;
    r.chars = s ? s : "";
    return r;
}

/* Per-frame scratch for composed labels. Reset at the top of ui_build. */
#define UI_SCRATCH 16384
static char  ui__scratch[UI_SCRATCH];
static int   ui__scratchUsed;

static const char *ui_fmt(const char *fmt, ...) {
    if (ui__scratchUsed >= UI_SCRATCH - 128) return "";
    char *out = ui__scratch + ui__scratchUsed;
    int avail = UI_SCRATCH - ui__scratchUsed;
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf(out, (size_t)avail - 1, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= avail - 1) n = avail - 2;
    out[n] = '\0';
    ui__scratchUsed += n + 1;
    return out;
}

/* Uppercases into scratch — the chrome is all caps by design. */
static const char *ui_upper(const char *s) {
    if (!s) return "";
    int n = (int)strlen(s);
    if (ui__scratchUsed + n + 1 >= UI_SCRATCH) return s;
    char *out = ui__scratch + ui__scratchUsed;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        out[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
    }
    out[n] = '\0';
    ui__scratchUsed += n + 1;
    return out;
}

/* Clips to `maxChars` with an ellipsis. Model ids like
 * "nvidia/nemotron-3-super-120b-a12b" contain no spaces, so word wrapping
 * cannot break them and they would otherwise overrun the rail. */
static const char *ui_ellipsize(const char *s, int maxChars) {
    if (!s || !*s) return "—";
    int n = (int)strlen(s);
    if (n <= maxChars) return s;
    if (ui__scratchUsed + maxChars + 4 >= UI_SCRATCH) return s;
    char *out = ui__scratch + ui__scratchUsed;
    memcpy(out, s, (size_t)(maxChars - 1));
    memcpy(out + maxChars - 1, "\xE2\x80\xA6", 3);        /* … */
    out[maxChars + 2] = '\0';
    ui__scratchUsed += maxChars + 3;
    return out;
}

/* Drops a leading "vendor/" so the model reads at rail width. */
static const char *ui_model_short(const char *m) {
    if (!m || !*m) return "—";
    const char *slash = strrchr(m, '/');
    return ui_ellipsize(slash ? slash + 1 : m, 22);
}

/* Trims a path to its last two segments so the rail stays readable. */
static const char *ui_shortpath(const char *p) {
    if (!p || !*p) return "—";
    int n = (int)strlen(p);
    int slashes = 0, i = n - 1;
    for (; i >= 0; i--) {
        if (p[i] == '\\' || p[i] == '/') {
            if (++slashes == 2) break;
        }
    }
    return (i > 0) ? p + i + 1 : p;
}

/* Center panel tab indices — UI-side mapping. The transcript now lives in a
 * dedicated CHAT tab, so the center strip runs CHAT|PREVIEW|FILES|ACTIVITY
 * (CHAT = 0 is the default via zero-init). a->centerTab stores these raw
 * ints; the right rail keeps the app.h UiTab 0/1/2 meaning
 * (PREVIEW/FILES/ACTIVITY) and is compared with literals below so the two
 * mappings stay independent. */
enum { CTAB_CHAT = 0, CTAB_PREVIEW, CTAB_FILES, CTAB_ACTIVITY, CTAB_COUNT };

/* ------------------------------------------------------------- primitives */

#define TXT(str, cfgFontId, cfgSize, cfgColor)                    \
    CLAY_TEXT(CS(str), CLAY_TEXT_CONFIG({                         \
        .fontId = (cfgFontId), .fontSize = (cfgSize),             \
        .textColor = (cfgColor), .wrapMode = CLAY_TEXT_WRAP_WORDS }))

#define TXT_NOWRAP(str, cfgFontId, cfgSize, cfgColor)             \
    CLAY_TEXT(CS(str), CLAY_TEXT_CONFIG({                         \
        .fontId = (cfgFontId), .fontSize = (cfgSize),             \
        .textColor = (cfgColor), .wrapMode = CLAY_TEXT_WRAP_NONE }))

/* A flexible spacer. */
#define SPACER  CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } } }) {}

/* Small caps section header with a neon tick to its left. */
static void ui_section_header(const char *label, Clay_Color accent) {
    CLAY_AUTO_ID({
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                    .childGap = 8, .padding = { 0, 0, 0, 10 } } }) {
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(3), CLAY_SIZING_FIXED(11) } },
                       .backgroundColor = accent }) {}
        TXT_NOWRAP(label, F_SMALL_BOLD, 12, C_TEXT_MUTE);
    }
}

static void ui_avatar_cycle_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int nextIdx = (a->mainAvatarIdx + 1) % 6;
        app_set_main_avatar(a, nextIdx);
    }
}

static void ui_block_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int index = (int)elementId.offset;
        if (index >= 0 && index < a->blockCount && a->blocks[index].kind == BLK_REASONING) {
            a->blocks[index].collapsed = !a->blocks[index].collapsed;
        }
    }
}

static void ui_session_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int i = (int)elementId.offset;
        if (i >= 0 && i < a->sessionCount) {
            if (strcmp(a->sessions[i].id, a->storedId) != 0) {
                app_resume(a, a->sessions[i].id);
            }
        }
    }
}

static void ui_new_session_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        app_new_session(a);
    }
}

/* ------------------------------------------------------------ hover callbacks */

static void ui_reconnect_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        app_reconnect(a);
    }
}

static void ui_approval_choice_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int i = (int)elementId.offset;
        if (i >= 0 && i < a->choiceCount) {
            app_answer_approval(a, i);
        }
    }
}

static void ui_interactive_choice_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    int i = (int)elementId.offset;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME &&
        i >= 0 && i < a->interactiveChoiceCount)
        app_interactive_respond(a, a->interactiveChoices[i]);
}

static void ui_interactive_submit_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME)
        app_interactive_respond((App *)userData, NULL);
}

static void ui_interactive_cancel_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME)
        app_interactive_cancel((App *)userData);
}

/* Tab bars for the center and right panels. Center offsets 0..3 map to
 * CTAB_CHAT/PREVIEW/FILES/ACTIVITY; rail offsets 0..2 keep the app.h UiTab
 * PREVIEW/FILES/ACTIVITY meaning. Independent selections so a user can read
 * the file tree on the right while composing on the left. */
static void ui_center_tab_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        a->centerTab = (int)elementId.offset;
    }
}

static void ui_rail_tab_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        a->railTab = (int)elementId.offset;
    }
}

/* Retro explorer — [..] UP chip walks out of the tracked directory. */
static void ui_explorer_up_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        app_explorer_nav(a, "..");
    }
}

/* Explorer rows: a directory descends into it; clicking a file selects and loads its preview. */
static void ui_file_row_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int i = (int)elementId.offset;
        if (i >= 0 && i < a->workspaceFileCount) {
            WorkspaceFile *wf = &a->workspaceFiles[i];
            if (wf->kind == 0) app_explorer_nav(a, wf->name);
            else               app_select_file(a, wf->name);
        }
    }
}

static void ui_module_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        /* Sidebar strip offset 0..4 maps to MOD_AGENTS..MOD_SETTINGS.
         * Clicking the already-open module closes it (toggle). */
        int which = (int)elementId.offset + 1;
        if (which >= MOD_AGENTS && which <= MOD_SETTINGS) {
            if (a->activeModule == which) app_module_close(a);
            else                          app_module_open(a, which);
        }
    }
}

/* Module panel overlay callbacks — [X] chip, scrim click-away, and the
 * per-module interactive rows. */
static void ui_module_close_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        app_module_close(a);
    }
}

static void ui_module_scrim_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        /* The scrim hover also fires when the pointer sits on the card (a
         * child); only clicks on the dimmed area outside it close the panel. */
        if (!Clay_PointerOver(Clay_GetElementId(CLAY_STRING("ModuleCard"))))
            app_module_close(a);
    }
}

static void ui_effort_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int i = (int)elementId.offset;
        if (i >= 0 && i < a->effortCount) app_agent_set_effort(a, i);
    }
}

static void ui_agent_row_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    (void)elementId; (void)pointerData; (void)userData;
}

static void ui_skill_row_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int i = (int)elementId.offset;
        if (i >= 0 && i < a->skillListCount) app_skill_toggle(a, i);
    }
}

static void ui_memory_row_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int i = (int)elementId.offset;
        if (i >= 0 && i < a->memoryCount) app_memory_open(a, i);
    }
}

static void ui_cron_row_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int i = (int)elementId.offset;
        if (i >= 0 && i < a->cronCount) app_cron_toggle(a, i);
    }
}

static void ui_setting_row_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        app_setting_toggle(a, (int)elementId.offset);
    }
}

static void ui_fkey_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        int idx = (int)elementId.offset;
        app_fkey_press(a, idx + 1);   /* offset 0..6 -> F1..F7 */
        /* Clicking the F4 TOOLS or F5 SKILLS chip additionally opens the
         * SKILLS module panel (keyboard F4/F5 behavior stays unchanged). */
        if (idx == 3 || idx == 4) app_module_open(a, MOD_SKILLS);
    }
}

static void ui_send_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        app_submit(a);
    }
}

static void ui_model_picker_toggle_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        app_toggle_model_picker(a);
    }
}

static void ui_model_picker_item_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME &&
        !a->modelOptionsLoading && !a->modelSwitchPending) {
        int idx = (int)elementId.offset;
        if (idx >= 0 && idx < a->availableModelCount && idx != a->selectedModelIdx) {
            /* Keep the picker open: the tracked config.set response owns the
             * outcome, and its pending/success/error message stays visible. */
            app_select_model(a, idx);
        }
    }
}

/* The AGENTS footer is another entrance to this exact live picker, never an
 * alternate catalog. Close the module card so it cannot cover the picker. */
static void ui_agents_model_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        app_module_close(a);
        app_toggle_model_picker(a);
    }
}

static void ui_model_picker_close_hover(Clay_ElementId elementId, Clay_PointerData pointerData, void *userData) {
    App *a = (App *)userData;
    (void)elementId;
    if (pointerData.state == CLAY_POINTER_DATA_PRESSED_THIS_FRAME) {
        if (!Clay_PointerOver(Clay_GetElementId(CLAY_STRING("ModelPickerCard")))) {
            a->showModelPicker = 0;
        }
    }
}

/* ---------------------------------------------------------------- header */

static void ui_header(App *a) {
    Clay_Color led   = a->failed ? C_RED : (a->connected ? C_GREEN : C_AMBER);
    const char *lbl  = a->failed ? "OFFLINE" : (a->connected ? "LINK" : "SYNC");

    /* The LED breathes while a turn is in flight so activity is visible even
     * when the transcript is scrolled away. */
    if (a->streaming) {
        float pulse = 0.55f + 0.45f * (float)((a->frame / 8) % 2);
        led = RGBA8(255, 176, 32, (int)(255 * pulse));
        lbl = "BUSY";
    }

    CLAY(CLAY_ID("Header"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(M_HEADER_H) },
                    .padding = { 18, 18, 0, 0 },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 },
        .backgroundColor = C_PANEL,
        .border = { .color = C_LINE, .width = { 0, 0, 0, 1, 0 } } }) {

        TXT_NOWRAP("\xE2\x97\xA4", F_TITLE, 22, C_MAGENTA);   /* ◤ */
        TXT_NOWRAP("HERMES DESKTOP", F_TITLE, 22, C_CYAN);
        /* Blinking block cursor after the wordmark — the glyph is always laid
         * out (constant width, no measurement jitter) and only its color
         * gates on the frame, so it reads as a terminal cursor at rest. */
        TXT_NOWRAP("\xE2\x96\x88", F_TITLE, 22,
                   ((a->frame / 15) % 2) ? C_AMBER : C_PANEL);

        SPACER;

        /* center badge — local agent link */
        CLAY_AUTO_ID({
            .layout = { .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 7,
                        .padding = { 10, 12, 5, 5 } },
            .backgroundColor = C_WELL, .cornerRadius = R_ALL(3),
            .border = { .color = C_LINE_SOFT, .width = CLAY_BORDER_OUTSIDE(1) } }) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(7), CLAY_SIZING_FIXED(7) } },
                           .backgroundColor = a->connected ? C_GREEN : C_TEXT_FAINT,
                           .cornerRadius = R_ALL(4) }) {}
            TXT_NOWRAP("LOCAL AGENT LINK", F_SMALL_BOLD, 12, C_TEXT_MUTE);
        }

        SPACER;

        /* session title */
        if (a->sessionTitle[0]) {
            TXT_NOWRAP(ui_upper(a->sessionTitle), F_SMALL, 12, C_TEXT_MUTE);
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(1), CLAY_SIZING_FIXED(18) } },
                           .backgroundColor = C_LINE }) {}
        }

        /* link status */
        CLAY_AUTO_ID({
            .layout = { .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 7,
                        .padding = { 10, 12, 5, 5 } },
            .backgroundColor = C_WELL, .cornerRadius = R_ALL(3),
            .border = { .color = C_LINE, .width = CLAY_BORDER_OUTSIDE(1) } }) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(7), CLAY_SIZING_FIXED(7) } },
                           .backgroundColor = led, .cornerRadius = R_ALL(4) }) {}
            TXT_NOWRAP(a->streaming ? "BUSY" : (a->connected ? "READY" : lbl), F_SMALL_BOLD, 12, led);
        }

        TXT_NOWRAP("v0.20.0", F_SMALL, 12, C_TEXT_FAINT);
    }
}

/* --------------------------------------------------------------- sidebar */

/* Decorative caduceus-ish motif drawn from box/geometric glyphs — purely
 * cosmetic, sits at the very bottom of the sidebar under the module strip. */
static void ui_caduceus_motif(void) {
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .layoutDirection = CLAY_TOP_TO_BOTTOM,
                               .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER },
                               .childGap = 1, .padding = { 0, 0, 10, 4 } } }) {
        TXT_NOWRAP("\xE2\x95\xA6", F_MONO, 13, C_LINE_SOFT);           /* ╦ */
        TXT_NOWRAP("\xE2\x9E\xA4\xE2\x95\xAC\xE2\x9E\xA4", F_MONO, 13, C_TEXT_FAINT); /* ➤╬➤ */
        TXT_NOWRAP("\xE2\x95\xAB\xE2\x95\x91\xE2\x95\xAA", F_MONO, 13, C_LINE_SOFT);  /* ╫║╪ */
        TXT_NOWRAP("\xE2\x9E\xA4\xE2\x95\xAC\xE2\x9E\xA4", F_MONO, 13, C_TEXT_FAINT);
        TXT_NOWRAP("\xE2\x95\xA9", F_MONO, 13, C_LINE_SOFT);           /* ╩ */
        TXT_NOWRAP("HERMES", F_SMALL, 12, C_TEXT_FAINT);
    }
}

static void ui_sidebar(App *a) {
    CLAY(CLAY_ID("Sidebar"), {
        .layout = { .sizing = { CLAY_SIZING_FIXED(M_SIDEBAR_W), CLAY_SIZING_GROW(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .padding = CLAY_PADDING_ALL(M_PAD), .childGap = 10 },
        .backgroundColor = C_PANEL,
        .border = { .color = C_LINE, .width = { 0, 1, 0, 0, 0 } } }) {

        ui_section_header("SESSIONS", C_CYAN);

        /* New session button */
        CLAY(CLAY_ID("NewSession"), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .padding = { 12, 12, 9, 9 }, .childGap = 8,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
            .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
            .cornerRadius = R_ALL(M_RADIUS),
            .border = { .color = Clay_Hovered() ? C_CYAN : C_LINE,
                        .width = CLAY_BORDER_OUTSIDE(1) } }) {
            Clay_OnHover(ui_new_session_hover, a);
            TXT_NOWRAP("+", F_BOLD, 15, C_CYAN);
            TXT_NOWRAP("NEW CHAT", F_SMALL_BOLD, 12,
                       Clay_Hovered() ? C_CYAN : C_TEXT);
            SPACER;
            TXT_NOWRAP("^N", F_SMALL, 12, C_TEXT_FAINT);
        }

        /* Session list */
        CLAY(CLAY_ID("SessionList"), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 3 },
            .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() } }) {

            if (a->sessionCount == 0) {
                CLAY_AUTO_ID({ .layout = { .padding = CLAY_PADDING_ALL(8) } }) {
                    TXT("No saved sessions yet.", F_SMALL, 12, C_TEXT_FAINT);
                }
            }

            for (int i = 0; i < a->sessionCount; i++) {
                SessionRow *row = &a->sessions[i];
                int active = (strcmp(row->id, a->storedId) == 0);
                bool hov = false;

                CLAY(CLAY_IDI("SessionRow", i), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .padding = { 10, 10, 8, 8 }, .childGap = 8,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                    .backgroundColor = row->blockedInput ? C_WELL :
                                     (active ? C_PANEL_HI
                                     : (Clay_Hovered() ? C_WELL : C_PANEL)),
                    .cornerRadius = R_ALL(4) }) {
                    Clay_OnHover(ui_session_hover, a);
                    hov = Clay_Hovered();
                    /* Accent rule marks the live session. */
                    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(2),
                                                           CLAY_SIZING_FIXED(15) } },
                                   .backgroundColor = active ? C_CYAN
                                                    : (hov ? C_VIOLET : C_LINE_SOFT) }) {}
                    TXT_NOWRAP(row->title, F_SMALL, 12,
                               row->blockedInput ? C_AMBER :
                               (active ? C_TEXT : (hov ? C_TEXT : C_TEXT_MUTE)));
                    if (row->blockedInput)
                        TXT_NOWRAP("INPUT", F_SMALL_BOLD, 10, C_AMBER);
                }
            }
        }

        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                       .backgroundColor = C_LINE }) {}

        /* Module launcher — AGENTS/SKILLS/MEMORY/CRON/SETTINGS. Each is a
         * placeholder button today; wiring a real pane is future work, but
         * the row establishes the navigation surface the mockup calls for. */
        ui_section_header("MODULES", C_VIOLET);
        {
            static const char *modules[] = { "AGENTS", "SKILLS", "MEMORY", "CRON", "SETTINGS" };
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 3 } }) {
                for (int i = 0; i < (int)(sizeof(modules) / sizeof(modules[0])); i++) {
                    int modActive = (a->activeModule == i + 1);
                    CLAY(CLAY_IDI("Module", i), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                    .padding = { 10, 10, 7, 7 }, .childGap = 8,
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                        .backgroundColor = modActive ? C_PANEL_HI
                                         : (Clay_Hovered() ? C_WELL : (Clay_Color){ 0, 0, 0, 0 }),
                        .cornerRadius = R_ALL(4),
                        .border = { .color = modActive ? C_AMBER : (Clay_Color){ 0, 0, 0, 0 },
                                    .width = CLAY_BORDER_OUTSIDE(modActive ? 1 : 0) } }) {
                        Clay_OnHover(ui_module_hover, a);
                        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(2),
                                                               CLAY_SIZING_FIXED(11) } },
                                       .backgroundColor = modActive ? C_AMBER
                                                        : (Clay_Hovered() ? C_VIOLET : C_LINE_SOFT) }) {}
                        TXT_NOWRAP(modules[i], F_SMALL, 12,
                                   modActive ? C_AMBER : (Clay_Hovered() ? C_TEXT : C_TEXT_MUTE));
                    }
                }
            }
        }

        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                       .backgroundColor = C_LINE }) {}

        /* Projects — the working directory that frames every new session. */
        ui_section_header("PROJECTS", C_AMBER);
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                   .padding = CLAY_PADDING_ALL(8) },
                       .backgroundColor = C_WELL, .cornerRadius = R_ALL(4) }) {
            TXT(a->projectName[0] ? ui_ellipsize(a->projectName, 30) : "—",
                F_SMALL_BOLD, 12, C_TEXT);
        }

        /* Avatar / Persona selection card */
        ui_section_header("AVATAR PERSONA", C_GREEN);
        {
            const AvatarPersonaDef *pers = app_get_persona(a->mainAvatarIdx);
            CLAY(CLAY_ID("AvatarSelector"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 3,
                            .padding = CLAY_PADDING_ALL(8) },
                .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
                .cornerRadius = R_ALL(4),
                .border = { .color = Clay_Hovered() ? C_GREEN : C_LINE,
                            .width = CLAY_BORDER_OUTSIDE(1) } }) {
                Clay_OnHover(ui_avatar_cycle_hover, a);
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                                           .childGap = 6 } }) {
                    TXT_NOWRAP("\xE2\x97\x89", F_SMALL_BOLD, 12, C_GREEN); /* ● */
                    TXT_NOWRAP(pers->name, F_SMALL_BOLD, 12, C_GREEN);
                    SPACER;
                    TXT_NOWRAP(ui_fmt("[%d/6]", a->mainAvatarIdx + 1), F_SMALL, 12, C_TEXT_MUTE);
                }
                TXT(pers->archetype, F_SMALL, 12, C_TEXT_FAINT);
            }
        }

        SPACER;
        ui_caduceus_motif();
    }
}

/* End-of-turn marker — a centered ASCII skull-and-crossbones with a
 * TRANSMISSION COMPLETE tag, straight off a cracked BBS door screen. For
 * ~90 frames after a->turnEndFrame the skull burns bright green, then
 * settles to dim phosphor. Each line is its own TXT_NOWRAP so Clay never
 * re-wraps the art and the column spacing survives. */
static void ui_done_banner(App *a, int index) {
    static const char *skull[7] = {
        "     .=======.     ",
        "    /  _   _  \\    ",
        "    | (o) (o) |    ",
        "    \\    ^    /    ",
        "     | '===' |     ",
        "  \\\\==\\_____/==//  ",
        "  //==/ X X \\==\\\\  ",
    };
    unsigned since = a->frame - a->turnEndFrame;
    int hot = (a->turnEndFrame != 0) && (since < 90u);
    /* Pulse: while hot, strobe bright green on a short cycle; settle dim. */
    Clay_Color tone = hot ? (((since / 6u) % 2u) ? C_GREEN : C_GREEN_DIM)
                          : C_GREEN_DIM;

    CLAY(CLAY_IDI("DoneBanner", index), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .childAlignment = { .x = CLAY_ALIGN_X_CENTER },
                    .childGap = 0, .padding = { 0, 0, 14, 10 } } }) {
        for (int i = 0; i < 7; i++) {
            TXT_NOWRAP(skull[i], F_MONO, 13, tone);
        }
        CLAY_AUTO_ID({ .layout = { .padding = { 0, 0, 6, 0 } } }) {
            TXT_NOWRAP(">> TRANSMISSION COMPLETE <<",
                       F_SMALL_BOLD, 12, hot ? tone : C_TEXT_FAINT);
        }
    }
}

static void ui_block(App *a, Block *b, int index) {
    const char *speaker;
    const char *glyph;
    Clay_Color accent, textColor;
    int fontId = F_BODY, fontSize = 15;

    if (b->kind == BLK_DONE) { ui_done_banner(a, index); return; }

    switch (b->kind) {
        case BLK_USER:      speaker = "OPERATOR"; accent = C_CYAN;    textColor = C_TEXT;
                            glyph = "\xE2\x96\xB6";                   /* ▶ */          break;
        case BLK_AGENT:     speaker = "HERMES";   accent = C_MAGENTA; textColor = C_TEXT;
                            glyph = "\xE2\x97\x8F";                   /* ● */          break;
        case BLK_INTERIM:   speaker = "HERMES · INTERIM"; accent = C_VIOLET; textColor = C_TEXT_MUTE;
                            glyph = "\xE2\x97\x87";                                     break;
        case BLK_MOA_REFERENCE: speaker = b->title[0] ? b->title : "MOA REFERENCE";
                            accent = C_CYAN; textColor = C_TEXT_MUTE;
                            glyph = "\xE2\x97\x88"; fontId = F_SMALL; fontSize = 13;     break;
        case BLK_TOOL:      speaker = b->title;   accent = C_AMBER;   textColor = C_TEXT_MUTE;
                            glyph = "\xE2\x96\xA0";                   /* ■ */
                            fontId = F_MONO; fontSize = 13;                            break;
        case BLK_REASONING: speaker = "REASONING"; accent = C_VIOLET; textColor = C_TEXT_FAINT;
                            glyph = "\xE2\x96\xA0";
                            fontId = F_SMALL; fontSize = 12;                           break;
        default:            speaker = b->failed ? "ERROR" : "SYSTEM";
                            accent = b->failed ? C_RED : C_TEXT_FAINT;
                            textColor = b->failed ? C_RED : C_TEXT_FAINT;
                            glyph = "\xE2\x96\xA0";
                            fontId = F_SMALL; fontSize = 12;                           break;
    }

    CLAY(CLAY_IDI("Block", index), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 6,
                    .padding = a->uiSettings.compactMode
                             ? (Clay_Padding){ 10, 10, 6, 6 }
                             : (Clay_Padding){ 14, 14, 11, 11 } },
        .backgroundColor = (b->kind == BLK_USER) ? C_PANEL
                         : (b->kind == BLK_TOOL || b->kind == BLK_REASONING ||
                            b->kind == BLK_INTERIM || b->kind == BLK_MOA_REFERENCE) ? C_WELL
                         : (Clay_Color){ 0, 0, 0, 0 },
        .cornerRadius = R_ALL(M_RADIUS),
        .border = { .color = (b->kind == BLK_USER) ? C_LINE_SOFT : (Clay_Color){ 0, 0, 0, 0 },
                    .width = CLAY_BORDER_OUTSIDE(b->kind == BLK_USER ? 1 : 0) } }) {
        if (b->kind == BLK_REASONING) Clay_OnHover(ui_block_hover, a);

        /* speaker line */
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                   .childGap = 8,
                                   .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(3), CLAY_SIZING_FIXED(11) } },
                           .backgroundColor = accent }) {}
            TXT_NOWRAP(glyph, F_SMALL_BOLD, 12, accent);
            TXT_NOWRAP(ui_upper(speaker), F_SMALL_BOLD, 12, accent);

            if (b->kind == BLK_TOOL && b->meta[0]) {
                int risky = b->risk[0] != '\0';
                CLAY_AUTO_ID({ .layout = { .padding = { 6, 6, 1, 1 } },
                               .backgroundColor = risky ? RGBA8(70, 14, 14, 255) : C_PANEL_HI,
                               .cornerRadius = R_ALL(3) }) {
                    TXT_NOWRAP(b->meta, F_SMALL, 12,
                               risky ? C_RED : (b->done ? C_GREEN : C_AMBER));
                }
            }
            SPACER;
            /* Reasoning folds away by default — click the block to expand. */
            if (b->kind == BLK_REASONING) {
                TXT_NOWRAP(b->collapsed ? "\xE2\x96\xB8 SHOW" : "\xE2\x96\xBE HIDE",
                           F_SMALL, 12, Clay_Hovered() ? C_VIOLET : C_TEXT_FAINT);
            }
        }

        if (b->kind == BLK_TOOL && b->risk[0]) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 3,
                                       .padding = { 10, 10, 6, 6 } },
                           .backgroundColor = RGBA8(55, 10, 10, 255),
                           .border = { .color = C_RED, .width = CLAY_BORDER_OUTSIDE(1) } }) {
                TXT_NOWRAP(ui_fmt("OUTPUT RISK: %s%s", ui_upper(b->risk),
                                  b->riskRedacted ? " · CONTENT REDACTED" : ""),
                           F_SMALL_BOLD, 12, C_RED);
                if (b->riskFindings[0]) TXT(b->riskFindings, F_SMALL, 12, C_AMBER);
            }
        }

        /* body */
        if (b->text.len > 0) {
            const char *body = str_c(&b->text);
            if (b->kind == BLK_REASONING && b->collapsed)
                body = ui_ellipsize(body, 120);

            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .padding = { 11, 0, 0, 0 } } }) {
                TXT(body, fontId, fontSize, textColor);
            }
        }
    }
}

static void ui_transcript(App *a) {
    CLAY(CLAY_ID("Transcript"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .padding = { M_PAD, M_PAD, M_PAD, M_PAD },
                    .childGap = (uint16_t)(a->uiSettings.compactMode ? 2 : 4) },
        .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() } }) {

        if (a->blockCount == 0) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                       .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                       .childAlignment = { CLAY_ALIGN_X_CENTER,
                                                           CLAY_ALIGN_Y_CENTER },
                                       .childGap = 10 } }) {
                TXT_NOWRAP("\xE2\x97\xA4 \xE2\x97\xA5", F_TITLE, 22, C_LINE);
                TXT_NOWRAP(a->sessionId[0] ? "AWAITING INPUT" : "LOADING SESSION...", F_SMALL_BOLD, 12, C_TEXT_FAINT);
                /* Grid-coordinate flavor — pure retrofuture set dressing. */
                CLAY_AUTO_ID({ .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                           .childAlignment = { .x = CLAY_ALIGN_X_CENTER },
                                           .childGap = 3, .padding = { 0, 0, 8, 0 } } }) {
                    TXT_NOWRAP("GRID REF 034.771 // NIGHT CITY UPLINK", F_MONO, 12, C_TEXT_FAINT);
                    TXT_NOWRAP("CARRIER LOCKED :: 2400 BAUD PHOSPHOR NET", F_MONO, 12, C_TEXT_FAINT);
                    TXT_NOWRAP("SECTOR 7G .. NO TRAFFIC ON THE WIRE", F_MONO, 12, C_LINE);
                }
            }
        }

        for (int i = 0; i < a->blockCount; i++) {
            /* SETTINGS: reasoning blocks can be hidden entirely. */
            if (!a->uiSettings.showReasoning && a->blocks[i].kind == BLK_REASONING)
                continue;
            ui_block(a, &a->blocks[i], i);
        }

        /* Billing/recovery state is informational only: URL text is never an
         * implicit click/open/payment action. */
        if (a->billingActive) {
            CLAY(CLAY_ID("BillingRecoveryWarning"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 4,
                            .padding = { 12, 12, 8, 8 } },
                .backgroundColor = C_WELL, .cornerRadius = R_ALL(3),
                .border = { .color = C_AMBER, .width = CLAY_BORDER_OUTSIDE(1) } }) {
                TXT_NOWRAP(ui_fmt("%s BILLING / RECOVERY WARNING %s",
                                  ((a->frame / 7) % 2) ? "◆" : "◇",
                                  a->billingRecoverable ? "· RETRY AVAILABLE" : ""),
                           F_SMALL_BOLD, 12, C_AMBER);
                if (a->billingMessage[0]) TXT(a->billingMessage, F_SMALL, 12, C_TEXT_MUTE);
                if (a->billingProviderLabel[0] || a->billingModel[0])
                    TXT(ui_fmt("%s%s%s", a->billingProviderLabel,
                               (a->billingProviderLabel[0] && a->billingModel[0]) ? " · " : "",
                               a->billingModel), F_MONO, 12, C_TEXT_FAINT);
                if (a->billingUrl[0]) TXT(a->billingUrl, F_MONO, 12, C_CYAN);
            }
        }

        /* Keyed gateway notice: latest show wins, matching clear/TTL removes it. */
        if (a->noticeKey[0] && a->notice[0]) {
            int noticeError = strcmp(a->noticeLevel, "error") == 0;
            Clay_Color noticeColor = noticeError ? C_RED :
                                     (strcmp(a->noticeLevel, "warning") == 0 ? C_AMBER : C_CYAN);
            CLAY(CLAY_ID("GatewayNotice"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 4,
                            .padding = { 12, 12, 8, 8 } },
                .backgroundColor = C_WELL, .cornerRadius = R_ALL(3),
                .border = { .color = noticeColor, .width = CLAY_BORDER_OUTSIDE(1) } }) {
                TXT_NOWRAP(ui_fmt("%s · %s %s", ui_upper(a->noticeLevel),
                                  ui_upper(a->noticeKind), ((a->frame / 7) % 2) ? "◆" : "◇"),
                           F_SMALL_BOLD, 12, noticeColor);
                TXT(a->notice, F_SMALL, 12, C_TEXT_MUTE);
            }
        }

        /* Deterministic MoA status with frame-driven scanner animation. */
        if (a->moaActive) {
            const char *moaStatus = strcmp(a->moaPhase, "aggregator") == 0
                ? ui_fmt("MOA AGGREGATING%s%s", a->moaAggregator[0] ? " · " : "", a->moaAggregator)
                : ui_fmt("MOA REFS %d/%d%s%s", a->moaRefsDone, a->moaRefsTotal,
                         a->moaLabel[0] ? " · " : "", a->moaLabel);
            CLAY(CLAY_ID("MoaProgress"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .childGap = 8, .padding = { 12, 12, 6, 6 },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                .backgroundColor = C_WELL,
                .border = { .color = C_CYAN, .width = { 2, 0, 0, 0, 0 } } }) {
                TXT_NOWRAP(((a->frame / 5) % 2) ? "▰" : "▱", F_SMALL_BOLD, 12, C_CYAN);
                TXT(moaStatus, F_SMALL_BOLD, 12, C_CYAN);
            }
        }

        /* Live activity line while a turn is running. */
        if (a->streaming) {
            CLAY(CLAY_ID("Thinking"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .padding = { 14, 14, 8, 8 }, .childGap = 9 } }) {
                const char *spin = "\xE2\x96\x8C";                 /* ▌ */
                TXT_NOWRAP(((a->frame / 6) % 2) ? spin : " ", F_BODY, 15, C_MAGENTA);
                /* The gateway sends real status here ("waiting on <model> —
                 * 30s with no output yet", "Retrying in 2.7s"), which is long
                 * enough to need wrapping rather than clipping at the edge.
                 * Below it, a silence timer — so a provider that has simply
                 * stopped answering reads as stalled instead of as working. */
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0),
                                                       CLAY_SIZING_FIT(0) },
                                           .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                           .childGap = 4 } }) {
                    int retrying = a->notice[0] &&
                                   (strstr(a->notice, "Retry") || strstr(a->notice, "retry"));
                    TXT(a->thinking[0] ? a->thinking : "thinking...",
                        F_SMALL, 12, retrying ? C_AMBER : C_TEXT_FAINT);

                    float quiet = (float)(a->frame - a->lastFrameAt) * 0.03f;
                    if (quiet > 15.0f) {
                        TXT(ui_fmt("no reply from the model for %ds \xE2\x80\x94 "
                                   "the provider may be busy. Esc to stop.",
                                   (int)quiet),
                            F_SMALL, 12, C_AMBER);
                    }
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ tabs */

/* Tab strip shared by the center panel (CHAT|PREVIEW|FILES|ACTIVITY) and the
 * right rail (PREVIEW|FILES|ACTIVITY). `labels`/`count` pick the set;
 * `selected` is the owning tab index (a->centerTab or a->railTab); `hoverFn`
 * is ui_center_tab_hover or ui_rail_tab_hover so the offset lands on the
 * right field. */
static void ui_tab_strip(const char *idPrefix, const char **labels, int count, int selected,
                          void (*hoverFn)(Clay_ElementId, Clay_PointerData, void *),
                          void *userData) {
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(M_TABS_H) },
                               .childGap = 2 },
                   .border = { .color = C_LINE, .width = { 0, 0, 0, 1, 0 } } }) {
        for (int i = 0; i < count; i++) {
            int active = (i == selected);
            CLAY(CLAY_SIDI(CS(idPrefix), i), {
                .layout = { .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_GROW(0) },
                            .padding = { 14, 14, 0, 0 },
                            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
                .backgroundColor = Clay_Hovered() && !active ? C_WELL : (Clay_Color){ 0, 0, 0, 0 },
                .border = { .color = active ? C_AMBER : (Clay_Color){ 0, 0, 0, 0 },
                            .width = { 0, 0, 0, 2, 0 } } }) {
                Clay_OnHover(hoverFn, userData);
                TXT_NOWRAP(labels[i], F_SMALL_BOLD, 12, active ? C_AMBER : C_TEXT_FAINT);
            }
        }
    }
}

/* Sub-header under the main header: session title on the left, project
 * path on the right — establishes "which agent, which workspace". */
static void ui_center_subheader(App *a) {
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(M_SUBHEADER_H) },
                               .padding = { M_PAD, M_PAD, 0, 0 },
                               .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 10 },
                   .backgroundColor = C_PANEL,
                   .border = { .color = C_LINE, .width = { 0, 0, 0, 1, 0 } } }) {
        TXT_NOWRAP(a->sessionTitle[0] ? ui_upper(a->sessionTitle) : "UNTITLED SESSION",
                   F_SMALL_BOLD, 12, C_TEXT);
        SPACER;
        TXT_NOWRAP(ui_fmt("PROJECT: %s", a->cwd[0] ? ui_shortpath(a->cwd) : "—"),
                   F_SMALL, 12, C_TEXT_FAINT);
    }
}

/* Retro workspace explorer matching the 80s cyberpunk file-manager layout:
 * Top bar: 4 stylized folder nodes (A, B, C, D) with item dots.
 * Split view:
 *   Left column: CWD tracking header + scrollable file/folder list with themed icons.
 *   Right column: Retro terminal viewer window displaying live loaded file preview content! */
static void ui_files_list(App *a, int paneId) {
    CLAY(CLAY_IDI("FilesPanel", paneId), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .padding = CLAY_PADDING_ALL(M_PAD), .childGap = 10 } }) {

        /* Top Folder Bar — 4 retro folder cards (A, B, C, D) */
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                   .childGap = 10 } }) {
            static const char *folderNames[4] = { "A: SYSTEM", "B: SOURCE", "C: ASSETS", "D: DIST" };
            static const char *folderDots[4]  = { "..", "....", "...", "." };
            for (int i = 0; i < 4; i++) {
                CLAY(CLAY_IDI("FolderNode", i + paneId * 4), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .padding = { 10, 10, 6, 6 }, .childGap = 2,
                                .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
                    .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
                    .cornerRadius = R_ALL(4),
                    .border = { .color = Clay_Hovered() ? C_AMBER : C_LINE,
                                .width = CLAY_BORDER_OUTSIDE(1) } }) {
                    CLAY_AUTO_ID({ .layout = { .childGap = 6, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                        TXT_NOWRAP("\xE2\x96\xA4", F_SMALL_BOLD, 12, C_AMBER); /* ▤ */
                        TXT_NOWRAP(folderNames[i], F_SMALL_BOLD, 12, C_TEXT);
                    }
                    TXT_NOWRAP(folderDots[i], F_SMALL_BOLD, 12, C_TEXT_FAINT);
                }
            }
        }

        /* Main Split View: Left File List (~50%) | Right Code Preview Window (~50%) */
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                   .childGap = 12 } }) {

            /* Left Column: Explorer Directory Tree */
            CLAY(CLAY_IDI("FilesTreeColumn", paneId), {
                .layout = { .sizing = { CLAY_SIZING_PERCENT(0.50f), CLAY_SIZING_GROW(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 6 },
                .backgroundColor = C_PANEL, .cornerRadius = R_ALL(4),
                .border = { .color = C_LINE, .width = CLAY_BORDER_OUTSIDE(1) } }) {

                /* CWD tracking header */
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .padding = { 10, 10, 8, 8 }, .childGap = 6,
                                           .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                               .backgroundColor = C_WELL,
                               .border = { .color = C_LINE, .width = { 0, 0, 0, 1, 0 } } }) {
                    TXT_NOWRAP("PATH:", F_SMALL_BOLD, 12, C_TEXT_FAINT);
                    TXT_NOWRAP(a->explorerStatus[0] ? ui_ellipsize(a->explorerStatus, 26) : "—",
                               F_MONO, 12, C_AMBER);
                    SPACER;
                    CLAY(CLAY_IDI("ExplorerUp", paneId), {
                        .layout = { .padding = { 8, 8, 2, 2 },
                                    .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
                        .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
                        .cornerRadius = R_ALL(3),
                        .border = { .color = Clay_Hovered() ? C_AMBER : C_LINE,
                                    .width = CLAY_BORDER_OUTSIDE(1) } }) {
                        Clay_OnHover(ui_explorer_up_hover, a);
                        TXT_NOWRAP("[..] UP", F_SMALL_BOLD, 12,
                                   Clay_Hovered() ? C_AMBER : C_TEXT_MUTE);
                    }
                }

                /* File List Rows */
                CLAY(CLAY_IDI("FilesList", paneId), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .padding = CLAY_PADDING_ALL(8), .childGap = 2 },
                    .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() } }) {

                    if (a->workspaceFileCount == 0) {
                        TXT("DIRECTORY EMPTY — no entries indexed.", F_SMALL, 12, C_TEXT_FAINT);
                    }
                    for (int i = 0; i < a->workspaceFileCount; i++) {
                        WorkspaceFile *wf = &a->workspaceFiles[i];
                        int isSelected = (a->selectedFileName[0] && strcmp(a->selectedFileName, wf->name) == 0);

                        const char *icon;
                        Clay_Color iconColor, nameColor;
                        int iconFont = F_MONO;
                        switch (wf->kind) {
                            case 0:  icon = "\xE2\x96\xB8"; iconColor = C_AMBER;      nameColor = C_TEXT;
                                     iconFont = F_SMALL_BOLD;                                       break; /* ▸ */
                            case 1:  icon = "\xE2\x96\xA0"; iconColor = C_GREEN;      nameColor = C_TEXT; break; /* ■ */
                            case 2:  icon = "\xE2\x96\xA4"; iconColor = C_TEXT;       nameColor = C_TEXT_MUTE; break; /* ▤ */
                            case 3:  icon = "\xE2\x97\x86"; iconColor = C_GREEN;      nameColor = C_TEXT_MUTE; break; /* ◆ */
                            case 4:  icon = "\xE2\x96\xA6"; iconColor = C_GREEN_DIM;  nameColor = C_TEXT_MUTE; break; /* ▦ */
                            case 5:  icon = "\xE2\x96\xB6"; iconColor = C_AMBER;      nameColor = C_TEXT_MUTE; break; /* ▶ */
                            default: icon = "\xC2\xB7";     iconColor = C_TEXT_FAINT; nameColor = C_TEXT_MUTE; break; /* · */
                        }
                        CLAY(CLAY_IDI("FileRow", i + paneId * APP_MAX_WORKSPACE_FILES), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                        .padding = { 6, 6, 4, 4 }, .childGap = 7,
                                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                            .backgroundColor = isSelected ? C_PANEL_HI : (Clay_Hovered() ? C_WELL : (Clay_Color){ 0, 0, 0, 0 }),
                            .cornerRadius = R_ALL(3),
                            .border = { .color = isSelected ? C_GREEN : (Clay_Color){0,0,0,0},
                                        .width = CLAY_BORDER_OUTSIDE(isSelected ? 1 : 0) } }) {
                            Clay_OnHover(ui_file_row_hover, a);
                            TXT_NOWRAP(icon, iconFont, (uint16_t)(wf->kind == 0 ? 12 : 13), iconColor);
                            TXT_NOWRAP(wf->name, F_MONO, 13,
                                       isSelected ? C_GREEN : ((wf->kind == 0 && Clay_Hovered()) ? C_AMBER : nameColor));
                            SPACER;
                            if (wf->kind != 0 && wf->size > 0) {
                                int kb = (wf->size + 1023) / 1024;
                                TXT_NOWRAP(ui_fmt("%d KB", kb < 1 ? 1 : kb), F_SMALL, 12, C_TEXT_FAINT);
                            }
                        }
                    }
                }
            }

            /* Right Column: Code/Terminal Preview Window */
            CLAY(CLAY_IDI("FilePreviewWindow", paneId), {
                .layout = { .sizing = { CLAY_SIZING_PERCENT(0.50f), CLAY_SIZING_GROW(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM },
                .backgroundColor = C_WELL, .cornerRadius = R_ALL(4),
                .border = { .color = C_GREEN, .width = CLAY_BORDER_OUTSIDE(1) } }) {

                /* Window Title Bar + Control Dots (o o o) */
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .padding = { 10, 10, 6, 6 }, .childGap = 6,
                                           .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                               .backgroundColor = C_PANEL,
                               .border = { .color = C_LINE, .width = { 0, 0, 0, 1, 0 } } }) {
                    TXT_NOWRAP("\xE2\x96\x88", F_SMALL, 12, C_GREEN); /* █ */
                    TXT_NOWRAP(a->selectedFileName[0]
                               ? ui_fmt("[ FILE PREVIEW: %s ]", ui_upper(a->selectedFileName))
                               : "[ TERMINAL STREAM ]",
                               F_SMALL_BOLD, 12, C_GREEN);
                    SPACER;
                    /* Retro window control circles (o o o) */
                    TXT_NOWRAP("o o o", F_SMALL_BOLD, 12, C_TEXT_FAINT);
                }

                /* Viewport showing the file content or fallback */
                CLAY(CLAY_IDI("PreviewViewport", paneId), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .padding = CLAY_PADDING_ALL(10), .childGap = 2 },
                    .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() } }) {

                    if (a->filePreviewText[0]) {
                        TXT(a->filePreviewText, F_MONO, 13, C_TEXT);
                    } else {
                        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                                   .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                                   .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER },
                                                   .childGap = 8 } }) {
                            TXT_NOWRAP("\xE2\x96\xA4", F_TITLE, 22, C_LINE);
                            TXT_NOWRAP("NO FILE SELECTED", F_SMALL_BOLD, 12, C_TEXT_FAINT);
                            TXT_NOWRAP("Click any file on the left to load preview.", F_SMALL, 12, C_TEXT_FAINT);
                        }
                    }
                }
            }
        }
    }
}

/* Timestamped agent activity log — shared by the rail's ACTIVITY tab. Newest
 * entries are appended, so the view scrolls to the tail like a log tail -f. */
static void ui_activity_log(App *a, int paneId) {
    CLAY(CLAY_IDI("ActivityLog", paneId), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .padding = CLAY_PADDING_ALL(M_PAD), .childGap = 6 },
        .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() } }) {

        if (a->agentActivityCount == 0) {
            TXT("No activity recorded yet.", F_SMALL, 12, C_TEXT_FAINT);
        }
        for (int i = 0; i < a->agentActivityCount; i++) {
            AgentActivity *act = &a->agentActivity[i];
            CLAY(CLAY_IDI("ActivityRow", i + paneId * APP_MAX_ACTIVITIES), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 2 } }) {
                CLAY(CLAY_IDI("ActivityEntry", i + paneId * APP_MAX_ACTIVITIES), {
                    .layout = { .childGap = 8,
                                           .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                    TXT_NOWRAP(act->timestamp[0] ? act->timestamp : "--:--:--",
                               F_SMALL, 12, C_TEXT_FAINT);
                    TXT_NOWRAP(ui_upper(act->action), F_SMALL_BOLD, 12,
                               act->failed ? C_RED : C_GREEN);
                }
                if (act->detail[0]) {
                    TXT(ui_ellipsize(act->detail, 140), F_MONO, 12,
                        act->failed ? C_RED : C_TEXT_MUTE);
                }
            }
        }
    }
}

/* PREVIEW is a live, full-width inspection surface for the file selected in
 * FILES. The animated telemetry header stays useful before a file is chosen
 * and makes loading/read activity visible instead of presenting a dead panel. */
static void ui_preview_surface(App *a) {
    unsigned sweep = a->frame % 48u;
    Clay_Color pulse = (sweep < 24u) ? C_GREEN : C_GREEN_DIM;
    CLAY(CLAY_ID("PreviewSurface"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 8,
                    .padding = CLAY_PADDING_ALL(M_PAD) },
        .backgroundColor = C_WELL, .cornerRadius = R_ALL(4),
        .border = { .color = pulse, .width = CLAY_BORDER_OUTSIDE(1) } }) {
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                   .padding = { 10, 10, 7, 7 }, .childGap = 8,
                                   .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                       .backgroundColor = C_PANEL,
                       .border = { .color = C_LINE, .width = { 0, 0, 0, 1, 0 } } }) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(4), CLAY_SIZING_FIXED(14) } },
                           .backgroundColor = pulse }) {}
            TXT_NOWRAP(a->selectedFileName[0] ? "LIVE SOURCE PREVIEW" : "PREVIEW ACQUISITION",
                       F_SMALL_BOLD, 12, C_GREEN);
            if (a->selectedFileName[0]) {
                TXT_NOWRAP(ui_upper(ui_ellipsize(a->selectedFileName, 38)), F_MONO, 12, C_AMBER);
            }
            SPACER;
            TXT_NOWRAP(ui_fmt("%04u", sweep), F_MONO, 12, C_TEXT_FAINT);
            TXT_NOWRAP("o o o", F_SMALL_BOLD, 12, C_GREEN_DIM);
        }

        if (a->filePreviewText[0]) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .padding = { 6, 6, 2, 4 }, .childGap = 10 } }) {
                TXT_NOWRAP(ui_ellipsize(a->selectedFilePath, 82), F_MONO, 12, C_TEXT_FAINT);
                SPACER;
                TXT_NOWRAP(ui_fmt("%d LINES", a->filePreviewLineCount), F_SMALL_BOLD, 12, C_GREEN_DIM);
            }
            CLAY(CLAY_ID("PreviewSourceScroll"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                            .padding = CLAY_PADDING_ALL(12) },
                .backgroundColor = C_VOID,
                .clip = { .vertical = true, .horizontal = true,
                          .childOffset = Clay_GetScrollOffset() } }) {
                TXT(a->filePreviewText, F_MONO, 13, C_TEXT);
            }
        } else {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                       .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                       .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER },
                                       .childGap = 8 } }) {
                TXT_NOWRAP(sweep < 24u ? "[ SCANNING WORKSPACE / ]" : "[ SCANNING WORKSPACE \\ ]",
                           F_MONO, 13, pulse);
                TXT_NOWRAP("SELECT A SOURCE FILE FROM THE FILES TAB", F_SMALL_BOLD, 12, C_TEXT_FAINT);
                TXT_NOWRAP("THE PREVIEW FOLLOWS THE AGENT'S ACTIVE WORKING DIRECTORY",
                           F_SMALL, 12, C_TEXT_FAINT);
            }
        }
    }
}

/* Task checklist card — rendered under the transcript when the agent has
 * broken a turn into tracked steps. [x] green when done, amber dot while
 * the active step runs, plain box otherwise. */
static void ui_task_checklist(App *a) {
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 6,
                               .padding = { M_PAD, M_PAD, 8, 10 } } }) {
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                   .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 4,
                                   .padding = CLAY_PADDING_ALL(10) },
                       .backgroundColor = C_WELL, .cornerRadius = R_ALL(M_RADIUS),
                       .border = { .color = C_LINE, .width = CLAY_BORDER_OUTSIDE(1) } }) {

            ui_section_header("TASKS", C_AMBER);

            for (int i = 0; i < a->taskChecklistCount; i++) {
                TaskStep *s = &a->taskChecklist[i];
                Clay_Color boxColor = s->failed ? C_RED : (s->completed ? C_GREEN : C_AMBER);
                CLAY(CLAY_IDI("TaskRow", i), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .childGap = 8,
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                    if (s->completed) {
                        TXT_NOWRAP("\xE2\x9C\x93", F_SMALL_BOLD, 12, boxColor);    /* ✓ */
                    } else if (s->failed) {
                        TXT_NOWRAP("\xE2\x9C\x97", F_SMALL_BOLD, 12, boxColor);    /* ✗ */
                    } else {
                        TXT_NOWRAP("\xE2\x97\x8F", F_SMALL_BOLD, 12, boxColor);    /* ● active */
                    }
                    TXT(s->label, F_SMALL, 12,
                        s->completed ? C_TEXT_MUTE : C_TEXT);
                }
            }
        }
    }
}

/* Queue bar — a thin amber strip when prompts are waiting to be sent. */
static void ui_queue_bar(App *a) {
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(M_QUEUE_H) },
                               .padding = { M_PAD, M_PAD, 0, 0 },
                               .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 8 },
                   .backgroundColor = RGBA8(255, 176, 32, 30) }) {
        TXT_NOWRAP("\xE2\x96\xB2", F_SMALL_BOLD, 12, C_AMBER);      /* ▲ */
        TXT_NOWRAP(ui_fmt("QUEUED %d \xE2\x80\x94 %d message%s waiting",
                           a->queuedCount, a->queuedCount, a->queuedCount == 1 ? "" : "s"),
                   F_SMALL_BOLD, 12, C_AMBER);
    }
}

/* -------------------------------------------------------------- telemetry */

static void ui_stat(const char *label, const char *value, Clay_Color valueColor) {
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 3,
                               .padding = { 0, 0, 0, 9 } } }) {
        TXT_NOWRAP(label, F_SMALL, 12, C_TEXT_FAINT);
        TXT(value, F_SMALL_BOLD, 12, valueColor);
    }
}

/* Horizontal meter, used for context pressure. */
static void ui_meter(float pct, Clay_Color fill) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(6) } },
                   .backgroundColor = C_WELL, .cornerRadius = R_ALL(3) }) {
        if (pct > 0) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_PERCENT(pct / 100.0f),
                                                   CLAY_SIZING_GROW(0) } },
                           .backgroundColor = fill, .cornerRadius = R_ALL(3) }) {}
        }
    }
}

static void ui_rail(App *a) {
    CLAY(CLAY_ID("Rail"), {
        .layout = { .sizing = { CLAY_SIZING_FIXED(M_RAIL_W), CLAY_SIZING_GROW(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM },
        .backgroundColor = C_PANEL,
        .border = { .color = C_LINE, .width = { 1, 0, 0, 0, 0 } } }) {

        {
            static const char *railLabels[UI_TAB_COUNT] = { "PREVIEW", "FILES", "ACTIVITY" };
            ui_tab_strip("RailTab", railLabels, UI_TAB_COUNT, a->railTab, ui_rail_tab_hover, a);
        }

        if (a->railTab == UI_TAB_FILES) {
            ui_files_list(a, 1);
        } else if (a->railTab == UI_TAB_ACTIVITY) {
            ui_activity_log(a, 1);
        } else {
        /* UI_TAB_PREVIEW (default) — telemetry */
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                   .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                   .padding = CLAY_PADDING_ALL(M_PAD), .childGap = 2 } }) {

        ui_section_header("TELEMETRY", C_MAGENTA);

        ui_stat("MODEL",    ui_model_short(a->model), C_CYAN);
        ui_stat("PROVIDER", a->provider[0] ? ui_upper(a->provider) : "—", C_TEXT);
        ui_stat("EFFORT",   a->effort[0] ? ui_upper(a->effort) : "—", C_TEXT);
        ui_stat("APPROVALS", a->approvalMode[0] ? ui_upper(a->approvalMode) : "—",
                (a->approvalMode[0] == 'y') ? C_AMBER : C_TEXT);
        ui_stat("WORKSPACE", ui_ellipsize(ui_shortpath(a->cwd), 24), C_TEXT);

        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                       .backgroundColor = C_LINE }) {}
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(12) } } }) {}

        ui_section_header("CAPABILITY", C_VIOLET);
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                   .childGap = 8, .padding = { 0, 0, 0, 10 } } }) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                       .childGap = 2, .padding = CLAY_PADDING_ALL(8) },
                           .backgroundColor = C_WELL, .cornerRadius = R_ALL(4) }) {
                TXT_NOWRAP(ui_fmt("%d", a->toolCount), F_BOLD, 15, C_AMBER);
                TXT_NOWRAP("TOOLS", F_SMALL, 12, C_TEXT_FAINT);
            }
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                       .childGap = 2, .padding = CLAY_PADDING_ALL(8) },
                           .backgroundColor = C_WELL, .cornerRadius = R_ALL(4) }) {
                TXT_NOWRAP(ui_fmt("%d", a->skillCount), F_BOLD, 15, C_GREEN);
                TXT_NOWRAP("SKILLS", F_SMALL, 12, C_TEXT_FAINT);
            }
        }

        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                       .backgroundColor = C_LINE }) {}
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(12) } } }) {}

        ui_section_header("TOKENS", C_AMBER);
        ui_stat("IN",    ui_fmt("%.0f", a->tokIn),  C_TEXT);
        ui_stat("OUT",   ui_fmt("%.0f", a->tokOut), C_TEXT);
        ui_stat("TOTAL", ui_fmt("%.0f", a->tokTotal), C_CYAN);

        if (a->contextKnown) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                       .childGap = 5 } }) {
                TXT_NOWRAP(a->contextMax > 0
                           ? ui_fmt("CONTEXT  %.0f%% · %.0f / %.0f", a->ctxPct, a->contextUsed, a->contextMax)
                           : ui_fmt("CONTEXT  %.0f%%", a->ctxPct),
                           F_SMALL, 12, C_TEXT_FAINT);
                ui_meter((float)a->ctxPct,
                         a->ctxPct > 80 ? C_RED : (a->ctxPct > 55 ? C_AMBER : C_CYAN));
            }
        } else {
            ui_stat("CONTEXT", "UNKNOWN", C_TEXT_FAINT);
        }

        SPACER;

        /* Connection footer */
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                   .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 4,
                                   .padding = CLAY_PADDING_ALL(9) },
                       .backgroundColor = C_WELL, .cornerRadius = R_ALL(4) }) {
            TXT_NOWRAP("GATEWAY", F_SMALL, 12, C_TEXT_FAINT);
            TXT(a->status[0] ? a->status : "starting...", F_SMALL, 12,
                a->failed ? C_RED : C_GREEN);
        }
        }
        }
    }
}

/* --------------------------------------------------------------- composer */

static void ui_composer(App *a) {
    int canSend = a->connected && !a->streaming && a->sessionId[0];

    static char draft[8192];
    const char *text = str_c(&a->composer);
    int caret = a->caret;
    if (caret > a->composer.len) caret = a->composer.len;

    int n = (int)strlen(text);
    if (n > (int)sizeof(draft) - 8) n = (int)sizeof(draft) - 8;
    if (caret > n) caret = n;
    memcpy(draft, text, (size_t)caret);
    memcpy(draft + caret, "\xE2\x96\x8C", 3);              /* ▌ */
    memcpy(draft + caret + 3, text + caret, (size_t)(n - caret));
    draft[n + 3] = '\0';

    CLAY(CLAY_ID("Composer"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0, M_COMPOSER_H) },
                    .padding = { M_PAD, M_PAD, 10, 10 }, .childGap = 10,
                    .layoutDirection = CLAY_TOP_TO_BOTTOM },
        .backgroundColor = C_PANEL,
        .border = { .color = C_LINE, .width = { 0, 0, 1, 0, 0 } } }) {

        CLAY(CLAY_ID("Well"), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(46) },
                        .padding = { 12, 12, 11, 11 }, .childGap = 10 },
            .backgroundColor = C_WELL, .cornerRadius = R_ALL(M_RADIUS),
            .border = { .color = canSend ? C_CYAN_DIM : C_LINE,
                        .width = CLAY_BORDER_OUTSIDE(1) } }) {

            TXT_NOWRAP("\xE2\x96\xB6", F_BODY, 15, canSend ? C_CYAN : C_TEXT_FAINT);  /* ▶ */

            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } } }) {
                if (a->composer.len == 0 && a->streaming) {
                    TXT("Working — press Esc to interrupt.", F_BODY, 15, C_TEXT_FAINT);
                } else if (a->composer.len == 0 && !a->connected) {
                    TXT("Connecting to agent gateway...", F_BODY, 15, C_TEXT_FAINT);
                } else {
                    TXT(draft, F_BODY, 15, C_TEXT);
                }
            }

            CLAY_AUTO_ID({ .layout = { .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                                       .padding = { 10, 4, 4, 4 } } }) {
                TXT_NOWRAP(a->streaming ? "ESC STOP" : "ENTER SEND", F_SMALL, 12,
                           a->streaming ? C_AMBER : C_TEXT_FAINT);
            }
        }

        /* model pill + explicit send button, right-aligned under the well */
        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                   .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                                   .childGap = 8 } }) {
            SPACER;
            CLAY(CLAY_ID("ModelPill"), {
                .layout = { .padding = { 10, 10, 5, 5 }, .childGap = 6,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
                .cornerRadius = R_ALL(4),
                .border = { .color = Clay_Hovered() ? C_AMBER : C_LINE,
                            .width = CLAY_BORDER_OUTSIDE(1) } }) {
                Clay_OnHover(ui_model_picker_toggle_hover, a);
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_FIXED(6) } },
                               .backgroundColor = C_GREEN, .cornerRadius = R_ALL(3) }) {}
                TXT_NOWRAP(ui_upper(a->modelName[0] ? a->modelName : "MODEL"),
                           F_SMALL_BOLD, 12, Clay_Hovered() ? C_AMBER : C_TEXT);
                TXT_NOWRAP("\xE2\x96\xBE", F_SMALL, 12, C_TEXT_FAINT); /* ▾ */
            }
            CLAY(CLAY_ID("SendButton"), {
                .layout = { .padding = { 14, 14, 7, 7 }, .childGap = 6,
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                .backgroundColor = canSend && Clay_Hovered() ? C_PANEL_HI : C_WELL,
                .cornerRadius = R_ALL(4),
                .border = { .color = canSend && Clay_Hovered() ? C_AMBER : C_LINE,
                            .width = CLAY_BORDER_OUTSIDE(1) } }) {
                Clay_OnHover(ui_send_hover, a);
                TXT_NOWRAP("SEND", F_SMALL_BOLD, 12, canSend ? C_TEXT : C_TEXT_FAINT);
                TXT_NOWRAP("\xE2\x96\xB6", F_SMALL_BOLD, 12, canSend ? C_AMBER : C_TEXT_FAINT); /* ▶ */
            }
        }
    }
}

/* -------------------------------------------------------------- overlays */

/* Clarification and credential capture share one blocking shell, but the copy,
 * color and field treatment make the security boundary unmistakable. */
static void ui_interactive_prompt(App *a) {
    int masked = a->interactiveKind != INTERACTIVE_CLARIFY;
    const char *title = a->interactiveKind == INTERACTIVE_CLARIFY ? "CLARIFICATION REQUIRED" :
                        a->interactiveKind == INTERACTIVE_SUDO ? "SUDO AUTHENTICATION" :
                        "SECRET CREDENTIAL";
    Clay_Color tone = a->interactiveKind == INTERACTIVE_CLARIFY ? C_AMBER : C_RED;
    CLAY(CLAY_ID("InteractiveScrim"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
        .floating = { .attachTo = CLAY_ATTACH_TO_ROOT },
        .backgroundColor = RGBA8(4, 3, 10, 215) }) {
        CLAY(CLAY_ID("InteractiveCard"), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(600), CLAY_SIZING_FIT(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 13,
                        .padding = CLAY_PADDING_ALL(22) },
            .backgroundColor = C_PANEL, .cornerRadius = R_ALL(8),
            .border = { .color = tone, .width = CLAY_BORDER_OUTSIDE(1) } }) {
            CLAY_AUTO_ID({ .layout = { .childGap = 9 } }) {
                TXT_NOWRAP((a->frame / 12) % 2 ? "■" : "□", F_SMALL_BOLD, 12, tone);
                TXT_NOWRAP(title, F_SMALL_BOLD, 12, tone);
                TXT_NOWRAP("AGENT BLOCKED", F_SMALL, 11, C_TEXT_FAINT);
            }
            TXT(a->interactiveQuestion, F_BODY, 15, C_TEXT);
            if (a->interactiveKind == INTERACTIVE_CLARIFY && a->interactiveChoiceCount > 0) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 7 } }) {
                    for (int i = 0; i < a->interactiveChoiceCount; i++) {
                        CLAY(CLAY_IDI("InteractiveChoice", i), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                        .padding = { 12, 12, 9, 9 }, .childGap = 8 },
                            .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
                            .border = { .color = Clay_Hovered() ? C_AMBER : C_LINE,
                                        .width = CLAY_BORDER_OUTSIDE(1) } }) {
                            Clay_OnHover(ui_interactive_choice_hover, a);
                            TXT_NOWRAP(ui_fmt("%d", i + 1), F_SMALL_BOLD, 12, C_AMBER);
                            TXT(a->interactiveChoices[i], F_BODY, 13, C_TEXT);
                        }
                    }
                }
            }
            CLAY(CLAY_ID("InteractiveInput"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(44) },
                            .padding = CLAY_PADDING_ALL(12),
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
                .backgroundColor = C_WELL, .cornerRadius = R_ALL(4),
                .border = { .color = (a->frame / 15) % 2 ? tone : C_LINE,
                            .width = CLAY_BORDER_OUTSIDE(1) } }) {
                if (masked) {
                    if (a->interactiveInputLen == 0) TXT_NOWRAP("PASSWORD / SECRET (MASKED)", F_MONO, 13, C_TEXT_FAINT);
                    else for (int i = 0; i < a->interactiveInputLen && i < 48; i++)
                        TXT_NOWRAP("•", F_MONO, 13, tone);
                } else {
                    TXT(a->interactiveInputLen ? a->interactiveInput : "Type a free-form answer...",
                        F_MONO, 13, a->interactiveInputLen ? C_TEXT : C_TEXT_FAINT);
                }
            }
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .childGap = 9 } }) {
                CLAY(CLAY_ID("InteractiveCancel"), {
                    .layout = { .padding = { 14, 14, 9, 9 } }, .backgroundColor = C_WELL,
                    .border = { .color = C_LINE, .width = CLAY_BORDER_OUTSIDE(1) } }) {
                    Clay_OnHover(ui_interactive_cancel_hover, a);
                    TXT_NOWRAP("ESC CANCEL", F_SMALL_BOLD, 12, C_TEXT_MUTE);
                }
                CLAY(CLAY_ID("InteractiveSubmit"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .padding = { 14, 14, 9, 9 },
                                .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
                    .backgroundColor = C_WELL,
                    .border = { .color = tone, .width = CLAY_BORDER_OUTSIDE(1) } }) {
                    Clay_OnHover(ui_interactive_submit_hover, a);
                    TXT_NOWRAP("ENTER RESPOND", F_SMALL_BOLD, 12, tone);
                }
            }
            if (masked) TXT_NOWRAP("VALUE IS VOLATILE • NEVER LOGGED • MEMORY SCRUBBED", F_SMALL, 11, C_TEXT_FAINT);
        }
    }
}

/* Approval gate. The agent is blocked until this resolves, so it takes over. */
static void ui_approval(App *a) {
    CLAY(CLAY_ID("ApprovalScrim"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
        .floating = { .attachTo = CLAY_ATTACH_TO_ROOT },
        .backgroundColor = RGBA8(4, 3, 10, 205) }) {

        CLAY(CLAY_ID("ApprovalCard"), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(560), CLAY_SIZING_FIT(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 14,
                        .padding = CLAY_PADDING_ALL(22) },
            .backgroundColor = C_PANEL, .cornerRadius = R_ALL(8),
            .border = { .color = C_AMBER, .width = CLAY_BORDER_OUTSIDE(1) } }) {

            CLAY_AUTO_ID({ .layout = { .childGap = 9,
                                       .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(3),
                                                       CLAY_SIZING_FIXED(13) } },
                               .backgroundColor = C_AMBER }) {}
                TXT_NOWRAP("PERMISSION REQUIRED", F_SMALL_BOLD, 12, C_AMBER);
            }

            TXT(ui_fmt("Hermes wants to run %s.", a->approvalTitle), F_BODY, 15, C_TEXT);

            if (a->approvalBody[0]) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .padding = CLAY_PADDING_ALL(12) },
                               .backgroundColor = C_WELL, .cornerRadius = R_ALL(4),
                               .border = { .color = C_LINE, .width = CLAY_BORDER_OUTSIDE(1) } }) {
                    TXT(a->approvalBody, F_MONO, 13, C_TEXT_MUTE);
                }
            }

            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .childGap = 9 } }) {
                for (int i = 0; i < a->choiceCount; i++) {
                    int deny = (strcmp(a->choices[i], "deny") == 0);
                    Clay_Color tone = deny ? C_RED : C_GREEN;
                    CLAY(CLAY_IDI("ApprovalChoice", i), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                    .padding = { 14, 14, 10, 10 }, .childGap = 7,
                                    .childAlignment = { CLAY_ALIGN_X_CENTER,
                                                        CLAY_ALIGN_Y_CENTER } },
                        .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
                        .cornerRadius = R_ALL(4),
                        .border = { .color = Clay_Hovered() ? tone : C_LINE,
                                    .width = CLAY_BORDER_OUTSIDE(1) } }) {
                        Clay_OnHover(ui_approval_choice_hover, a);
                        TXT_NOWRAP(ui_fmt("%d", i + 1), F_SMALL_BOLD, 12, tone);
                        TXT_NOWRAP(ui_upper(a->choices[i]), F_SMALL_BOLD, 12, C_TEXT);
                    }
                }
            }

            TXT_NOWRAP("Press 1-4 to choose, or click.", F_SMALL, 12, C_TEXT_FAINT);
        }
    }
}

typedef struct { const char *key, *what; } HelpRow;

static void ui_help(App *a) {
    static const HelpRow rows[] = {
        { "Enter",        "Send the message"                  },
        { "Shift+Enter",  "New line"                          },
        { "Esc",          "Interrupt the running turn"        },
        { "Ctrl+N",       "New session"                       },
        { "Ctrl+L",       "Clear the transcript view"         },
        { "Up / Down",    "Scroll the transcript"             },
        { "Ctrl+V",       "Paste"                             },
        { "F1",           "Toggle this help"                  },
        { "F12",          "Clay layout debugger"              },
    };
    (void)a;

    CLAY(CLAY_ID("HelpScrim"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
        .floating = { .attachTo = CLAY_ATTACH_TO_ROOT },
        .backgroundColor = RGBA8(4, 3, 10, 200) }) {

        CLAY(CLAY_ID("HelpCard"), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(430), CLAY_SIZING_FIT(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 9,
                        .padding = CLAY_PADDING_ALL(22) },
            .backgroundColor = C_PANEL, .cornerRadius = R_ALL(8),
            .border = { .color = C_CYAN, .width = CLAY_BORDER_OUTSIDE(1) } }) {

            ui_section_header("KEYBOARD", C_CYAN);
            for (int i = 0; i < (int)(sizeof(rows) / sizeof(rows[0])); i++) {
                CLAY(CLAY_IDI("HelpRow", i), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .childGap = 12 } }) {
                    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(110),
                                                           CLAY_SIZING_FIT(0) } } }) {
                        TXT_NOWRAP(rows[i].key, F_SMALL_BOLD, 12, C_CYAN);
                    }
                    TXT(rows[i].what, F_SMALL, 12, C_TEXT_MUTE);
                }
            }
        }
    }
}

/* ---------------------------------------------------------- module panel */

/* [ON]/[OFF] toggle chip shared by SKILLS / CRON / SETTINGS rows. The chip is
 * decorative — the whole row carries the hover callback — but it reads as the
 * switch. */
static void ui_toggle_chip(int on) {
    CLAY_AUTO_ID({ .layout = { .padding = { 7, 7, 2, 2 },
                               .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
                   .backgroundColor = on ? RGBA8(38, 255, 130, 26) : C_WELL,
                   .cornerRadius = R_ALL(3),
                   .border = { .color = on ? C_GREEN : C_LINE_SOFT,
                               .width = CLAY_BORDER_OUTSIDE(1) } }) {
        TXT_NOWRAP(on ? "[ON]" : "[OFF]", F_SMALL_BOLD, 12,
                   on ? C_GREEN : C_TEXT_FAINT);
    }
}

/* AGENTS — reasoning effort chips + the agent roster + model footer. */
static void ui_module_agents(App *a) {
    ui_section_header("REASONING EFFORT", C_AMBER);
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .childGap = 6, .padding = { 0, 0, 0, 12 } } }) {
        for (int i = 0; i < a->effortCount; i++) {
            int sel = (i == a->effortSelected);
            int pending = a->effortPending && i == a->effortTarget;
            CLAY(CLAY_IDI("EffortChip", i), {
                .layout = { .padding = { 12, 12, 6, 6 },
                            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
                .backgroundColor = sel ? C_PANEL_HI : (Clay_Hovered() ? C_WELL : C_PANEL),
                .cornerRadius = R_ALL(4),
                .border = { .color = pending ? (((a->frame / 6) % 2) ? C_AMBER : C_LINE) :
                                           (sel ? C_AMBER : (Clay_Hovered() ? C_GREEN_DIM : C_LINE)),
                            .width = CLAY_BORDER_OUTSIDE(1) } }) {
                Clay_OnHover(ui_effort_hover, a);
                TXT_NOWRAP(ui_upper(a->effortLevels[i]), F_SMALL_BOLD, 12,
                           (sel || pending) ? C_AMBER : C_TEXT_MUTE);
            }
        }
    }
    if (a->effortPending || a->policyMessage[0])
        TXT(a->policyMessage, F_SMALL, 12, a->effortPending ? C_AMBER : C_TEXT_MUTE);

    ui_section_header("AGENT ROSTER", C_GREEN);
    for (int i = 0; i < a->agentCount; i++) {
        CLAY(CLAY_IDI("AgentRow", i), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 3,
                        .padding = { 10, 10, 8, 8 } },
            .backgroundColor = (Clay_Color){ 0, 0, 0, 0 },
            .cornerRadius = R_ALL(4) }) {
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .childGap = 8,
                                       .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                TXT_NOWRAP("\xE2\x96\xB8", F_SMALL, 12,
                           a->agentList[i].isActive ? C_GREEN : C_LINE_SOFT); /* ▸ */
                TXT_NOWRAP(ui_upper(a->agentList[i].name), F_SMALL_BOLD, 12, C_GREEN);
                if (a->agentList[i].isActive) {
                    CLAY_AUTO_ID({ .layout = { .padding = { 6, 6, 1, 1 } },
                                   .backgroundColor = RGBA8(38, 255, 130, 26),
                                   .cornerRadius = R_ALL(3),
                                   .border = { .color = C_GREEN,
                                               .width = CLAY_BORDER_OUTSIDE(1) } }) {
                        TXT_NOWRAP("RUNNING", F_SMALL_BOLD, 12, C_GREEN);
                    }
                }
            }
            if (a->agentList[i].desc[0]) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .padding = { 14, 0, 0, 0 } } }) {
                    TXT(a->agentList[i].desc, F_SMALL, 12, C_TEXT_MUTE);
                }
            }
        }
    }
    if (a->agentCount == 0) {
        TXT("NO AGENTS REGISTERED.", F_SMALL, 12, C_TEXT_FAINT);
    }

    /* footer — opens the same live provider-grouped model picker */
    CLAY(CLAY_ID("AgentsModelPicker"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childGap = 8, .padding = { 10, 10, 8, 8 },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
        .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
        .cornerRadius = R_ALL(4),
        .border = { .color = Clay_Hovered() ? C_CYAN : C_LINE,
                    .width = CLAY_BORDER_OUTSIDE(1) } }) {
        Clay_OnHover(ui_agents_model_hover, a);
        TXT_NOWRAP("MODEL", F_SMALL, 12, C_TEXT_FAINT);
        TXT_NOWRAP(a->model[0] ? ui_ellipsize(a->model, 30) : "\xE2\x80\x94",
                   F_MONO, 13, C_CYAN);
        SPACER;
        TXT_NOWRAP(a->provider[0] ? ui_upper(a->provider) : "\xE2\x80\x94",
                   F_SMALL_BOLD, 12, C_TEXT_MUTE);
        TXT_NOWRAP("\xE2\x96\xBE", F_SMALL, 12,
                   Clay_Hovered() ? C_CYAN : C_TEXT_FAINT); /* ▾ */
    }
}

/* SKILLS — ordinary skills are informational; plugin rows are actionable. */
static void ui_module_skills(App *a) {
    if (a->skillListCount == 0) {
        TXT("NO SKILLS DETECTED \xE2\x80\x94 install plugins to extend Hermes utility.",
            F_SMALL, 12, C_TEXT_FAINT);
    }
    for (int i = 0; i < a->skillListCount; i++) {
        CLAY(CLAY_IDI("SkillRow", i), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 3,
                        .padding = { 10, 10, 7, 7 } },
            .backgroundColor = (a->skillList[i].isPlugin && Clay_Hovered()) ? C_WELL : (Clay_Color){ 0, 0, 0, 0 },
            .cornerRadius = R_ALL(4) }) {
            if (a->skillList[i].isPlugin) Clay_OnHover(ui_skill_row_hover, a);
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .childGap = 8,
                                       .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                if (a->skillList[i].isPlugin) {
                    if (a->pluginTogglePending && a->skillList[i].pending)
                        TXT_NOWRAP(((a->frame / 6) % 2) ? "[....]" : "[..  ]", F_SMALL_BOLD, 12, C_AMBER);
                    else ui_toggle_chip(a->skillList[i].enabled);
                } else {
                    TXT_NOWRAP("[LOADED]", F_SMALL_BOLD, 12, C_TEXT_FAINT);
                }
                TXT_NOWRAP(a->skillList[i].name, F_SMALL_BOLD, 12,
                           a->skillList[i].enabled ? C_TEXT : C_TEXT_FAINT);
                if (a->skillList[i].isPlugin) {
                    CLAY_AUTO_ID({ .layout = { .padding = { 6, 6, 1, 1 } },
                                   .backgroundColor = C_PANEL_HI, .cornerRadius = R_ALL(3),
                                   .border = { .color = C_VIOLET,
                                               .width = CLAY_BORDER_OUTSIDE(1) } }) {
                        TXT_NOWRAP("PLUGIN", F_SMALL_BOLD, 12, C_VIOLET);
                    }
                }
            }
            if (a->skillList[i].desc[0]) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .padding = { 14, 0, 0, 0 } } }) {
                    TXT(a->skillList[i].desc, F_SMALL, 12, C_TEXT_MUTE);
                }
            }
        }
    }
}

/* MEMORY — the .md files injected into Hermes context; click opens them. */
static void ui_module_memory(App *a) {
    if (a->memoryCount == 0) {
        TXT("NO MEMORY FILES FOUND.", F_SMALL, 12, C_TEXT_FAINT);
    }
    for (int i = 0; i < a->memoryCount; i++) {
        CLAY(CLAY_IDI("MemoryRow", i), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .padding = { 10, 10, 7, 7 }, .childGap = 8,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
            .backgroundColor = Clay_Hovered() ? C_WELL : (Clay_Color){ 0, 0, 0, 0 },
            .cornerRadius = R_ALL(4) }) {
            Clay_OnHover(ui_memory_row_hover, a);
            TXT_NOWRAP("\xE2\x96\xA0", F_SMALL, 12,
                       Clay_Hovered() ? C_GREEN : C_GREEN_DIM);            /* ■ */
            TXT_NOWRAP(a->memoryList[i].name, F_SMALL_BOLD, 12, C_GREEN);
            SPACER;
            TXT_NOWRAP(ui_fmt("%d KB", a->memoryList[i].sizeKb), F_MONO, 12, C_TEXT_FAINT);
            TXT_NOWRAP(a->memoryList[i].modified[0] ? a->memoryList[i].modified : "\xE2\x80\x94",
                       F_MONO, 12, C_TEXT_FAINT);
        }
    }
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .padding = { 10, 10, 8, 4 } } }) {
        TXT("Click a file to open in your editor. These .md files are injected "
            "into Hermes context.", F_SMALL, 12, C_TEXT_FAINT);
    }
}

/* CRON — scheduled job toggles. */
static void ui_module_cron(App *a) {
    if (a->cronCount == 0) {
        TXT("NO SCHEDULED JOBS. Cron jobs let Hermes run tasks on a timer.",
            F_SMALL, 12, C_TEXT_FAINT);
    }
    for (int i = 0; i < a->cronCount; i++) {
        CLAY(CLAY_IDI("CronRow", i), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 3,
                        .padding = { 10, 10, 7, 7 } },
            .backgroundColor = Clay_Hovered() ? C_WELL : (Clay_Color){ 0, 0, 0, 0 },
            .cornerRadius = R_ALL(4) }) {
            if (!a->cronList[i].pending) Clay_OnHover(ui_cron_row_hover, a);
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .childGap = 8,
                                       .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                if (a->cronTogglePending && a->cronList[i].pending)
                    TXT_NOWRAP(((a->frame / 6) % 2) ? "[....]" : "[..  ]", F_SMALL_BOLD, 12, C_AMBER);
                else ui_toggle_chip(a->cronList[i].enabled);
                TXT_NOWRAP(a->cronList[i].id, F_SMALL_BOLD, 12,
                           a->cronList[i].enabled ? C_TEXT : C_TEXT_FAINT);
                SPACER;
                TXT_NOWRAP(a->cronList[i].schedule, F_MONO, 12, C_AMBER);
            }
            if (a->cronList[i].command[0]) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .padding = { 14, 0, 0, 0 } } }) {
                    TXT_NOWRAP(ui_ellipsize(a->cronList[i].command, 68),
                               F_MONO, 12, C_TEXT_MUTE);
                }
            }
        }
    }
}

/* SETTINGS — live interface toggles + agent config summary. Row order must
 * match app_setting_toggle's index mapping in app.h. */
static void ui_module_settings(App *a) {
    static const char *labels[6] = {
        "CRT SCANLINES", "AUTO-FOLLOW TRANSCRIPT", "SHOW REASONING BLOCKS",
        "COMPACT MODE", "AUTO-OPEN AVATAR", "24H CLOCK",
    };
    int values[6];
    values[0] = a->uiSettings.crtOverlay;
    values[1] = a->uiSettings.autoFollow;
    values[2] = a->uiSettings.showReasoning;
    values[3] = a->uiSettings.compactMode;
    values[4] = a->uiSettings.avatarAutoOpen;
    values[5] = a->uiSettings.clock24h;

    ui_section_header("INTERFACE", C_CYAN);
    for (int i = 0; i < 6; i++) {
        CLAY(CLAY_IDI("SettingRow", i), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                        .padding = { 10, 10, 7, 7 }, .childGap = 8,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
            .backgroundColor = Clay_Hovered() ? C_WELL : (Clay_Color){ 0, 0, 0, 0 },
            .cornerRadius = R_ALL(4) }) {
            Clay_OnHover(ui_setting_row_hover, a);
            TXT_NOWRAP(labels[i], F_SMALL_BOLD, 12,
                       values[i] ? C_TEXT : C_TEXT_MUTE);
            SPACER;
            ui_toggle_chip(values[i]);
        }
    }

    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(10) } } }) {}
    ui_section_header("GLOBAL POLICY — WARNING: CHANGES ALL SESSIONS", C_AMBER);
    TXT_NOWRAP(ui_fmt("APPROVAL MODE: %s%s",
                      a->approvalMode[0] ? ui_upper(a->approvalMode) : "MANUAL",
                      a->approvalModePending ? " [PENDING]" : ""),
               F_SMALL_BOLD, 12, C_AMBER);
    if (a->policyMessage[0]) TXT(a->policyMessage, F_SMALL, 12, C_TEXT_MUTE);

    ui_section_header("AGENT CONFIG", C_AMBER);
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .padding = CLAY_PADDING_ALL(10) },
                   .backgroundColor = C_WELL, .cornerRadius = R_ALL(4),
                   .border = { .color = C_LINE, .width = CLAY_BORDER_OUTSIDE(1) } }) {
        TXT(a->settingsAgentSummary[0] ? a->settingsAgentSummary : "\xE2\x80\x94",
            F_MONO, 12, C_TEXT_MUTE);
    }
}

/* The floating module panel — a centered CRT card over a dim scrim. */
static void ui_module_panel(App *a) {
    static const char *titles[] = { "", "AGENTS", "SKILLS", "MEMORY", "CRON", "SETTINGS" };
    int which = a->activeModule;
    if (which < MOD_AGENTS || which > MOD_SETTINGS) return;

    CLAY(CLAY_ID("ModuleScrim"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
        .floating = { .attachTo = CLAY_ATTACH_TO_ROOT },
        .backgroundColor = RGBA8(2, 8, 4, 200) }) {
        Clay_OnHover(ui_module_scrim_hover, a);

        CLAY(CLAY_ID("ModuleCard"), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(640), CLAY_SIZING_FIT(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 10,
                        .padding = CLAY_PADDING_ALL(20) },
            .backgroundColor = C_PANEL, .cornerRadius = R_ALL(8),
            .border = { .color = C_GREEN_DIM, .width = CLAY_BORDER_OUTSIDE(1) } }) {

            /* header — neon tick, title, spinner while loading, [X] close */
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .childGap = 9,
                                       .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(3),
                                                       CLAY_SIZING_FIXED(13) } },
                               .backgroundColor = C_GREEN }) {}
                TXT_NOWRAP(ui_fmt("MODULE :: %s", titles[which]), F_SMALL_BOLD, 12, C_GREEN);
                if (a->moduleLoading) {
                    static const char *spin[4] = {
                        "\xE2\x97\x93", "\xE2\x97\x91", "\xE2\x97\x92", "\xE2\x97\x90" }; /* ◓◑◒◐ */
                    TXT_NOWRAP(spin[(a->frame / 5) % 4], F_SMALL_BOLD, 12, C_AMBER);
                }
                SPACER;
                CLAY(CLAY_ID("ModuleClose"), {
                    .layout = { .padding = { 8, 8, 3, 3 },
                                .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
                    .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
                    .cornerRadius = R_ALL(3),
                    .border = { .color = Clay_Hovered() ? C_RED : C_LINE,
                                .width = CLAY_BORDER_OUTSIDE(1) } }) {
                    Clay_OnHover(ui_module_close_hover, a);
                    TXT_NOWRAP("[X]", F_SMALL_BOLD, 12,
                               Clay_Hovered() ? C_RED : C_TEXT_FAINT);
                }
            }

            if (a->moduleError[0]) {
                TXT(a->moduleError, F_SMALL, 12, C_AMBER);
            }

            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0),
                                                   CLAY_SIZING_FIXED(1) } },
                           .backgroundColor = C_LINE }) {}

            /* body — scrolls when the roster/skill list outgrows the card */
            CLAY(CLAY_ID("ModuleBody"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0, 420) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 4 },
                .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() } }) {
                if      (which == MOD_AGENTS)   ui_module_agents(a);
                else if (which == MOD_SKILLS)   ui_module_skills(a);
                else if (which == MOD_MEMORY)   ui_module_memory(a);
                else if (which == MOD_CRON)     ui_module_cron(a);
                else                            ui_module_settings(a);
            }

            TXT_NOWRAP("ESC OR [X] TO CLOSE", F_SMALL, 12, C_TEXT_FAINT);
        }
    }
}

/* Shown when the gateway is not reachable, either at launch or after a drop. */
static void ui_fatal(App *a) {
    CLAY(CLAY_ID("FatalScrim"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
        .floating = { .attachTo = CLAY_ATTACH_TO_ROOT },
        .backgroundColor = RGBA8(4, 3, 10, 220) }) {
        CLAY(CLAY_ID("FatalCard"), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(560), CLAY_SIZING_FIT(0) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 14,
                        .padding = CLAY_PADDING_ALL(22) },
            .backgroundColor = C_PANEL, .cornerRadius = R_ALL(8),
            .border = { .color = C_RED, .width = CLAY_BORDER_OUTSIDE(1) } }) {

            ui_section_header(a->everConnected ? "LINK LOST" : "CANNOT REACH HERMES", C_RED);
            TXT(a->everConnected
                    ? "The Hermes gateway stopped responding. Reconnecting starts a "
                      "fresh agent process; your saved sessions are unaffected."
                    : (a->gw.lastError[0] ? a->gw.lastError : a->status),
                F_BODY, 15, C_TEXT_MUTE);

            if (a->gw.logPath[0]) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .padding = CLAY_PADDING_ALL(10) },
                               .backgroundColor = C_WELL, .cornerRadius = R_ALL(4) }) {
                    TXT(ui_fmt("Gateway log: %s", a->gw.logPath), F_MONO, 13, C_TEXT_FAINT);
                }
            }

            CLAY(CLAY_ID("Reconnect"), {
                .layout = { .sizing = { CLAY_SIZING_FIT(160), CLAY_SIZING_FIT(0) },
                            .padding = { 16, 16, 10, 10 }, .childGap = 8,
                            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
                .backgroundColor = Clay_Hovered() ? C_PANEL_HI : C_WELL,
                .cornerRadius = R_ALL(4),
                .border = { .color = Clay_Hovered() ? C_GREEN : C_LINE,
                            .width = CLAY_BORDER_OUTSIDE(1) } }) {
                Clay_OnHover(ui_reconnect_hover, a);
                TXT_NOWRAP("RECONNECT", F_SMALL_BOLD, 12, C_GREEN);
                TXT_NOWRAP("(R)", F_SMALL, 12, C_TEXT_FAINT);
            }
        }
    }
}

static void ui_model_picker_popup(App *a) {
    if (!a || !a->showModelPicker) return;

    CLAY(CLAY_ID("ModelPickerScrim"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } },
        .floating = { .attachTo = CLAY_ATTACH_TO_ROOT },
        .backgroundColor = RGBA8(2, 8, 4, 180) }) {
        Clay_OnHover(ui_model_picker_close_hover, a);

        CLAY(CLAY_ID("ModelPickerCard"), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(560), CLAY_SIZING_FIT(0, 560) },
                        .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 10,
                        .padding = CLAY_PADDING_ALL(18) },
            .backgroundColor = C_PANEL, .cornerRadius = R_ALL(8),
            .border = { .color = a->modelSwitchPending ? C_AMBER : C_CYAN,
                        .width = CLAY_BORDER_OUTSIDE(1) } }) {

            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                       .childGap = 8,
                                       .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(3), CLAY_SIZING_FIXED(13) } },
                               .backgroundColor = a->modelSwitchPending ? C_AMBER : C_CYAN }) {}
                TXT_NOWRAP("LIVE MODEL INVENTORY", F_SMALL_BOLD, 12,
                           a->modelSwitchPending ? C_AMBER : C_CYAN);
                if (a->modelOptionsLoading || a->modelSwitchPending) {
                    static const char *spin[4] = {
                        "\xE2\x97\x93", "\xE2\x97\x91", "\xE2\x97\x92", "\xE2\x97\x90" }; /* ◓◑◒◐ */
                    TXT_NOWRAP(spin[(a->frame / 5) % 4], F_SMALL_BOLD, 12, C_AMBER);
                    TXT_NOWRAP(a->modelOptionsLoading ? "LOADING PROVIDERS" : "APPLYING CONFIG",
                               F_SMALL_BOLD, 12, C_AMBER);
                }
                SPACER;
                TXT_NOWRAP("[ESC / CLICK OUTSIDE]", F_SMALL, 12, C_TEXT_FAINT);
            }

            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } },
                           .backgroundColor = C_LINE }) {}

            /* This is the only growing region in the bounded card. Clay routes
             * wheel input to it and retains an independent vertical offset. */
            CLAY(CLAY_ID("ModelPickerList"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0, 410) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 4,
                            .padding = { 0, 4, 0, 0 } },
                .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() } }) {
                if (a->modelOptionsLoading && a->availableModelCount == 0) {
                    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(96) },
                                               .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                               .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER },
                                               .childGap = 7 } }) {
                        TXT_NOWRAP(((a->frame / 8) % 2) ? "[ ACQUIRING CATALOG ]" : "[ ACQUIRING CATALOG . ]",
                                   F_MONO, 13, C_AMBER);
                        TXT_NOWRAP("QUERYING AUTHENTICATED PROVIDERS", F_SMALL, 12, C_TEXT_FAINT);
                    }
                } else if (a->availableModelCount == 0) {
                    TXT("NO MODELS RETURNED BY THE GATEWAY.", F_SMALL, 12, C_TEXT_FAINT);
                }

                for (int i = 0; i < a->availableModelCount; i++) {
                    int isSelected = (i == a->selectedModelIdx);
                    int isTarget = a->modelSwitchPending && (i == a->modelSwitchTargetIdx);
                    int disabled = a->modelOptionsLoading || a->modelSwitchPending;
                    int pulseOn = ((a->frame / 7) % 2) != 0;
                    Clay_Color rowBorder = isTarget ? (pulseOn ? C_AMBER : C_LINE)
                                          : (isSelected ? C_CYAN
                                          : (!disabled && Clay_Hovered() ? C_GREEN_DIM : C_LINE));
                    const char *providerLabel = a->availableModelLabels[i][0]
                                              ? a->availableModelLabels[i] : "UNLABELED PROVIDER";
                    const char *providerSlug = a->availableModelProviders[i][0]
                                             ? a->availableModelProviders[i] : "unknown";

                    CLAY(CLAY_IDI("ModelPickerRow", i), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                    .layoutDirection = CLAY_TOP_TO_BOTTOM, .childGap = 4,
                                    .padding = { 10, 10, 8, 8 } },
                        .backgroundColor = (isSelected || isTarget) ? C_PANEL_HI
                                         : (!disabled && Clay_Hovered() ? C_WELL : C_PANEL),
                        .cornerRadius = R_ALL(4),
                        .border = { .color = rowBorder, .width = CLAY_BORDER_OUTSIDE(1) } }) {
                        Clay_OnHover(ui_model_picker_item_hover, a);
                        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                                   .childGap = 8,
                                                   .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                            TXT_NOWRAP(isTarget ? (pulseOn ? "\xE2\x97\x89" : "\xE2\x97\x8B")
                                                : (isSelected ? "\xE2\x97\x89" : "\xE2\x97\x8B"),
                                       F_SMALL, 12, isTarget ? C_AMBER
                                                          : (isSelected ? C_CYAN : C_TEXT_FAINT));
                            TXT_NOWRAP(ui_ellipsize(a->availableModels[i], 54), F_MONO, 13,
                                       disabled && !isSelected && !isTarget ? C_TEXT_FAINT
                                       : (isTarget ? C_AMBER
                                       : (isSelected ? C_CYAN
                                       : (Clay_Hovered() ? C_TEXT : C_TEXT_MUTE))));
                            SPACER;
                            if (isTarget) TXT_NOWRAP("PENDING", F_SMALL_BOLD, 12, C_AMBER);
                            else if (isSelected) TXT_NOWRAP("CURRENT", F_SMALL_BOLD, 12, C_GREEN);
                        }
                        CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                                   .childGap = 7, .padding = { 20, 0, 0, 0 },
                                                   .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                            TXT_NOWRAP(ui_upper(ui_ellipsize(providerLabel, 34)), F_SMALL_BOLD, 12,
                                       disabled ? C_TEXT_FAINT : C_TEXT_MUTE);
                            TXT_NOWRAP(ui_fmt("[%s]", providerSlug), F_MONO, 12, C_VIOLET);
                        }
                    }
                }
            }

            /* Preserve backend wording verbatim: this may be success, warning,
             * deferred/confirmation text, or an error. Do not synthesize a
             * success state from the click itself. */
            if (a->modelSwitchMessage[0]) {
                CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                           .padding = { 10, 10, 7, 7 } },
                               .backgroundColor = C_WELL, .cornerRadius = R_ALL(4),
                               .border = { .color = a->modelSwitchPending ? C_AMBER : C_LINE,
                                           .width = CLAY_BORDER_OUTSIDE(1) } }) {
                    TXT(a->modelSwitchMessage, F_SMALL, 12,
                        a->modelSwitchPending ? C_AMBER : C_TEXT_MUTE);
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ root */

/* -------------------------------------------------------- bottom status bar */

/* Fake audio waveform — a row of thin bars whose heights cycle with frame +
 * index so it reads as "listening" while a turn streams, and settles calmer
 * (but still alive) when idle. Purely decorative. */
static void ui_waveform(App *a) {
    CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(18) },
                               .childGap = 2, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
        int bars = 9;
        for (int i = 0; i < bars; i++) {
            unsigned cycle = (a->frame + (unsigned)i * 3u) % 16u;
            int wave = (int)cycle < 8 ? (int)cycle : (int)(16 - cycle);   /* 0..8..0 triangle */
            int h = a->streaming ? (4 + wave * 2) : (3 + wave);
            if (h > 18) h = 18;
            if (h < 3) h = 3;
            CLAY_AUTO_ID({ .layout = { .sizing = { CLAY_SIZING_FIXED(3), CLAY_SIZING_FIXED((float)h) } },
                           .backgroundColor = a->streaming ? C_AMBER : C_GREEN_DIM,
                           .cornerRadius = R_ALL(1) }) {}
        }
    }
}

/* One F-key chip. `active` drives the amber-vs-faint tone for stateful keys
 * (F2 YOLO, F3 APPROVALS); non-stateful keys pass 0. */
static void ui_fkey_chip(App *a, int index, const char *label, int active) {
    CLAY(CLAY_IDI("FKey", index), {
        .layout = { .padding = { 10, 10, 4, 4 }, .childGap = 5,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
        .backgroundColor = Clay_Hovered() ? C_WELL : (Clay_Color){ 0, 0, 0, 0 },
        .cornerRadius = R_ALL(3) }) {
        Clay_OnHover(ui_fkey_hover, a);
        TXT_NOWRAP(label, F_SMALL_BOLD, 12, active ? C_AMBER : C_TEXT_FAINT);
    }
}

static void ui_bottom_bar(App *a) {
    CLAY(CLAY_ID("BottomBar"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(M_BOTTOMBAR_H) },
                    .padding = { 12, 12, 0, 0 }, .childGap = 4,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } },
        .backgroundColor = C_PANEL,
        .border = { .color = C_LINE, .width = { 0, 0, 1, 0, 0 } } }) {

        ui_fkey_chip(a, 0, "F1 READY", a->connected);
        ui_fkey_chip(a, 1, ui_fmt("F2 YOLO %s%s", a->fKeyStates.yoloMode ? "ON" : "OFF",
                                  a->yoloPending ? (((a->frame / 6) % 2) ? " *" : " .") : ""),
                     a->fKeyStates.yoloMode || a->yoloPending);
        ui_fkey_chip(a, 2, ui_fmt("F3 GLOBAL %s%s",
                                  a->approvalMode[0] ? ui_upper(a->approvalMode) : "MANUAL",
                                  a->approvalModePending ? (((a->frame / 6) % 2) ? " *" : " .") : ""),
                     a->approvalModePending || strcmp(a->approvalMode, "manual") != 0);
        ui_fkey_chip(a, 3, ui_fmt("F4 TOOLS %d", a->toolCount), a->fKeyStates.activeTab);
        ui_fkey_chip(a, 4, ui_fmt("F5 SKILLS %d", a->skillCount), a->fKeyStates.f5State);
        ui_fkey_chip(a, 5, "F6 TERMINAL", a->fKeyStates.f6State);
        ui_fkey_chip(a, 6, ui_fmt("F7 %s", a->provider[0] ? ui_upper(a->provider) : "PROVIDER"),
                     a->fKeyStates.f7State);

        if (a->policyMessage[0])
            TXT_NOWRAP(ui_ellipsize(a->policyMessage, 28), F_SMALL, 12,
                       (a->yoloPending || a->approvalModePending || a->effortPending) ? C_AMBER : C_TEXT_FAINT);
        SPACER;

        ui_waveform(a);

        CLAY_AUTO_ID({ .layout = { .padding = { 12, 12, 0, 0 } } }) {
            /* SETTINGS: 24h clock off -> reformat HH:MM:SS as 12h + AM/PM.
             * Display-side only; a->clockStr stays 24h in the model. */
            const char *clock = a->clockStr[0] ? a->clockStr : "--:--:--";
            if (!a->uiSettings.clock24h && a->clockStr[0] &&
                a->clockStr[0] >= '0' && a->clockStr[0] <= '9') {
                int hh = (a->clockStr[0] - '0') * 10 + (a->clockStr[1] - '0');
                const char *suffix = (hh >= 12) ? "PM" : "AM";
                int h12 = hh % 12;
                if (h12 == 0) h12 = 12;
                clock = ui_fmt("%d%s %s", h12, a->clockStr + 2, suffix);
            }
            TXT_NOWRAP(clock, F_TITLE, 15, C_GREEN);
        }

        TXT_NOWRAP(a->storedId[0] ? a->storedId : "no session",
                   F_SMALL, 12, C_TEXT_FAINT);
    }
}

/* ------------------------------------------------------------------ root */

static Clay_RenderCommandArray ui_build(App *a, float dt) {
    ui__scratchUsed = 0;
    Clay_BeginLayout();

    CLAY(CLAY_ID("Root"), {
        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .layoutDirection = CLAY_TOP_TO_BOTTOM },
        .backgroundColor = C_VOID }) {

        ui_header(a);

        CLAY(CLAY_ID("Body"), {
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) } } }) {
            ui_sidebar(a);

            CLAY(CLAY_ID("Center"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                            .layoutDirection = CLAY_TOP_TO_BOTTOM },
                .backgroundColor = C_VOID }) {

                ui_center_subheader(a);
                {
                    static const char *centerLabels[CTAB_COUNT] =
                        { "CHAT", "PREVIEW", "FILES", "ACTIVITY" };
                    ui_tab_strip("CenterTab", centerLabels, CTAB_COUNT, a->centerTab,
                                 ui_center_tab_hover, a);
                }

                CLAY(CLAY_ID("CenterContent"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                                .layoutDirection = CLAY_TOP_TO_BOTTOM } }) {
                    if (a->centerTab == CTAB_FILES) {
                        ui_files_list(a, 0);
                    } else if (a->centerTab == CTAB_PREVIEW) {
                        ui_preview_surface(a);
                    } else if (a->centerTab == CTAB_ACTIVITY) {
                        ui_activity_log(a, 0);
                    } else {
                        /* CTAB_CHAT (default) — the conversation lives here. */
                        ui_transcript(a);
                    }
                }

                /* Composer, queue bar and the task checklist belong to the
                 * conversation — they only ride along under the CHAT tab. */
                if (a->centerTab == CTAB_CHAT) {
                    if (a->taskChecklistCount > 0) ui_task_checklist(a);
                    if (a->queuedCount > 0)        ui_queue_bar(a);
                    ui_composer(a);
                }
            }

            ui_rail(a);
        }

        ui_bottom_bar(a);
    }

    if (a->interactivePending) ui_interactive_prompt(a);
    else if (a->approvalPending) ui_approval(a);
    else if (a->showHelp)   ui_help(a);
    if (a->showModelPicker && !a->approvalPending && !a->interactivePending) ui_model_picker_popup(a);
    if (a->activeModule != MOD_NONE && !a->approvalPending && !a->interactivePending) ui_module_panel(a);
    if (a->failed && !a->connected) ui_fatal(a);

    Clay_RenderCommandArray cmds = Clay_EndLayout(dt);

    /* Keep the newest content in view while following. Clay's scroll offset
     * runs negative as the view moves down, so the bottom is -maxScroll.
     * Applied after layout, so it lands on the next frame — which is what we
     * want, since the content height it depends on was just measured. */
    Clay_ScrollContainerData sc = Clay_GetScrollContainerData(CLAY_ID("Transcript"));
    if (sc.found && sc.scrollPosition) {
        float maxScroll = sc.contentDimensions.height
                        - sc.scrollContainerDimensions.height;
        if (maxScroll < 0) maxScroll = 0;
        if (a->followBottom && a->uiSettings.autoFollow) {
            sc.scrollPosition->y = -maxScroll;
        } else if (sc.scrollPosition->y <= -maxScroll + 2.0f) {
            /* Scrolled back to the end by hand — resume following. */
            a->followBottom = 1;
        }
    }

    return cmds;
}

#endif /* HERMES_UI_H */
