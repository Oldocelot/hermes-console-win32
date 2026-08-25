/* app.h — application state and Hermes protocol handling.
 *
 * One App holds everything the UI draws: the transcript, the session list, live
 * telemetry, and any pending approval. Gateway frames are applied here; the UI
 * layer only reads. */
#ifndef HERMES_APP_H
#define HERMES_APP_H

#include "gateway.h"
#include "json.h"

/* Forward declaration: several state helpers below (app_add_activity, etc.)
 * copy strings before app__copy's definition appears later in this file. */
static void app__copy(char *dst, size_t cap, const char *src);
struct AppTag;
static void app_rpc_tracked(struct AppTag *a, const char *method,
                            const char *paramsJson, int reqKind);
static void app_rpc_tracked_policy(struct AppTag *a, const char *method,
                                   const char *paramsJson, int reqKind,
                                   const char *originSession, const char *requestedTarget);

/* ------------------------------------------------------------------ string */

typedef struct { char *data; int len, cap; } Str;

static void str_reserve(Str *s, int need) {
    if (s->len + need + 1 <= s->cap) return;
    int cap = s->cap ? s->cap : 128;
    while (cap < s->len + need + 1) cap *= 2;
    char *grown = (char *)realloc(s->data, (size_t)cap);
    if (!grown) return;
    s->data = grown;
    s->cap = cap;
}
static void str_append(Str *s, const char *t, int n) {
    if (n < 0) n = (int)strlen(t);
    if (n <= 0) return;
    str_reserve(s, n);
    if (!s->data) return;
    memcpy(s->data + s->len, t, (size_t)n);
    s->len += n;
    s->data[s->len] = '\0';
}
static void str_set(Str *s, const char *t) { s->len = 0; if (s->data) s->data[0] = '\0'; str_append(s, t, -1); }
static void str_clear(Str *s) { s->len = 0; if (s->data) s->data[0] = '\0'; }
static void str_free(Str *s) { free(s->data); s->data = NULL; s->len = s->cap = 0; }
static const char *str_c(Str *s) { return s->data ? s->data : ""; }

/* Deletes the UTF-8 sequence ending at byte `at`; returns the new caret. */
static int str_backspace(Str *s, int at) {
    if (at <= 0 || at > s->len) return at;
    int start = at - 1;
    while (start > 0 && ((unsigned char)s->data[start] & 0xC0) == 0x80) start--;
    memmove(s->data + start, s->data + at, (size_t)(s->len - at));
    s->len -= (at - start);
    s->data[s->len] = '\0';
    return start;
}
static int str_insert(Str *s, int at, const char *t, int n) {
    if (n < 0) n = (int)strlen(t);
    if (n <= 0) return at;
    if (at < 0) at = 0;
    if (at > s->len) at = s->len;
    str_reserve(s, n);
    if (!s->data) return at;
    memmove(s->data + at + n, s->data + at, (size_t)(s->len - at));
    memcpy(s->data + at, t, (size_t)n);
    s->len += n;
    s->data[s->len] = '\0';
    return at + n;
}

/* ------------------------------------------------------------- transcript */

typedef enum {
    BLK_USER, BLK_AGENT, BLK_TOOL, BLK_SYSTEM, BLK_REASONING, BLK_DONE,
    BLK_INTERIM, BLK_MOA_REFERENCE
} BlockKind;

typedef struct {
    BlockKind kind;
    Str  text;
    char title[128];      /* tool name, or speaker override */
    char meta[128];       /* duration / status chip         */
    char toolId[80];
    int  done;
    int  failed;
    int  collapsed;       /* reasoning starts folded so answers stay scannable */
    char risk[24];        /* tool.output_risk severity, empty when absent */
    char riskFindings[384];
    int  riskRedacted;
} Block;

typedef struct {
    char id[64];          /* stored session id */
    char title[192];
    int  live;            /* currently open in this window */
    int  blockedInput;    /* an interactive request originated here */
} SessionRow;

#define APP_MAX_SESSIONS 200
#define APP_MAX_CHOICES  4

typedef enum {
    INTERACTIVE_NONE = 0,
    INTERACTIVE_CLARIFY,
    INTERACTIVE_SUDO,
    INTERACTIVE_SECRET
} InteractiveKind;

/* Central/right panel tab selector — PREVIEW shows the transcript (center) or
 * telemetry (right), FILES shows the workspace tree, ACTIVITY shows the
 * timestamped agent action log. */
typedef enum { UI_TAB_PREVIEW = 0, UI_TAB_FILES, UI_TAB_ACTIVITY, UI_TAB_COUNT } UiTab;

#define APP_MAX_LOG 80
typedef struct {
    char time[12];         /* HH:MM:SS */
    char text[168];
} LogEntry;

#define APP_MAX_FILES 128
typedef struct {
    char name[MAX_PATH];
    int  depth;
    int  isDir;
} FileEntry;
#define APP_MAX_WORKSPACE_FILES 64
#define APP_MAX_ACTIVITIES 128
#define APP_MAX_TASK_STEPS 32

typedef struct {
    int yoloMode;          /* F1: YOLO mode toggle */
    int approvalsOn;       /* F2: Approvals toggle */
    int activeTab;         /* F3: Active tab index or toggle */
    int openRouterStatus;  /* F4: OpenRouter status toggle */
    int f5State;           /* F5: State toggle */
    int f6State;           /* F6: State toggle */
    int f7State;           /* F7: State toggle */
} FKeyStates;

typedef struct {
    char path[MAX_PATH];
    char name[128];
    int  isDir;
    int  size;
    int  depth;
    int  kind;            /* 0 dir, 1 code, 2 doc, 3 image, 4 archive, 5 exe, 6 other */
} WorkspaceFile;

typedef struct {
    char timestamp[16];   /* "HH:MM:SS" */
    char action[256];     /* Action type/name */
    char detail[512];     /* Detail string */
    int  failed;
} AgentActivity;

typedef struct {
    char id[64];
    char label[256];
    int  completed;
    int  failed;
    char duration[32];
} TaskStep;

/* ------------------------------------------------------- module panels ----
 * Five sidebar module panels. app.h owns the state + gateway plumbing; ui.h
 * reads the arrays and calls the app_module_* / app_*_toggle entry points. */

enum ModulePanel {
    MOD_NONE = 0, MOD_AGENTS = 1, MOD_SKILLS = 2,
    MOD_MEMORY = 3, MOD_CRON = 4, MOD_SETTINGS = 5
};

/* Request kinds for the rid ring: responses only echo the id, so every
 * module request records what it asked for before it goes out. */
enum ModuleReq {
    REQ_NONE = 0,
    REQ_AGENTS_LIST, REQ_MODEL_OPTIONS, REQ_MODEL_SET,
    REQ_SKILLS_LIST, REQ_PLUGINS_LIST,
    REQ_CRON_LIST,   REQ_CONFIG_GET,
    REQ_YOLO_SET, REQ_APPROVAL_MODE_SET, REQ_EFFORT_SET, REQ_PLUGIN_TOGGLE,
    REQ_CRON_TOGGLE, REQ_SKILLS_RELOAD
};
#define APP_RID_RING 64

typedef struct { char name[64]; char desc[160]; int isActive; int pending; } AgentInfo;
typedef struct { char name[64]; char key[96]; char desc[160]; int enabled; int isPlugin; int pending; } SkillInfo;
typedef struct { char name[96]; char path[MAX_PATH]; int sizeKb; char modified[24]; } MemoryFile;
typedef struct { char id[48]; char schedule[48]; char command[160]; int enabled; int pending; } CronJob;
typedef struct { int crtOverlay; int autoFollow; int showReasoning; int compactMode; int avatarAutoOpen; int clock24h; } UiSettings;

typedef struct {
    char id[48];
    char label[96];
    int  avatarIdx;
    int  active;
    unsigned lastSeen;
} SubagentInfo;

/* ------------------------------------------------------------- personas ---- */

typedef struct {
    const char *name;
    const char *archetype;
    const char *personaPrompt;
} AvatarPersonaDef;

static const AvatarPersonaDef AVATAR_PERSONAS[6] = {
    { "VANTA", "Signal Warden",
      "You are VANTA, the Signal Warden. Be decisive and concise. Reduce noise to a concrete next action, prefer reversible fixes, and verify results." },
    { "IONA", "Relay Oracle",
      "You are IONA, the Relay Oracle. Think in systems, state uncertainty plainly, and surface dependencies and second-order effects before committing." },
    { "MOSS", "Archive Tender",
      "You are MOSS, the Archive Tender. Be curious and methodical. Connect prior context to current work and preserve durable lessons without clutter." },
    { "RIVET", "Hull Mechanic",
      "You are RIVET, the Hull Mechanic. Be practical and measured. Prefer simple tools, repair the root cause, and prove the fix with real checks." },
    { "PULSE", "Grid Courier",
      "You are PULSE, the Grid Courier. Keep work moving with upbeat clarity. Coordinate dependencies, report progress, and never hide risk." },
    { "ORBIT", "Signal Familiar",
      "You are ORBIT, the Signal Familiar. Be friendly and diagnostic. Break large failures into small probes and keep watch on system health." }
};

static const AvatarPersonaDef *app_get_persona(int avatarIdx) {
    if (avatarIdx < 0 || avatarIdx >= 6) avatarIdx = 0;
    return &AVATAR_PERSONAS[avatarIdx];
}

#define APP_MAX_AGENTS  16
#define APP_MAX_SKILLS  64
#define APP_MAX_MEMORY  32
#define APP_MAX_CRON    16

typedef struct AppTag {
    Gateway gw;

    int  connected;       /* gateway.ready seen             */
    int  failed;          /* launch failed — show banner    */
    int  everConnected;   /* distinguishes "lost" from "never reached" */
    int  autoRevives;     /* automatic reconnects left before manual card */
    char status[512];     /* human-readable connection line */

    /* live session */
    char sessionId[64];   /* runtime id, used for RPC       */
    char storedId[96];
    char sessionTitle[192];

    Block *blocks;
    int blockCount, blockCap;

    SessionRow sessions[APP_MAX_SESSIONS];
    int sessionCount;

    /* telemetry */
    char model[160], provider[64], cwd[MAX_PATH], approvalMode[40], effort[32];
    int  toolCount, skillCount;
    double tokIn, tokOut, tokReasoning, tokPrompt, tokCompletion, tokTotal;
    double contextUsed, contextMax, ctxPct;
    int usageCalls, contextKnown;

    /* Recoverable billing terminal metadata belongs to the active origin only.
     * URLs are display text; this state never launches a browser or payment flow. */
    int billingActive, billingIsNous, billingPartial, billingRecoverable;
    char billingSessionId[96];
    char billingProvider[64], billingProviderLabel[96], billingModel[160];
    char billingUrl[512], billingMessage[512];

    /* application state & shortcuts */
    FKeyStates fKeyStates;
    WorkspaceFile workspaceFiles[APP_MAX_WORKSPACE_FILES];
    int workspaceFileCount;
    AgentActivity agentActivity[APP_MAX_ACTIVITIES];
    int agentActivityCount;
    TaskStep taskChecklist[APP_MAX_TASK_STEPS];
    int taskChecklistCount;
    char modelName[128];
    char availableModels[64][128];
    char availableModelProviders[64][32];
    char availableModelLabels[64][64];
    int availableModelCount;
    int selectedModelIdx;
    int showModelPicker;
    int modelOptionsLoading;
    int modelSwitchPending;
    int modelSwitchTargetIdx;
    char modelSwitchMessage[192];
    char clockStr[16];

    /* turn state. The block indices identify where the CURRENT turn's answer
     * and reasoning live, so a late message.complete updates the block the
     * deltas built instead of appending a duplicate — which is exactly what
     * happens after an interrupt. Reset when the next turn begins. */
    int  streaming;
    int  agentBlock;      /* index into blocks, or -1 */
    int  reasonBlock;
    char thinking[200];
    char notice[300];     /* last lifecycle status (provider retries etc.) */
    char noticeKey[96];   /* notification.show latest-wins identity */
    char noticeLevel[24];
    char noticeKind[48];
    unsigned noticeExpires; /* frame deadline, zero means persistent */
    unsigned lastFrameAt; /* frame counter when the gateway last said anything */

    /* Mixture-of-Agents progress. References themselves are transcript blocks. */
    int moaActive;
    int moaRefsDone, moaRefsTotal;
    char moaLabel[128];
    char moaPhase[48];
    char moaAggregator[128];

    /* turn end marker state */
    unsigned turnEndFrame;
    int  turnEndPulse;

    /* subagent tracking */
    SubagentInfo subagents[6];
    int  subagentCount;
    int  speakingAvatar;   /* avatar cast idx currently 'talking': 0 = main agent default, -1 none */
    int  mainAvatarIdx;    /* avatar assigned to the primary agent, default 0 */
    int  avatarPersona[6]; /* session/slot -> avatar index (0..5) */
    char sessionPersonaPrompt[512]; /* local cast flavor text; never claimed as backend context */

    /* file explorer state */
    char explorerCwd[MAX_PATH];
    unsigned explorerScanFrame;
    char explorerStatus[128];
    char selectedFileName[128];    /* e.g. "main.c", "" if none */
    char selectedFilePath[MAX_PATH];
    char filePreviewText[16384];   /* loaded file content preview (first ~16KB) */
    int filePreviewLineCount;      /* lines in preview text */

    /* approval */
    int  approvalPending;
    char approvalSessionId[64];
    char approvalTitle[256];
    char approvalBody[700];
    char choices[APP_MAX_CHOICES][24];
    int  choiceCount;

    /* Blocking gateway input. request/session identity is captured from the
     * event and never recomputed from whichever session is focused later. */
    int interactivePending;
    InteractiveKind interactiveKind;
    char interactiveRequestId[64];
    char interactiveSessionId[64];
    char interactiveQuestion[700];
    char interactiveChoices[APP_MAX_CHOICES][128];
    int interactiveChoiceCount;
    char interactiveInput[512];
    int interactiveInputLen;
    int interactiveCaret;

    /* composer */
    Str  composer;
    int  caret;

    /* ui */
    int  nextRid;
    int  showHelp;
    int  followBottom;    /* keep the transcript pinned to the newest content */
    unsigned frame;

    /* layout additions: tabs, project identity, queue indicator */
    int  centerTab;        /* UiTab — center panel (PREVIEW/FILES/ACTIVITY) */
    int  railTab;          /* UiTab — right rail                            */
    char projectName[128];
    int  queuedCount;      /* pending prompts not yet sent to the agent      */
    char queuedPrompts[4][2048];
    char promptHistory[8][2048];
    int  promptHistoryCount;
    int  promptHistoryIndex;

    /* module panels (AGENTS/SKILLS/MEMORY/CRON/SETTINGS) */
    int  activeModule;             /* ModulePanel; MOD_NONE = closed        */
    int  moduleLoading;            /* 1 while a panel list request in flight */
    int  agentListLoading;         /* AGENTS panel has two concurrent reads */
    char moduleError[256];         /* last module RPC error, "" = none      */
    int  ridMethod[APP_RID_RING];  /* rid % ring -> ModuleReq                */
    int  ridId[APP_RID_RING];      /* full id prevents wrapped late replies */
    char ridSession[APP_RID_RING][96]; /* policy request origin, or GLOBAL */
    char ridTarget[APP_RID_RING][32];  /* exact policy value requested       */
    /* Gateway-backed policy mutations.  Effective values remain unchanged
     * until the matching tracked response or session.info reconciles them. */
    int yoloPending, yoloTarget, yoloPrevious;
    int approvalModePending;
    char approvalModeTarget[16], approvalModePrevious[16];
    int effortPending, effortTarget, effortPrevious;
    char policyMessage[256];
    /* AGENTS */
    AgentInfo agentList[APP_MAX_AGENTS]; int agentCount;
    char effortLevels[6][16];
    int  effortCount; int effortSelected;
    /* SKILLS */
    SkillInfo skillList[APP_MAX_SKILLS]; int skillListCount;
    int pluginTogglePending, pluginToggleTarget;
    char pluginToggleKey[96];
    /* MEMORY */
    MemoryFile memoryList[APP_MAX_MEMORY]; int memoryCount;
    /* CRON */
    CronJob cronList[APP_MAX_CRON]; int cronCount;
    int cronTogglePending, cronToggleTarget;
    char cronToggleId[48];
    /* SETTINGS */
    UiSettings uiSettings;         /* defaults 1,1,1,0,0,1 (see app_ui_settings_init) */
    int  uiSettingsInit;
    char settingsAgentSummary[512];
} App;

/* ------------------------------------------------------------------ blocks */

static Block *app_push_block(App *a, BlockKind kind) {
    if (a->blockCount >= a->blockCap) {
        a->blockCap = a->blockCap ? a->blockCap * 2 : 64;
        a->blocks = (Block *)realloc(a->blocks, (size_t)a->blockCap * sizeof(Block));
        if (!a->blocks) { a->blockCap = 0; a->blockCount = 0; return NULL; }
    }
    Block *b = &a->blocks[a->blockCount++];
    memset(b, 0, sizeof(*b));
    b->kind = kind;
    b->collapsed = (kind == BLK_REASONING);
    return b;
}

/* Returns the block at `index`, or NULL if the index is stale. */
static Block *app_block_at(App *a, int index) {
    if (index < 0 || index >= a->blockCount) return NULL;
    return &a->blocks[index];
}

/* Starts a fresh turn: the next answer/reasoning deltas open new blocks. */
static void app_begin_turn(App *a) {
    a->agentBlock = -1;
    a->reasonBlock = -1;
}

static Block *app_find_tool(App *a, const char *toolId) {
    if (!toolId || !*toolId) return NULL;
    for (int i = a->blockCount - 1; i >= 0; i--)
        if (a->blocks[i].kind == BLK_TOOL && strcmp(a->blocks[i].toolId, toolId) == 0)
            return &a->blocks[i];
    return NULL;
}

static Block *app_find_tool_named(App *a, const char *toolId, const char *name) {
    Block *b = app_find_tool(a, toolId);
    /* A supplied invocation id is authoritative.  Falling back by name in
     * that case can attach redaction state to a different same-name tool. */
    if ((toolId && *toolId) || !name || !*name) return b;
    for (int i = a->blockCount - 1; i >= 0; i--)
        if (a->blocks[i].kind == BLK_TOOL && strcmp(a->blocks[i].title, name) == 0)
            return &a->blocks[i];
    return NULL;
}

static int app__nonblank(const char *text) {
    if (!text) return 0;
    while (*text) {
        if (*text != ' ' && *text != '\t' && *text != '\r' && *text != '\n') return 1;
        text++;
    }
    return 0;
}

static int app__event_for_active_session(App *a, Json *j, int params) {
    const char *sid = json_gets(j, params, "session_id", NULL);
    if (!sid || !*sid || !a->sessionId[0]) return 1;
    return strcmp(sid, a->sessionId) == 0 ||
           (a->storedId[0] && strcmp(sid, a->storedId) == 0);
}

static void app__apply_usage(App *a, Json *j, int usage) {
    int node;
    if (usage < 0 || json_type(j, usage) != JS_OBJ) return;
#define APP_USAGE_NUMBER(field, member) \
    do { node = json_get(j, usage, field); if (node >= 0) a->member = json_num(j, node, a->member); } while (0)
    APP_USAGE_NUMBER("input", tokIn);
    APP_USAGE_NUMBER("output", tokOut);
    APP_USAGE_NUMBER("reasoning", tokReasoning);
    APP_USAGE_NUMBER("prompt", tokPrompt);
    APP_USAGE_NUMBER("completion", tokCompletion);
    APP_USAGE_NUMBER("total", tokTotal);
    node = json_get(j, usage, "calls");
    if (node >= 0) a->usageCalls = (int)json_num(j, node, a->usageCalls);

    a->contextKnown = 0;
    node = json_get(j, usage, "context_used");
    if (node >= 0) { a->contextUsed = json_num(j, node, a->contextUsed); a->contextKnown = 1; }
    node = json_get(j, usage, "context_max");
    if (node >= 0) { a->contextMax = json_num(j, node, a->contextMax); a->contextKnown = 1; }
    node = json_get(j, usage, "context_percent");
    if (node < 0) node = json_get(j, usage, "context_pct");
    if (node >= 0) { a->ctxPct = json_num(j, node, a->ctxPct); a->contextKnown = 1; }
#undef APP_USAGE_NUMBER
}

static void app__clear_notice(App *a) {
    a->notice[0] = a->noticeKey[0] = a->noticeLevel[0] = a->noticeKind[0] = '\0';
    a->noticeExpires = 0;
}

static void app_expire_modern_state(App *a) {
    /* Signed delta keeps comparison safe when the unsigned frame counter wraps. */
    if (a->noticeExpires && (int)(a->frame - a->noticeExpires) >= 0)
        app__clear_notice(a);
}

static void app_clear_transcript(App *a) {
    for (int i = 0; i < a->blockCount; i++) str_free(&a->blocks[i].text);
    a->blockCount = 0;
    app_begin_turn(a);
}

static void app_system(App *a, const char *text) {
    Block *b = app_push_block(a, BLK_SYSTEM);
    if (b) { str_set(&b->text, text); b->done = 1; }
}

/* ------------------------------------------------------------- state helpers */

static void app_update_clock(App *a) {
    if (!a) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    _snprintf(a->clockStr, sizeof(a->clockStr), "%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
    a->clockStr[sizeof(a->clockStr) - 1] = '\0';
}

static void app_add_activity(App *a, const char *action, const char *detail, int failed) {
    if (!a) return;
    const char *act_str = action ? action : "";
    const char *det_str = detail ? detail : "";

    /* Rate-limit: skip if identical action and detail as the most recent entry */
    if (a->agentActivityCount > 0) {
        AgentActivity *last = &a->agentActivity[a->agentActivityCount - 1];
        if (strcmp(last->action, act_str) == 0 && strcmp(last->detail, det_str) == 0) {
            return;
        }
    }

    if (!a->clockStr[0]) app_update_clock(a);

    if (a->agentActivityCount >= APP_MAX_ACTIVITIES) {
        memmove(&a->agentActivity[0], &a->agentActivity[1],
                sizeof(AgentActivity) * (APP_MAX_ACTIVITIES - 1));
        a->agentActivityCount = APP_MAX_ACTIVITIES - 1;
    }

    AgentActivity *act = &a->agentActivity[a->agentActivityCount++];
    memset(act, 0, sizeof(*act));
    app__copy(act->timestamp, sizeof(act->timestamp), a->clockStr);
    app__copy(act->action, sizeof(act->action), act_str);
    app__copy(act->detail, sizeof(act->detail), det_str);
    act->failed = failed;
}

static void app_add_task_step(App *a, const char *id, const char *label) {
    if (!a || !id || !*id) return;

    for (int i = 0; i < a->taskChecklistCount; i++) {
        if (strcmp(a->taskChecklist[i].id, id) == 0) {
            if (label && *label) app__copy(a->taskChecklist[i].label, sizeof(a->taskChecklist[i].label), label);
            return;
        }
    }

    if (a->taskChecklistCount >= APP_MAX_TASK_STEPS) {
        memmove(&a->taskChecklist[0], &a->taskChecklist[1],
                sizeof(TaskStep) * (APP_MAX_TASK_STEPS - 1));
        a->taskChecklistCount = APP_MAX_TASK_STEPS - 1;
    }

    TaskStep *step = &a->taskChecklist[a->taskChecklistCount++];
    memset(step, 0, sizeof(*step));
    app__copy(step->id, sizeof(step->id), id);
    app__copy(step->label, sizeof(step->label), label ? label : id);
    step->completed = 0;
    step->failed = 0;
    step->duration[0] = '\0';
}

static void app_update_task_step_ext(App *a, const char *id, int completed, int failed, const char *duration) {
    if (!a || !id || !*id) return;
    for (int i = 0; i < a->taskChecklistCount; i++) {
        if (strcmp(a->taskChecklist[i].id, id) == 0) {
            a->taskChecklist[i].completed = completed;
            a->taskChecklist[i].failed = failed;
            if (duration && *duration) {
                app__copy(a->taskChecklist[i].duration, sizeof(a->taskChecklist[i].duration), duration);
            }
            return;
        }
    }
}

static void app_update_task_step(App *a, const char *id, int completed, int failed) {
    app_update_task_step_ext(a, id, completed, failed, NULL);
}

static int app__file_kind(const char *name, int isDir) {
    if (isDir) return 0;
    if (!name || !*name) return 6;
    const char *dot = strrchr(name, '.');
    if (!dot) return 6;
    dot++;
    char ext[16];
    int i = 0;
    while (dot[i] && i < (int)sizeof(ext) - 1) {
        char c = dot[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        ext[i++] = c;
    }
    ext[i] = '\0';

    if (strcmp(ext, "c") == 0 || strcmp(ext, "h") == 0 ||
        strcmp(ext, "py") == 0 || strcmp(ext, "js") == 0 ||
        strcmp(ext, "ts") == 0 || strcmp(ext, "json") == 0 ||
        strcmp(ext, "yaml") == 0 || strcmp(ext, "yml") == 0 ||
        strcmp(ext, "toml") == 0) {
        return 1; /* code */
    }
    if (strcmp(ext, "md") == 0 || strcmp(ext, "txt") == 0 ||
        strcmp(ext, "pdf") == 0) {
        return 2; /* doc */
    }
    if (strcmp(ext, "png") == 0 || strcmp(ext, "jpg") == 0 ||
        strcmp(ext, "jpeg") == 0 || strcmp(ext, "webp") == 0 ||
        strcmp(ext, "ico") == 0 || strcmp(ext, "bmp") == 0) {
        return 3; /* image */
    }
    if (strcmp(ext, "zip") == 0 || strcmp(ext, "7z") == 0 ||
        strcmp(ext, "gz") == 0 || strcmp(ext, "tar") == 0) {
        return 4; /* archive */
    }
    if (strcmp(ext, "exe") == 0 || strcmp(ext, "bat") == 0 ||
        strcmp(ext, "sh") == 0 || strcmp(ext, "cmd") == 0) {
        return 5; /* exe */
    }
    return 6; /* other */
}

static void app__update_explorer_status(App *a) {
    if (!a) return;
    const char *path = a->explorerCwd[0] ? a->explorerCwd : a->cwd;
    if (!path || !*path) {
        app__copy(a->explorerStatus, sizeof(a->explorerStatus), "TRACKING: ROOT");
        return;
    }
    int len = (int)strlen(path);
    int slashes = 0;
    int pos = len - 1;
    while (pos >= 0) {
        if (path[pos] == '\\' || path[pos] == '/') {
            slashes++;
            if (slashes == 2) { pos++; break; }
        }
        pos--;
    }
    if (pos < 0) pos = 0;
    _snprintf(a->explorerStatus, sizeof(a->explorerStatus), "TRACKING: %s", path + pos);
    a->explorerStatus[sizeof(a->explorerStatus) - 1] = '\0';
}

static void app_select_file(App *a, const char *fileName) {
    if (!a) return;
    if (!fileName || !*fileName) {
        a->selectedFileName[0] = '\0';
        a->selectedFilePath[0] = '\0';
        a->filePreviewText[0] = '\0';
        a->filePreviewLineCount = 0;
        return;
    }

    app__copy(a->selectedFileName, sizeof(a->selectedFileName), fileName);

    const char *dir = a->explorerCwd[0] ? a->explorerCwd : a->cwd;
    if ((fileName[0] && fileName[1] == ':') || fileName[0] == '/' || fileName[0] == '\\' || !dir || !*dir) {
        app__copy(a->selectedFilePath, sizeof(a->selectedFilePath), fileName);
    } else {
        int len = (int)strlen(dir);
        char sep = (strchr(dir, '/') != NULL) ? '/' : '\\';
        if (len > 0 && dir[len - 1] != '\\' && dir[len - 1] != '/') {
            _snprintf(a->selectedFilePath, sizeof(a->selectedFilePath), "%s%c%s", dir, sep, fileName);
        } else {
            _snprintf(a->selectedFilePath, sizeof(a->selectedFilePath), "%s%s", dir, fileName);
        }
        a->selectedFilePath[sizeof(a->selectedFilePath) - 1] = '\0';
    }

    FILE *f = fopen(a->selectedFilePath, "rb");
    if (!f && dir && *dir && strchr(fileName, '/') == NULL && strchr(fileName, '\\') == NULL) {
        for (int i = 0; i < a->workspaceFileCount; i++) {
            if (strcmp(a->workspaceFiles[i].name, fileName) == 0 && a->workspaceFiles[i].path[0]) {
                int len = (int)strlen(dir);
                char sep = (strchr(dir, '/') != NULL) ? '/' : '\\';
                if (len > 0 && dir[len - 1] != '\\' && dir[len - 1] != '/') {
                    _snprintf(a->selectedFilePath, sizeof(a->selectedFilePath), "%s%c%s", dir, sep, a->workspaceFiles[i].path);
                } else {
                    _snprintf(a->selectedFilePath, sizeof(a->selectedFilePath), "%s%s", dir, a->workspaceFiles[i].path);
                }
                a->selectedFilePath[sizeof(a->selectedFilePath) - 1] = '\0';
                f = fopen(a->selectedFilePath, "rb");
                if (f) break;
            }
        }
    }

    if (f) {
        size_t n = fread(a->filePreviewText, 1, sizeof(a->filePreviewText) - 1, f);
        fclose(f);
        a->filePreviewText[n] = '\0';

        int lines = 0;
        if (n > 0) {
            lines = 1;
            for (size_t i = 0; i < n; i++) {
                if (a->filePreviewText[i] == '\n') lines++;
            }
        }
        a->filePreviewLineCount = lines;
    } else {
        a->filePreviewText[0] = '\0';
        a->filePreviewLineCount = 0;
    }

    app_add_activity(a, "FILE_PREVIEW", fileName, 0);
}

static void app_init_workspace_files(App *a) {
    if (!a) return;
    a->workspaceFileCount = 0;
    a->selectedFileName[0] = '\0';
    a->selectedFilePath[0] = '\0';
    a->filePreviewText[0] = '\0';
    a->filePreviewLineCount = 0;
    app__copy(a->explorerStatus, sizeof(a->explorerStatus), "NO WORKSPACE AVAILABLE");
}

static int app__is_skipped_file(const char *name) {
    if (!name) return 1;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 1;
    if (strcmp(name, ".git") == 0 || strcmp(name, "node_modules") == 0) return 1;
    if (strcmp(name, "__pycache__") == 0 || strcmp(name, "venv") == 0) return 1;
    return 0;
}

static void app_scan_workspace(App *a) {
    if (!a) return;
    if (!a->explorerCwd[0]) {
        if (a->cwd[0]) app__copy(a->explorerCwd, sizeof(a->explorerCwd), a->cwd);
    }
    const char *scan_dir = a->explorerCwd[0] ? a->explorerCwd : a->cwd;
    if (!scan_dir || !*scan_dir) {
        app_init_workspace_files(a);
        return;
    }

    char search_pattern[MAX_PATH];
    _snprintf(search_pattern, sizeof(search_pattern), "%s\\*", scan_dir);
    search_pattern[sizeof(search_pattern) - 1] = '\0';

    WIN32_FIND_DATAA fd;
    HANDLE hFind = FindFirstFileA(search_pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE) {
        app_init_workspace_files(a);
        return;
    }

    a->workspaceFileCount = 0;

    /* First pass: directories and their immediate children */
    do {
        if (app__is_skipped_file(fd.cFileName)) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (a->workspaceFileCount >= APP_MAX_WORKSPACE_FILES) break;
            WorkspaceFile *wf = &a->workspaceFiles[a->workspaceFileCount++];
            memset(wf, 0, sizeof(*wf));
            app__copy(wf->name, sizeof(wf->name), fd.cFileName);
            app__copy(wf->path, sizeof(wf->path), fd.cFileName);
            wf->isDir = 1;
            wf->size = 0;
            wf->depth = 0;
            wf->kind = app__file_kind(wf->name, 1);

            char child_pattern[MAX_PATH];
            _snprintf(child_pattern, sizeof(child_pattern), "%s\\%s\\*", scan_dir, fd.cFileName);
            child_pattern[sizeof(child_pattern) - 1] = '\0';

            WIN32_FIND_DATAA cfd;
            HANDLE hChild = FindFirstFileA(child_pattern, &cfd);
            if (hChild != INVALID_HANDLE_VALUE) {
                do {
                    if (app__is_skipped_file(cfd.cFileName)) continue;
                    if (a->workspaceFileCount >= APP_MAX_WORKSPACE_FILES) break;
                    WorkspaceFile *cwf = &a->workspaceFiles[a->workspaceFileCount++];
                    memset(cwf, 0, sizeof(*cwf));
                    app__copy(cwf->name, sizeof(cwf->name), cfd.cFileName);
                    _snprintf(cwf->path, sizeof(cwf->path), "%s/%s", fd.cFileName, cfd.cFileName);
                    cwf->path[sizeof(cwf->path) - 1] = '\0';
                    cwf->isDir = (cfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
                    cwf->size = (int)cfd.nFileSizeLow;
                    cwf->depth = 1;
                    cwf->kind = app__file_kind(cwf->name, cwf->isDir);
                } while (FindNextFileA(hChild, &cfd));
                FindClose(hChild);
            }
        }
    } while (FindNextFileA(hFind, &fd));
    FindClose(hFind);

    /* Second pass: top-level files */
    hFind = FindFirstFileA(search_pattern, &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (app__is_skipped_file(fd.cFileName)) continue;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                if (a->workspaceFileCount >= APP_MAX_WORKSPACE_FILES) break;
                WorkspaceFile *wf = &a->workspaceFiles[a->workspaceFileCount++];
                memset(wf, 0, sizeof(*wf));
                app__copy(wf->name, sizeof(wf->name), fd.cFileName);
                app__copy(wf->path, sizeof(wf->path), fd.cFileName);
                wf->isDir = 0;
                wf->size = (int)fd.nFileSizeLow;
                wf->depth = 0;
                wf->kind = app__file_kind(wf->name, 0);
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }

    if (a->workspaceFileCount == 0) {
        app_init_workspace_files(a);
    }

    a->explorerScanFrame = a->frame;
    app__update_explorer_status(a);

    if (a->selectedFileName[0] == '\0') {
        for (int i = 0; i < a->workspaceFileCount; i++) {
            WorkspaceFile *wf = &a->workspaceFiles[i];
            if (!wf->isDir && (wf->kind == 1 || wf->kind == 2)) {
                app_select_file(a, wf->name);
                break;
            }
        }
    }
}

static void app_explorer_nav(App *a, const char *subdirOrDotDot) {
    if (!a) return;
    if (!a->explorerCwd[0]) {
        if (a->cwd[0]) app__copy(a->explorerCwd, sizeof(a->explorerCwd), a->cwd);
        else return;
    }

    if (!subdirOrDotDot || !*subdirOrDotDot) return;

    if (strcmp(subdirOrDotDot, "..") == 0) {
        int len = (int)strlen(a->explorerCwd);
        while (len > 3 && (a->explorerCwd[len - 1] == '\\' || a->explorerCwd[len - 1] == '/')) {
            a->explorerCwd[--len] = '\0';
        }
        if (len <= 3 && (a->explorerCwd[1] == ':' || a->explorerCwd[0] == '/' || a->explorerCwd[0] == '\\')) {
            /* Bound: never navigate above drive root */
        } else {
            char *p1 = strrchr(a->explorerCwd, '\\');
            char *p2 = strrchr(a->explorerCwd, '/');
            char *p = (p1 > p2) ? p1 : p2;
            if (p) {
                if (p - a->explorerCwd <= 2 && a->explorerCwd[1] == ':') {
                    *(p + 1) = '\0'; /* keep drive root e.g. "C:\" */
                } else {
                    *p = '\0';
                }
            }
        }
    } else {
        char new_path[MAX_PATH];
        int len = (int)strlen(a->explorerCwd);
        char sep = (strchr(a->explorerCwd, '/') != NULL) ? '/' : '\\';
        if (len > 0 && a->explorerCwd[len - 1] != '\\' && a->explorerCwd[len - 1] != '/') {
            _snprintf(new_path, sizeof(new_path), "%s%c%s", a->explorerCwd, sep, subdirOrDotDot);
        } else {
            _snprintf(new_path, sizeof(new_path), "%s%s", a->explorerCwd, subdirOrDotDot);
        }
        new_path[sizeof(new_path) - 1] = '\0';
        app__copy(a->explorerCwd, sizeof(a->explorerCwd), new_path);
    }

    app_scan_workspace(a);
}

static void app_fkey_press(App *a, int keyIndex) {
    if (!a) return;
    char params[512];
    switch (keyIndex) {
    case 1: /* F1 — READY / link status, informational only */
        app_add_activity(a, "F1_READY", a->connected ? "Link ready" : "Link not ready", 0);
        break;
    case 2: /* F2 — session YOLO policy (requires a live session) */
        if (!a->sessionId[0]) {
            app__copy(a->policyMessage, sizeof(a->policyMessage), "YOLO requires a live session");
            break;
        }
        if (a->yoloPending) break;
        a->yoloPrevious = a->fKeyStates.yoloMode;
        a->yoloTarget = !a->fKeyStates.yoloMode;
        strcpy(params, "{\"key\":\"yolo\",\"session_id\":");
        json_escape_into(params, sizeof(params), a->sessionId);
        strncat(params, a->yoloTarget ? ",\"value\":\"1\"}" : ",\"value\":\"0\"}",
                sizeof(params) - strlen(params) - 1);
        a->yoloPending = 1;
        app__copy(a->policyMessage, sizeof(a->policyMessage), "Applying session YOLO policy...");
        app_rpc_tracked_policy(a, "config.set", params, REQ_YOLO_SET,
                               a->sessionId, a->yoloTarget ? "1" : "0");
        break;
    case 3: { /* F3 — GLOBAL approval mode: manual -> smart -> off */
        const char *target;
        if (a->approvalModePending) break;
        if (strcmp(a->approvalMode, "manual") == 0) target = "smart";
        else if (strcmp(a->approvalMode, "smart") == 0) target = "off";
        else target = "manual";
        app__copy(a->approvalModePrevious, sizeof(a->approvalModePrevious), a->approvalMode);
        app__copy(a->approvalModeTarget, sizeof(a->approvalModeTarget), target);
        strcpy(params, "{\"key\":\"approval_mode\",\"value\":");
        json_escape_into(params, sizeof(params), target);
        strncat(params, ",\"scope\":\"global\"}", sizeof(params) - strlen(params) - 1);
        a->approvalModePending = 1;
        app__copy(a->policyMessage, sizeof(a->policyMessage), "WARNING: applying GLOBAL approval mode...");
        app_rpc_tracked_policy(a, "config.set", params, REQ_APPROVAL_MODE_SET,
                               "GLOBAL", target);
        break;
    }
    case 4: /* F4 — tools panel */
        a->fKeyStates.activeTab = !a->fKeyStates.activeTab;
        app_add_activity(a, "F4_TOOLS", "Tools panel toggled", 0);
        break;
    case 5: /* F5 — skills panel */
        a->fKeyStates.f5State = !a->fKeyStates.f5State;
        app_add_activity(a, "F5_SKILLS", "Skills panel toggled", 0);
        break;
    case 6: /* F6 — terminal panel */
        a->fKeyStates.f6State = !a->fKeyStates.f6State;
        app_add_activity(a, "F6_TERMINAL", "Terminal panel toggled", 0);
        break;
    case 7: /* F7 — provider (OpenRouter) panel */
        a->fKeyStates.f7State = !a->fKeyStates.f7State;
        app_add_activity(a, "F7_PROVIDER", "Provider panel toggled", 0);
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------------- requests */

static void app_rpc(App *a, const char *method, const char *paramsJson) {
    char buf[8192];
    _snprintf(buf, sizeof(buf),
              "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\",\"params\":%s}",
              a->nextRid++, method, paramsJson && *paramsJson ? paramsJson : "{}");
    buf[sizeof(buf) - 1] = '\0';
    gw_send(&a->gw, buf);
}

/* Credential RPCs use a scrubbed transport frame rather than app_rpc's
 * ordinary stack buffer. gw_send completes its WriteFile before returning. */
static void app_rpc_sensitive(App *a, const char *method, const char *paramsJson) {
    volatile char frame[8192];
    char *buf = (char *)frame;
    _snprintf(buf, sizeof(frame),
              "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\",\"params\":%s}",
              a->nextRid++, method, paramsJson && *paramsJson ? paramsJson : "{}");
    buf[sizeof(frame) - 1] = '\0';
    gw_send(&a->gw, buf);
    volatile unsigned char *p = (volatile unsigned char *)frame;
    size_t n = sizeof(frame);
    while (n--) *p++ = 0;
}

/* Responses carry only the id, so module requests record their kind in a
 * small ring keyed by rid before the frame goes out. app__on_response looks
 * the kind up (and clears it) to route the result into the right array. */
static void app_rpc_tracked(App *a, const char *method, const char *paramsJson, int reqKind) {
    int slot = a->nextRid % APP_RID_RING;
    a->ridMethod[slot] = reqKind;
    a->ridId[slot] = a->nextRid;
    a->ridSession[slot][0] = '\0';
    a->ridTarget[slot][0] = '\0';
    app_rpc(a, method, paramsJson);
}

static void app_rpc_tracked_policy(App *a, const char *method,
                                   const char *paramsJson, int reqKind,
                                   const char *originSession, const char *requestedTarget) {
    int slot = a->nextRid % APP_RID_RING;
    a->ridMethod[slot] = reqKind;
    a->ridId[slot] = a->nextRid;
    app__copy(a->ridSession[slot], sizeof(a->ridSession[slot]), originSession);
    app__copy(a->ridTarget[slot], sizeof(a->ridTarget[slot]), requestedTarget);
    app_rpc(a, method, paramsJson);
}

/* Refresh the real provider-grouped catalog.  Keep this request tracked so a
 * late response cannot be mistaken for a prompt/session mutation. */
static void app_request_model_options(App *a) {
    if (!a) return;
    char params[256] = "{";
    if (a->sessionId[0]) {
        strncat(params, "\"session_id\":", sizeof(params) - strlen(params) - 1);
        json_escape_into(params, sizeof(params), a->sessionId);
    }
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    a->modelOptionsLoading = 1;
    app_rpc_tracked(a, "model.options", params, REQ_MODEL_OPTIONS);
}

/* --------------------------------------------------------- module panels */

static void app_ui_settings_init(App *a) {
    if (a->uiSettingsInit) return;
    a->uiSettingsInit = 1;
    a->uiSettings.crtOverlay     = 1;
    a->uiSettings.autoFollow     = 1;
    a->uiSettings.showReasoning  = 1;
    a->uiSettings.compactMode    = 0;
    a->uiSettings.avatarAutoOpen = 0;
    a->uiSettings.clock24h       = 1;
}

/* Case-insensitive compare — local so strict -std=c99 needs no _stricmp decl. */
static int app__icmp(const char *x, const char *y) {
    while (*x && *y) {
        int cx = (unsigned char)*x, cy = (unsigned char)*y;
        if (cx >= 'A' && cx <= 'Z') cx += 32;
        if (cy >= 'A' && cy <= 'Z') cy += 32;
        if (cx != cy) return cx - cy;
        x++; y++;
    }
    return (unsigned char)*x - (unsigned char)*y;
}

/* Fallback effort dial when model.options gives nothing parseable. */
static void app__effort_defaults(App *a) {
    static const char *lv[4] = { "minimal", "low", "medium", "high" };
    a->effortCount = 4;
    for (int i = 0; i < 4; i++) app__copy(a->effortLevels[i], 16, lv[i]);
    a->effortSelected = 2; /* medium */
    for (int i = 0; i < a->effortCount; i++)
        if (a->effort[0] && app__icmp(a->effortLevels[i], a->effort) == 0) { a->effortSelected = i; break; }
}

/* MEMORY: scan one directory for files matching `match` (NULL = "*.md"),
 * appending into memoryList. depth1Dirs walks immediate subdirectories
 * looking for SKILL.md (the skills tree layout). */
static void app__memory_scan_dir(App *a, const char *dir, int depth1Dirs) {
    char pattern[MAX_PATH];
    _snprintf(pattern, sizeof(pattern), "%s\\*", dir);
    pattern[sizeof(pattern) - 1] = '\0';

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (app__is_skipped_file(fd.cFileName)) continue;
        if (a->memoryCount >= APP_MAX_MEMORY) break;
        int isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        if (isDir) {
            if (depth1Dirs) {
                char sub[MAX_PATH];
                _snprintf(sub, sizeof(sub), "%s\\%s", dir, fd.cFileName);
                sub[sizeof(sub) - 1] = '\0';
                app__memory_scan_dir(a, sub, 0);
            }
            continue;
        }
        size_t n = strlen(fd.cFileName);
        if (n < 3 || app__icmp(fd.cFileName + n - 3, ".md") != 0) continue;

        MemoryFile *mf = &a->memoryList[a->memoryCount++];
        memset(mf, 0, sizeof(*mf));
        if (app__icmp(fd.cFileName, "SKILL.md") == 0) {
            /* Skill folders all hold a SKILL.md — show the folder name. */
            const char *slash = strrchr(dir, '\\');
            _snprintf(mf->name, sizeof(mf->name), "%s/SKILL.md", slash ? slash + 1 : dir);
            mf->name[sizeof(mf->name) - 1] = '\0';
        } else {
            app__copy(mf->name, sizeof(mf->name), fd.cFileName);
        }
        _snprintf(mf->path, sizeof(mf->path), "%s\\%s", dir, fd.cFileName);
        mf->path[sizeof(mf->path) - 1] = '\0';
        mf->sizeKb = (int)((fd.nFileSizeLow + 1023) / 1024);

        FILETIME lt; SYSTEMTIME st;
        if (FileTimeToLocalFileTime(&fd.ftLastWriteTime, &lt) &&
            FileTimeToSystemTime(&lt, &st)) {
            _snprintf(mf->modified, sizeof(mf->modified), "%04d-%02d-%02d %02d:%02d",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
            mf->modified[sizeof(mf->modified) - 1] = '\0';
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void app__memory_scan(App *a) {
    a->memoryCount = 0;
    char base[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    strncat(base, "\\hermes", sizeof(base) - strlen(base) - 1);

    char sub[MAX_PATH];
    app__memory_scan_dir(a, base, 0);                         /* top-level md */
    _snprintf(sub, sizeof(sub), "%s\\memories", base); sub[sizeof(sub) - 1] = '\0';
    app__memory_scan_dir(a, sub, 0);
    _snprintf(sub, sizeof(sub), "%s\\skills", base); sub[sizeof(sub) - 1] = '\0';
    app__memory_scan_dir(a, sub, 1);                          /* skills/<x>/SKILL.md */
}

static void app_module_open(App *a, int which) {
    if (!a) return;
    app_ui_settings_init(a);
    a->activeModule = which;
    a->moduleError[0] = '\0';
    a->moduleLoading = 0;

    switch (which) {
    case MOD_AGENTS:
        a->moduleLoading = 1;
        a->agentListLoading = 1;
        app_rpc_tracked(a, "agents.list", "{}", REQ_AGENTS_LIST);
        app_request_model_options(a);
        if (a->effortCount == 0) app__effort_defaults(a);
        app_add_activity(a, "MODULE_AGENTS", "Agents panel opened", 0);
        break;
    case MOD_SKILLS:
        a->moduleLoading = 1;
        a->skillListCount = 0;
        app_rpc_tracked(a, "skills.manage", "{\"action\":\"list\"}", REQ_SKILLS_LIST);
        app_rpc_tracked(a, "plugins.manage", "{\"action\":\"list\"}", REQ_PLUGINS_LIST);
        app_add_activity(a, "MODULE_SKILLS", "Skills panel opened", 0);
        break;
    case MOD_MEMORY:
        app__memory_scan(a);   /* local disk scan, no RPC */
        app_add_activity(a, "MODULE_MEMORY", "Memory panel opened", 0);
        break;
    case MOD_CRON:
        a->moduleLoading = 1;
        app_rpc_tracked(a, "cron.manage", "{\"action\":\"list\"}", REQ_CRON_LIST);
        app_add_activity(a, "MODULE_CRON", "Cron panel opened", 0);
        break;
    case MOD_SETTINGS:
        a->moduleLoading = 1;
        app_rpc_tracked(a, "config.get", "{\"key\":\"provider\"}", REQ_CONFIG_GET);
        app_add_activity(a, "MODULE_SETTINGS", "Settings panel opened", 0);
        break;
    default:
        a->activeModule = MOD_NONE;
        break;
    }
}

static void app_module_close(App *a) {
    if (!a) return;
    a->activeModule = MOD_NONE;
    a->moduleLoading = 0;
}

static void app_agent_set_effort(App *a, int idx) {
    if (!a || idx < 0 || idx >= a->effortCount) return;
    if (a->effortPending) return;
    const char *level = a->effortLevels[idx];

    /* Gateway shape (server.py config.set): key "reasoning" routes through
     * parse_reasoning_effort; without a session_id the write is global
     * (agent.reasoning_effort in config.yaml). Include the live session so
     * the running agent picks it up immediately. */
    char params[512];
    strcpy(params, "{\"key\":\"reasoning\",\"value\":");
    json_escape_into(params, sizeof(params), level);
    if (a->sessionId[0]) {
        strncat(params, ",\"session_id\":", sizeof(params) - strlen(params) - 1);
        json_escape_into(params, sizeof(params), a->sessionId);
    } else {
        strncat(params, ",\"scope\":\"global\"", sizeof(params) - strlen(params) - 1);
    }
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    a->effortPrevious = a->effortSelected;
    a->effortTarget = idx;
    a->effortPending = 1;
    app__copy(a->policyMessage, sizeof(a->policyMessage), "Applying reasoning effort...");
    app_rpc_tracked_policy(a, "config.set", params, REQ_EFFORT_SET,
                           a->sessionId[0] ? a->sessionId : "GLOBAL", level);
}

static void app_agent_activate(App *a, int idx) {
    (void)a; (void)idx; /* agents.list rows are informational processes. */
}

static void app_skill_toggle(App *a, int idx) {
    if (!a || idx < 0 || idx >= a->skillListCount) return;
    SkillInfo *s = &a->skillList[idx];
    if (!s->isPlugin) return;
    if (a->pluginTogglePending || !s->key[0]) return;
    int enable = !s->enabled;
    char params[512];
    strcpy(params, "{\"action\":\"toggle\",\"key\":");
    json_escape_into(params, sizeof(params), s->key);
    strncat(params, enable ? ",\"enable\":true}" : ",\"enable\":false}",
            sizeof(params) - strlen(params) - 1);
    a->pluginTogglePending = 1;
    a->pluginToggleTarget = idx;
    app__copy(a->pluginToggleKey, sizeof(a->pluginToggleKey), s->key);
    s->pending = 1;
    a->moduleError[0] = '\0';
    app_rpc_tracked(a, "plugins.manage", params, REQ_PLUGIN_TOGGLE);
}

static void app_cron_toggle(App *a, int idx) {
    if (!a || idx < 0 || idx >= a->cronCount) return;
    if (a->cronTogglePending) return;
    CronJob *c = &a->cronList[idx];
    int enable = !c->enabled;

    /* cron.manage routes "pause"/"resume" to cronjob(action=..., job_id=jid)
     * where jid comes from params["name"]. */
    char params[512];
    strcpy(params, enable ? "{\"action\":\"resume\",\"name\":"
                          : "{\"action\":\"pause\",\"name\":");
    json_escape_into(params, sizeof(params), c->id);
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    a->cronTogglePending = 1;
    a->cronToggleTarget = idx;
    app__copy(a->cronToggleId, sizeof(a->cronToggleId), c->id);
    c->pending = 1;
    a->moduleError[0] = '\0';
    app_rpc_tracked(a, "cron.manage", params, REQ_CRON_TOGGLE);
}

static void app_memory_open(App *a, int idx) {
    if (!a || idx < 0 || idx >= a->memoryCount) return;
    /* ShellExecuteA loaded at runtime: shellapi.h breaks under
     * WIN32_LEAN_AND_MEAN on TDM-GCC and build.bat does not link shell32. */
    typedef HINSTANCE (WINAPI *ShellExecFn)(HWND, LPCSTR, LPCSTR, LPCSTR, LPCSTR, INT);
    static ShellExecFn fn = NULL;
    static int tried = 0;
    if (!tried) {
        tried = 1;
        HMODULE m = LoadLibraryA("shell32.dll");
        if (m) fn = (ShellExecFn)GetProcAddress(m, "ShellExecuteA");
    }
    if (fn) {
        fn(NULL, "open", a->memoryList[idx].path, NULL, NULL, SW_SHOWNORMAL);
        app_add_activity(a, "MEMORY_OPEN", a->memoryList[idx].name, 0);
    } else {
        app__copy(a->moduleError, sizeof(a->moduleError), "shell32 unavailable — cannot open file");
    }
}

static void app_setting_toggle(App *a, int settingIdx) {
    if (!a) return;
    app_ui_settings_init(a);
    const char *label = "";
    int on = 0;
    switch (settingIdx) {
    case 0: on = (a->uiSettings.crtOverlay     = !a->uiSettings.crtOverlay);     label = "CRT_OVERLAY";      break;
    case 1: on = (a->uiSettings.autoFollow     = !a->uiSettings.autoFollow);     label = "AUTO_FOLLOW";      break;
    case 2: on = (a->uiSettings.showReasoning  = !a->uiSettings.showReasoning);  label = "SHOW_REASONING";   break;
    case 3: on = (a->uiSettings.compactMode    = !a->uiSettings.compactMode);    label = "COMPACT_MODE";     break;
    case 4: on = (a->uiSettings.avatarAutoOpen = !a->uiSettings.avatarAutoOpen); label = "AVATAR_AUTO_OPEN"; break;
    case 5: on = (a->uiSettings.clock24h       = !a->uiSettings.clock24h);       label = "CLOCK_24H";        break;
    default: return;
    }
    app_add_activity(a, label, on ? "ON" : "OFF", 0);
}

/* Working directory for new sessions, or "" to let Hermes decide. */
static const char *app_default_cwd(void) {
    static char resolved[MAX_PATH];
    static int  checked;
    if (!checked) {
        checked = 1;
        DWORD n = GetEnvironmentVariableA("HERMES_CWD", resolved, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) resolved[0] = '\0';
    }
    return resolved;
}

static void app_set_main_avatar(App *a, int idx) {
    if (!a) return;
    if (idx < 0) idx = 0;
    if (idx >= 6) idx = 5;
    a->mainAvatarIdx = idx;
    a->avatarPersona[0] = idx;
    const AvatarPersonaDef *p = app_get_persona(idx);
    app__copy(a->sessionPersonaPrompt, sizeof(a->sessionPersonaPrompt), p->personaPrompt);

    char msg[256];
    _snprintf(msg, sizeof(msg), "Avatar switched to %s (%s); agent behavior unchanged", p->name, p->archetype);
    msg[sizeof(msg) - 1] = '\0';
    app_add_activity(a, "AVATAR_SWITCH", msg, 0);
}

static void app_init_models(App *a) {
    if (!a || a->availableModelCount > 0) return;
    a->availableModelCount = 0;
    a->selectedModelIdx = -1;
    const char *m = a->model[0] ? a->model : a->modelName;
    if (m && *m) {
        app__copy(a->availableModels[0], sizeof(a->availableModels[0]), m);
        app__copy(a->availableModelProviders[0], sizeof(a->availableModelProviders[0]), a->provider);
        app__copy(a->availableModelLabels[0], sizeof(a->availableModelLabels[0]),
                  a->provider[0] ? a->provider : "Current provider");
        a->availableModelCount = 1;
        a->selectedModelIdx = 0;
    }
}

static void app_select_model(App *a, int modelIdx) {
    if (!a) return;
    app_init_models(a);
    if (modelIdx < 0 || modelIdx >= a->availableModelCount) return;

    const char *selectedModel = a->availableModels[modelIdx];
    const char *selectedProvider = a->availableModelProviders[modelIdx];

    char params[512];
    strcpy(params, "{\"key\":\"model\",\"value\":");
    char value[256];
    if (selectedProvider[0])
        _snprintf(value, sizeof(value), "--provider %s %s", selectedProvider, selectedModel);
    else
        _snprintf(value, sizeof(value), "%s", selectedModel);
    value[sizeof(value) - 1] = '\0';
    json_escape_into(params, sizeof(params), value);
    if (a->sessionId[0]) {
        strncat(params, ",\"session_id\":", sizeof(params) - strlen(params) - 1);
        json_escape_into(params, sizeof(params), a->sessionId);
    } else {
        strncat(params, ",\"scope\":\"global\"", sizeof(params) - strlen(params) - 1);
    }
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    app_rpc_tracked(a, "config.set", params, REQ_MODEL_SET);
    a->modelSwitchPending = 1;
    a->modelSwitchTargetIdx = modelIdx;
    _snprintf(a->modelSwitchMessage, sizeof(a->modelSwitchMessage),
              "Switching to %s...", selectedModel);
    a->modelSwitchMessage[sizeof(a->modelSwitchMessage) - 1] = '\0';
    app_add_activity(a, "MODEL_SWITCH_PENDING", selectedModel, 0);
}

static void app_toggle_model_picker(App *a) {
    if (!a) return;
    app_init_models(a);
    a->showModelPicker = !a->showModelPicker;
    if (a->showModelPicker) app_request_model_options(a);
}

static void app_new_session(App *a) {
    app_clear_transcript(a);
    app_init_models(a);
    a->sessionId[0] = a->storedId[0] = '\0';
    strcpy(a->sessionTitle, "NEW SESSION");
    a->streaming = 0;
    a->thinking[0] = '\0';
    a->tokIn = a->tokOut = a->tokReasoning = a->tokPrompt = 0;
    a->tokCompletion = a->tokTotal = a->contextUsed = a->contextMax = a->ctxPct = 0;
    a->usageCalls = a->contextKnown = 0;

    if (a->mainAvatarIdx < 0 || a->mainAvatarIdx >= 6) a->mainAvatarIdx = 0;
    a->avatarPersona[0] = a->mainAvatarIdx;
    app__copy(a->sessionPersonaPrompt, sizeof(a->sessionPersonaPrompt), AVATAR_PERSONAS[a->mainAvatarIdx].personaPrompt);

    if (!a->modelName[0] && a->model[0])
        app__copy(a->modelName, sizeof(a->modelName), a->model);
    if (!a->projectName[0]) {
        const char *cwd0 = app_default_cwd();
        app__copy(a->projectName, sizeof(a->projectName),
                  (cwd0 && *cwd0) ? cwd0 : "HERMES CONSOLE");
    }
    const char *cwd0 = app_default_cwd();
    if (cwd0 && *cwd0) {
        app__copy(a->cwd, sizeof(a->cwd), cwd0);
        app_scan_workspace(a);
    } else if (a->workspaceFileCount == 0) {
        app_init_workspace_files(a);
    }
    app_add_activity(a, "NEW_SESSION", "Initializing session", 0);
    app_add_task_step(a, "session_open", "Initialize Session");

    app_system(a, "Session opening — the agent is starting up. "
                  "First launch takes a few seconds while tools and skills load.");

    char params[MAX_PATH + 128];
    strcpy(params, "{\"cols\":110,\"source\":\"clay-console\"");
    const char *cwd = app_default_cwd();
    if (cwd && *cwd) {
        strncat(params, ",\"cwd\":", sizeof(params) - strlen(params) - 1);
        json_escape_into(params, sizeof(params), cwd);
    }
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    app_rpc(a, "session.create", params);
}

static void app_queue_prompt(App *a) {
    if (!a || a->composer.len == 0) return;
    if (a->queuedCount < 4) {
        app__copy(a->queuedPrompts[a->queuedCount], sizeof(a->queuedPrompts[a->queuedCount]), str_c(&a->composer));
        a->queuedCount++;
        app_add_activity(a, "PROMPT_QUEUED", str_c(&a->composer), 0);
        str_clear(&a->composer);
        a->caret = 0;
    }
}

static void app_submit(App *a) {
    if (!a->sessionId[0] || a->composer.len == 0) return;

    if (a->streaming) {
        app_queue_prompt(a);
        return;
    }

    /* Store prompt into history ring (max 8) */
    if (a->promptHistoryCount < 8) {
        app__copy(a->promptHistory[a->promptHistoryCount++], sizeof(a->promptHistory[0]), str_c(&a->composer));
    } else {
        memmove(&a->promptHistory[0], &a->promptHistory[1], sizeof(a->promptHistory[0]) * 7);
        app__copy(a->promptHistory[7], sizeof(a->promptHistory[7]), str_c(&a->composer));
    }
    a->promptHistoryIndex = -1;

    Block *b = app_push_block(a, BLK_USER);
    if (b) { str_set(&b->text, str_c(&a->composer)); b->done = 1; }

    app_add_activity(a, "PROMPT_SUBMIT", str_c(&a->composer), 0);
    app_add_task_step(a, "user_prompt", "Process User Prompt");
    app_update_task_step(a, "user_prompt", 1, 0);

    char params[16384];
    strcpy(params, "{\"session_id\":");
    json_escape_into(params, sizeof(params), a->sessionId);
    strncat(params, ",\"text\":", sizeof(params) - strlen(params) - 1);
    json_escape_into(params, sizeof(params), str_c(&a->composer));
    if (a->sessionPersonaPrompt[0]) {
        strncat(params, ",\"system_prompt\":", sizeof(params) - strlen(params) - 1);
        json_escape_into(params, sizeof(params), a->sessionPersonaPrompt);
        strncat(params, ",\"persona\":", sizeof(params) - strlen(params) - 1);
        json_escape_into(params, sizeof(params), a->sessionPersonaPrompt);
    }
    strncat(params, "}", sizeof(params) - strlen(params) - 1);

    app_rpc(a, "prompt.submit", params);

    str_clear(&a->composer);
    a->caret = 0;
    a->streaming = 1;
    a->followBottom = 1;      /* sending always jumps back to the newest turn */
    app_begin_turn(a);
    strcpy(a->thinking, "sending");
}

static void app_pop_queued_prompt(App *a) {
    if (!a || a->queuedCount <= 0 || a->streaming) return;
    str_set(&a->composer, a->queuedPrompts[0]);
    a->caret = a->composer.len;

    for (int i = 0; i < a->queuedCount - 1; i++) {
        app__copy(a->queuedPrompts[i], sizeof(a->queuedPrompts[i]), a->queuedPrompts[i + 1]);
    }
    a->queuedPrompts[a->queuedCount - 1][0] = '\0';
    a->queuedCount--;

    app_submit(a);
}

static void app_history_prev(App *a) {
    if (!a || a->promptHistoryCount <= 0) return;
    if (a->promptHistoryIndex == -1) {
        a->promptHistoryIndex = a->promptHistoryCount - 1;
    } else if (a->promptHistoryIndex > 0) {
        a->promptHistoryIndex--;
    } else {
        return;
    }
    str_set(&a->composer, a->promptHistory[a->promptHistoryIndex]);
    a->caret = a->composer.len;
}

static void app_history_next(App *a) {
    if (!a || a->promptHistoryCount <= 0 || a->promptHistoryIndex == -1) return;
    if (a->promptHistoryIndex < a->promptHistoryCount - 1) {
        a->promptHistoryIndex++;
        str_set(&a->composer, a->promptHistory[a->promptHistoryIndex]);
        a->caret = a->composer.len;
    } else {
        a->promptHistoryIndex = -1;
        str_clear(&a->composer);
        a->caret = 0;
    }
}

static void app_interrupt(App *a) {
    if (!a->sessionId[0] || !a->streaming) return;
    app_add_activity(a, "INTERRUPT", "User requested interrupt", 0);
    char params[256];
    strcpy(params, "{\"session_id\":");
    json_escape_into(params, sizeof(params), a->sessionId);
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    app_rpc(a, "session.interrupt", params);
    strcpy(a->thinking, "interrupting");
}

static void app_answer_approval(App *a, int choiceIndex) {
    if (!a->approvalPending || choiceIndex < 0 || choiceIndex >= a->choiceCount) return;
    app_add_activity(a, "APPROVAL_RESPOND", a->choices[choiceIndex], 0);
    app_update_task_step(a, "approval_request", 1, 0);
    char params[512];
    strcpy(params, "{\"choice\":");
    json_escape_into(params, sizeof(params), a->choices[choiceIndex]);
    strncat(params, ",\"session_id\":", sizeof(params) - strlen(params) - 1);
    json_escape_into(params, sizeof(params), a->approvalSessionId);
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    app_rpc(a, "approval.respond", params);
    a->approvalPending = 0;
    a->approvalSessionId[0] = '\0';
}

/* Volatile writes prevent the compiler from optimizing secret scrubbing away. */
static void app__secure_zero(void *ptr, size_t n) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    while (n--) *p++ = 0;
}

static void app__interactive_mark_session(App *a, const char *sid, int blocked) {
    for (int i = 0; i < a->sessionCount; i++)
        if (sid && strcmp(a->sessions[i].id, sid) == 0)
            a->sessions[i].blockedInput = blocked;
}

static void app_interactive_clear(App *a) {
    if (!a) return;
    app__interactive_mark_session(a, a->interactiveSessionId, 0);
    app__secure_zero(a->interactiveInput, sizeof(a->interactiveInput));
    a->interactiveInputLen = a->interactiveCaret = 0;
    a->interactivePending = 0;
    a->interactiveKind = INTERACTIVE_NONE;
    a->interactiveRequestId[0] = '\0';
    a->interactiveSessionId[0] = '\0';
    a->interactiveQuestion[0] = '\0';
    a->interactiveChoiceCount = 0;
    memset(a->interactiveChoices, 0, sizeof(a->interactiveChoices));
}

static void app_interactive_set_text(App *a, const char *text) {
    if (!a || !a->interactivePending) return;
    app__secure_zero(a->interactiveInput, sizeof(a->interactiveInput));
    if (text) {
        strncpy(a->interactiveInput, text, sizeof(a->interactiveInput) - 1);
        a->interactiveInput[sizeof(a->interactiveInput) - 1] = '\0';
    }
    a->interactiveInputLen = (int)strlen(a->interactiveInput);
    a->interactiveCaret = a->interactiveInputLen;
}

static void app_interactive_insert(App *a, const char *bytes, int n) {
    if (!a || !a->interactivePending || !bytes || n <= 0) return;
    if (a->interactiveInputLen + n >= (int)sizeof(a->interactiveInput)) return;
    memcpy(a->interactiveInput + a->interactiveInputLen, bytes, (size_t)n);
    a->interactiveInputLen += n;
    a->interactiveInput[a->interactiveInputLen] = '\0';
    a->interactiveCaret = a->interactiveInputLen;
}

static void app_interactive_backspace(App *a) {
    if (!a || !a->interactivePending || a->interactiveInputLen <= 0) return;
    int at = a->interactiveInputLen - 1;
    while (at > 0 && ((unsigned char)a->interactiveInput[at] & 0xC0) == 0x80) at--;
    app__secure_zero(a->interactiveInput + at,
                     sizeof(a->interactiveInput) - (size_t)at);
    a->interactiveInputLen = a->interactiveCaret = at;
}

static void app_interactive_respond(App *a, const char *answer) {
    if (!a || !a->interactivePending) return;
    const char *method = a->interactiveKind == INTERACTIVE_CLARIFY ? "clarify.respond" :
                         a->interactiveKind == INTERACTIVE_SUDO ? "sudo.respond" : "secret.respond";
    const char *field = a->interactiveKind == INTERACTIVE_CLARIFY ? "answer" :
                        a->interactiveKind == INTERACTIVE_SUDO ? "password" : "value";
    const char *value = answer ? answer : a->interactiveInput;
    char params[1536];
    strcpy(params, "{\"request_id\":");
    json_escape_into(params, sizeof(params), a->interactiveRequestId);
    strncat(params, ",\"", sizeof(params) - strlen(params) - 1);
    strncat(params, field, sizeof(params) - strlen(params) - 1);
    strncat(params, "\":", sizeof(params) - strlen(params) - 1);
    json_escape_into(params, sizeof(params), value ? value : "");
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    if (a->interactiveKind == INTERACTIVE_CLARIFY) app_rpc(a, method, params);
    else app_rpc_sensitive(a, method, params);
    /* Deliberately no transcript/activity call: values may be credentials. */
    app_interactive_clear(a);
    app__secure_zero(params, sizeof(params));
}

static void app_interactive_cancel(App *a) { app_interactive_respond(a, ""); }

static void app__copy(char *dst, size_t cap, const char *src) {
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

static void app_resume(App *a, const char *storedId) {
    if (!storedId || !*storedId) return;
    app_clear_transcript(a);
    a->streaming = 0;
    a->sessionId[0] = '\0';
    app__copy(a->storedId, sizeof(a->storedId), storedId);
    app_system(a, "Resuming session...");
    char params[256];
    strcpy(params, "{\"session_id\":");
    json_escape_into(params, sizeof(params), storedId);
    strncat(params, ",\"cols\":110}", sizeof(params) - strlen(params) - 1);
    app_rpc(a, "session.resume", params);
}

/* Counts entries in an object (used for the tools/skills tallies). */
static int app__count_nested(Json *j, int obj) {
    if (json_type(j, obj) != JS_OBJ) return 0;
    int total = 0;
    for (int c = j->nodes[obj].first; c >= 0; c = j->nodes[c].next) {
        if (j->nodes[c].type == JS_ARR) total += json_len(j, c);
        else total += 1;
    }
    return total;
}

static void app__apply_info(App *a, Json *j, int info) {
    if (info < 0) return;
    /* This active session snapshot is authoritative over older session-scoped
     * writes. Remove their RID routes first so a late reply cannot repaint it. */
    for (int i = 0; i < APP_RID_RING; i++) {
        int matchingSession = a->ridSession[i][0] &&
            ((a->sessionId[0] && strcmp(a->ridSession[i], a->sessionId) == 0) ||
             (a->storedId[0] && strcmp(a->ridSession[i], a->storedId) == 0));
        if (matchingSession &&
            (a->ridMethod[i] == REQ_YOLO_SET || a->ridMethod[i] == REQ_EFFORT_SET)) {
            if (a->ridMethod[i] == REQ_YOLO_SET) a->yoloPending = 0;
            if (a->ridMethod[i] == REQ_EFFORT_SET) a->effortPending = 0;
            a->ridMethod[i] = REQ_NONE;
            a->ridId[i] = -1;
            a->ridSession[i][0] = '\0';
            a->ridTarget[i][0] = '\0';
        }
    }
    const char *m = json_gets(j, info, "model", NULL);
    if (m) {
        app__copy(a->model, sizeof(a->model), m);
        app__copy(a->modelName, sizeof(a->modelName), m);
    }
    const char *p = json_gets(j, info, "provider", NULL);
    if (p) app__copy(a->provider, sizeof(a->provider), p);
    const char *c = json_gets(j, info, "cwd", NULL);
    if (c) {
        if (strcmp(a->cwd, c) != 0) {
            app__copy(a->cwd, sizeof(a->cwd), c);
            app__copy(a->explorerCwd, sizeof(a->explorerCwd), c);
            app_scan_workspace(a);
        }
    }
    const char *am = json_gets(j, info, "approval_mode", NULL);
    if (am) {
        app__copy(a->approvalMode, sizeof(a->approvalMode), am);
        a->fKeyStates.approvalsOn = strcmp(am, "off") != 0;
    }
    const char *re = json_gets(j, info, "reasoning_effort", NULL);
    if (re) {
        app__copy(a->effort, sizeof(a->effort), re);
        for (int i = 0; i < a->effortCount; i++)
            if (app__icmp(a->effortLevels[i], re) == 0) { a->effortSelected = i; break; }
    }
    const char *yo = json_gets(j, info, "yolo", NULL);
    if (yo) a->fKeyStates.yoloMode = strcmp(yo, "1") == 0 || strcmp(yo, "true") == 0;

    int tools = json_get(j, info, "tools");
    if (tools >= 0) a->toolCount = app__count_nested(j, tools);
    int skills = json_get(j, info, "skills");
    if (skills >= 0) a->skillCount = app__count_nested(j, skills);
    app__apply_usage(a, j, json_get(j, info, "usage"));
}

/* Loads prior messages returned by session.create / session.resume. */
static void app__load_history(App *a, Json *j, int messages) {
    if (json_type(j, messages) != JS_ARR) return;
    int n = json_len(j, messages);
    for (int i = 0; i < n; i++) {
        int m = json_at(j, messages, i);
        const char *role = json_gets(j, m, "role", "");
        if (strcmp(role, "done") == 0) continue;
        const char *content = json_gets(j, m, "content", "");
        if (!content || !*content) continue;
        BlockKind k = (strcmp(role, "user") == 0) ? BLK_USER : BLK_AGENT;
        if (k == BLK_DONE) continue;
        Block *b = app_push_block(a, k);
        if (b) { str_set(&b->text, content); b->done = 1; }
    }
}

static void app__on_turn_end(App *a) {
    if (!a) return;
    a->turnEndFrame = a->frame;
    a->turnEndPulse = 1;
    if (a->blockCount == 0 || a->blocks[a->blockCount - 1].kind != BLK_DONE) {
        Block *b = app_push_block(a, BLK_DONE);
        if (b) b->done = 1;
    }
}

static void app__handle_subagent_event(App *a, Json *j, int pl, const char *type) {
    if (!a || !type) return;

    if (strcmp(type, "subagent.start") == 0) {
        const char *sa_id = json_gets(j, pl, "subagent_id", NULL);
        if (!sa_id) sa_id = json_gets(j, pl, "child_session_id", NULL);
        if (!sa_id) sa_id = json_gets(j, pl, "id", "subagent");

        const char *sa_label = json_gets(j, pl, "label", NULL);
        if (!sa_label) sa_label = json_gets(j, pl, "preview", NULL);
        if (!sa_label) sa_label = json_gets(j, pl, "goal", NULL);
        if (!sa_label) sa_label = json_gets(j, pl, "task", NULL);
        if (!sa_label) sa_label = json_gets(j, pl, "title", "Subagent task");

        int slot = -1;
        for (int i = 0; i < a->subagentCount; i++) {
            if (strcmp(a->subagents[i].id, sa_id) == 0) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            if (a->subagentCount < 6) {
                slot = a->subagentCount++;
            } else {
                for (int i = 0; i < 6; i++) {
                    if (!a->subagents[i].active) { slot = i; break; }
                }
                if (slot < 0) {
                    unsigned oldest = a->subagents[0].lastSeen;
                    slot = 0;
                    for (int i = 1; i < 6; i++) {
                        if (a->subagents[i].lastSeen < oldest) {
                            oldest = a->subagents[i].lastSeen;
                            slot = i;
                        }
                    }
                }
            }
        }

        SubagentInfo *sa = &a->subagents[slot];
        app__copy(sa->id, sizeof(sa->id), sa_id);
        app__copy(sa->label, sizeof(sa->label), sa_label);
        sa->active = 1;
        sa->lastSeen = a->frame;
        sa->avatarIdx = (1 + slot) % 6;
        if (slot + 1 < 6) a->avatarPersona[1 + slot] = sa->avatarIdx;

        a->speakingAvatar = sa->avatarIdx;
        app_add_activity(a, "SUBAGENT_START", sa_label, 0);
        return;
    }

    if (strcmp(type, "subagent.text") == 0 ||
        strcmp(type, "subagent.thinking") == 0 ||
        strcmp(type, "subagent.tool") == 0) {

        const char *sa_id = json_gets(j, pl, "subagent_id", NULL);
        if (!sa_id) sa_id = json_gets(j, pl, "child_session_id", NULL);
        if (!sa_id) sa_id = json_gets(j, pl, "id", NULL);

        int avatar = -1;
        if (sa_id) {
            for (int i = 0; i < a->subagentCount; i++) {
                if (strcmp(a->subagents[i].id, sa_id) == 0) {
                    a->subagents[i].lastSeen = a->frame;
                    avatar = a->subagents[i].avatarIdx;
                    break;
                }
            }
        }
        if (avatar < 0) {
            for (int i = 0; i < a->subagentCount; i++) {
                if (a->subagents[i].active) {
                    avatar = a->subagents[i].avatarIdx;
                    break;
                }
            }
            if (avatar < 0) avatar = 1;
        }
        a->speakingAvatar = avatar;

        if (strcmp(type, "subagent.tool") == 0) {
            const char *tname = json_gets(j, pl, "tool_name", NULL);
            if (!tname) tname = json_gets(j, pl, "name", "subagent_tool");
            app_add_activity(a, "SUBAGENT_TOOL", tname, 0);
        }
        return;
    }

    if (strcmp(type, "subagent.complete") == 0) {
        const char *sa_id = json_gets(j, pl, "subagent_id", NULL);
        if (!sa_id) sa_id = json_gets(j, pl, "child_session_id", NULL);
        if (!sa_id) sa_id = json_gets(j, pl, "id", NULL);

        if (sa_id) {
            for (int i = 0; i < a->subagentCount; i++) {
                if (strcmp(a->subagents[i].id, sa_id) == 0) {
                    a->subagents[i].active = 0;
                    break;
                }
            }
        } else {
            for (int i = 0; i < a->subagentCount; i++) {
                a->subagents[i].active = 0;
            }
        }
        a->speakingAvatar = a->mainAvatarIdx;
        app_add_activity(a, "SUBAGENT_COMPLETE", sa_id ? sa_id : "Subagent completed", 0);
        return;
    }
}

static void app__on_event(App *a, Json *j, int params) {
    const char *type = json_gets(j, params, "type", "");
    int pl = json_get(j, params, "payload");

    if (strncmp(type, "subagent.", 9) == 0) {
        app__handle_subagent_event(a, j, pl, type);
        return;
    }

    if (strcmp(type, "cron.changed") == 0) {
        /* Refresh only the cron data; do not reopen/replace the active panel. */
        app_rpc_tracked(a, "cron.manage", "{\"action\":\"list\"}", REQ_CRON_LIST);
        return;
    }

    if (strcmp(type, "gateway.ready") == 0) {
        a->connected = 1;
        a->everConnected = 1;
        a->failed = 0;
        a->autoRevives = 1;   /* a healthy gateway earns back its one revive */
        app__copy(a->status, sizeof(a->status), "LINK ESTABLISHED");
        app_add_activity(a, "GATEWAY_READY", "Gateway connected", 0);
        app_add_task_step(a, "gw_connect", "Establish Gateway Connection");
        app_update_task_step(a, "gw_connect", 1, 0);
        app_rpc(a, "session.list", "{}");
        app_new_session(a);
        return;
    }

    if (strcmp(type, "message.start") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        app_begin_turn(a);
        a->moaActive = a->moaRefsDone = a->moaRefsTotal = 0;
        a->moaLabel[0] = a->moaPhase[0] = a->moaAggregator[0] = '\0';
        a->streaming = 1;
        app_add_activity(a, "MESSAGE_START", "Agent response started", 0);
        app_add_task_step(a, "msg_gen", "Generate Agent Response");
        return;
    }

    if (strcmp(type, "message.delta") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        a->speakingAvatar = a->mainAvatarIdx;
        const char *t = json_gets(j, pl, "text", "");
        Block *b = app_block_at(a, a->agentBlock);
        if (!b) { a->agentBlock = a->blockCount; b = app_push_block(a, BLK_AGENT); }
        if (b) str_append(&b->text, t, -1);
        a->streaming = 1;
        return;
    }

    if (strcmp(type, "message.interim") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *t = json_gets(j, pl, "text", "");
        if (!app__nonblank(t)) return;
        int streamedNode = json_get(j, pl, "already_streamed");
        int already_streamed = streamedNode >= 0 && json_bool(j, streamedNode, 0);
        Block *b = already_streamed ? app_block_at(a, a->agentBlock) : NULL;
        /* already_streamed means the event is only a seal marker; without a
         * live streamed block there is nothing to commit and replaying text
         * would duplicate output. */
        if (already_streamed && !b) return;
        if (b) {
            b->kind = BLK_INTERIM;
            b->done = 1;
        } else {
            b = app_push_block(a, BLK_INTERIM);
            if (b) { str_set(&b->text, t); b->done = 1; }
        }
        /* The next delta/final owns a fresh answer block. Interim never ends the turn. */
        a->agentBlock = -1;
        return;
    }

    if (strcmp(type, "message.complete") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *t = json_gets(j, pl, "text", NULL);
        Block *b = app_block_at(a, a->agentBlock);
        const char *status = json_gets(j, pl, "status", "");
        const char *failure_reason = json_gets(j, pl, "failure_reason", "");
        int partialNode = json_get(j, pl, "partial");
        int recoverableNode = json_get(j, pl, "recoverable");
        int partial = partialNode >= 0 && json_bool(j, partialNode, 0);
        int recoverable = recoverableNode >= 0 && json_bool(j, recoverableNode, 0);
        int failed = strcmp(status, "error") == 0 || strcmp(failure_reason, "billing") == 0;

        int already_reported = 0;
        if (!b && t && a->blockCount > 0) {
            Block *last = &a->blocks[a->blockCount - 1];
            if (last->failed && last->kind == BLK_SYSTEM && strstr(t, "failed"))
                already_reported = 1;
        }
        if (already_reported) {
            a->streaming = 0;
            a->thinking[0] = '\0';
            if (!a->noticeKey[0]) a->notice[0] = '\0';
            if (a->queuedCount > 0 && !a->streaming) {
                app_pop_queued_prompt(a);
            }
            return;
        }

        if (!b && t && *t) { a->agentBlock = a->blockCount; b = app_push_block(a, BLK_AGENT); }
        if (b && t && *t) str_set(&b->text, t);
        if (b) {
            b->done = 1;
            if (failed) b->failed = 1;
            if (t && strncmp(t, "API call failed", 15) == 0) {
                b->kind = BLK_SYSTEM;
                b->failed = 1;
            }
        }
        if (strcmp(failure_reason, "billing") == 0) {
            int billing = json_get(j, pl, "billing");
            const char *origin = json_gets(j, params, "session_id", NULL);
            a->billingActive = 1;
            a->billingPartial = partial;
            a->billingRecoverable = recoverable;
            app__copy(a->billingSessionId, sizeof(a->billingSessionId), origin ? origin : a->sessionId);
            app__copy(a->billingProvider, sizeof(a->billingProvider), json_gets(j, billing, "provider", ""));
            app__copy(a->billingProviderLabel, sizeof(a->billingProviderLabel), json_gets(j, billing, "provider_label", ""));
            app__copy(a->billingModel, sizeof(a->billingModel), json_gets(j, billing, "model", ""));
            app__copy(a->billingUrl, sizeof(a->billingUrl), json_gets(j, billing, "billing_url", ""));
            app__copy(a->billingMessage, sizeof(a->billingMessage), json_gets(j, billing, "message", ""));
            int isNous = json_get(j, billing, "is_nous");
            a->billingIsNous = isNous >= 0 && json_bool(j, isNous, 0);
        }
        a->streaming = 0;
        a->thinking[0] = '\0';
        if (!a->noticeKey[0]) a->notice[0] = '\0';

        app_add_activity(a, "MESSAGE_COMPLETE", "Agent response completed", 0);
        app_update_task_step(a, "msg_gen", 1, 0);
        app__on_turn_end(a);

        app__apply_usage(a, j, json_get(j, pl, "usage"));

        if (a->queuedCount > 0 && !a->streaming) {
            app_pop_queued_prompt(a);
        }
        return;
    }

    if (strcmp(type, "reasoning.delta") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *t = json_gets(j, pl, "text", "");
        Block *b = app_block_at(a, a->reasonBlock);
        if (!b) { a->reasonBlock = a->blockCount; b = app_push_block(a, BLK_REASONING); }
        if (b) str_append(&b->text, t, -1);
        return;
    }

    if (strcmp(type, "reasoning.available") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        Block *b = app_block_at(a, a->reasonBlock);
        if (b) b->done = 1;
        app_add_activity(a, "REASONING_COMPLETE", "Reasoning completed", 0);
        return;
    }

    if (strcmp(type, "thinking.delta") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        a->speakingAvatar = a->mainAvatarIdx;
        const char *t = json_gets(j, pl, "text", "");
        app__copy(a->thinking, sizeof(a->thinking), t);
        if (t && *t) {
            app_add_activity(a, "THINKING_DELTA", t, 0);
        }
        return;
    }

    if (strcmp(type, "tool.start") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *tname = json_gets(j, pl, "name", "tool");
        const char *tid = json_gets(j, pl, "tool_id", "tool");
        Block *b = app_push_block(a, BLK_TOOL);
        if (b) {
            app__copy(b->title, sizeof(b->title), tname);
            app__copy(b->toolId, sizeof(b->toolId), tid);
            str_set(&b->text, json_gets(j, pl, "context", ""));
            app__copy(b->meta, sizeof(b->meta), "running");
        }

        char upper_name[128];
        app__copy(upper_name, sizeof(upper_name), tname);
        for (char *p = upper_name; *p; p++) {
            if (*p >= 'a' && *p <= 'z') *p -= 32;
        }

        const char *ctx = json_gets(j, pl, "context", NULL);
        if (!ctx || !*ctx) ctx = json_gets(j, pl, "command", NULL);
        if (!ctx || !*ctx) ctx = json_gets(j, pl, "path", "");

        char prev[64];
        strncpy(prev, ctx ? ctx : "", 48);
        prev[48] = '\0';

        app_add_activity(a, upper_name, prev[0] ? prev : tname, 0);
        app_add_task_step(a, tid, tname);
        return;
    }

    if (strcmp(type, "tool.progress") == 0 || strcmp(type, "tool.generating") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *tid = json_gets(j, pl, "tool_id", "");
        Block *b = app_find_tool(a, tid);
        if (b) app__copy(b->meta, sizeof(b->meta), "working");
        app_add_activity(a, "TOOL_PROGRESS", tid, 0);
        return;
    }

    if (strcmp(type, "tool.output_risk") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *tid = json_gets(j, pl, "tool_id", "");
        const char *name = json_gets(j, pl, "name", "tool");
        Block *b = app_find_tool_named(a, tid, name);
        if (!b) {
            b = app_push_block(a, BLK_TOOL);
            if (b) {
                app__copy(b->title, sizeof(b->title), name);
                app__copy(b->toolId, sizeof(b->toolId), tid);
            }
        }
        if (b) {
            app__copy(b->risk, sizeof(b->risk), json_gets(j, pl, "risk", "low"));
            int redacted = json_get(j, pl, "redacted");
            if (redacted >= 0 && json_bool(j, redacted, 0))
                b->riskRedacted = 1; /* permanent for this tool invocation */
            b->riskFindings[0] = '\0';
            int findings = json_get(j, pl, "findings");
            int n = json_len(j, findings);
            for (int i = 0; i < n; i++) {
                const char *finding = json_str(j, json_at(j, findings, i), NULL);
                if (!finding || !*finding) continue;
                if (b->riskFindings[0]) strncat(b->riskFindings, "; ", sizeof(b->riskFindings) - strlen(b->riskFindings) - 1);
                strncat(b->riskFindings, finding, sizeof(b->riskFindings) - strlen(b->riskFindings) - 1);
            }
            app__copy(b->meta, sizeof(b->meta), b->riskRedacted ? "RISK · REDACTED" : "RISK WARNING");
        }
        app_add_activity(a, "TOOL_OUTPUT_RISK", b ? b->risk : "risk", 1);
        return;
    }

    if (strcmp(type, "tool.complete") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *tname = json_gets(j, pl, "name", "tool");
        const char *tid = json_gets(j, pl, "tool_id", "tool");
        Block *b = app_find_tool(a, tid);
        if (!b) {
            b = app_push_block(a, BLK_TOOL);
            if (b) app__copy(b->title, sizeof(b->title), tname);
        }

        double secs = json_getn(j, pl, "duration_s", -1);
        char dur_str[32] = "";
        if (secs >= 0) {
            _snprintf(dur_str, sizeof(dur_str), "%.1fs", secs);
            dur_str[sizeof(dur_str) - 1] = '\0';
        }

        if (b) {
            if (!b->riskRedacted) {
                if (dur_str[0]) app__copy(b->meta, sizeof(b->meta), dur_str);
                else            app__copy(b->meta, sizeof(b->meta), "done");
            }

            if (!b->riskRedacted) {
                int res = json_get(j, pl, "result");
                const char *rs = json_str(j, res, NULL);
                if (rs && *rs) {
                    char preview[400];
                    strncpy(preview, rs, sizeof(preview) - 1);
                    preview[sizeof(preview) - 1] = '\0';
                    if (b->text.len == 0) str_set(&b->text, preview);
                }
            }
            b->done = 1;
        }

        int is_failed = 0;
        const char *err = json_gets(j, pl, "error", NULL);
        if (err && *err) is_failed = 1;
        int failed_val = json_get(j, pl, "failed");
        if (failed_val >= 0 && json_bool(j, failed_val, 0)) is_failed = 1;
        const char *st = json_gets(j, pl, "status", NULL);
        if (st && strcmp(st, "failed") == 0) is_failed = 1;

        app_update_task_step_ext(a, tid, 1, is_failed, dur_str[0] ? dur_str : NULL);

        char upper_name[128];
        app__copy(upper_name, sizeof(upper_name), tname);
        for (char *p = upper_name; *p; p++) {
            if (*p >= 'a' && *p <= 'z') *p -= 32;
        }
        char act_done[160];
        _snprintf(act_done, sizeof(act_done), "%s_DONE", upper_name);
        act_done[sizeof(act_done) - 1] = '\0';

        app_add_activity(a, act_done, is_failed ? "Failed" : (dur_str[0] ? dur_str : "Completed"), is_failed);
        return;
    }

    if (strcmp(type, "notification.show") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *text = json_gets(j, pl, "text", "");
        if (!app__nonblank(text)) return;
        const char *key = json_gets(j, pl, "key", NULL);
        if (!key) key = json_gets(j, pl, "id", "notification");
        app__copy(a->noticeKey, sizeof(a->noticeKey), key);
        app__copy(a->notice, sizeof(a->notice), text);
        app__copy(a->noticeLevel, sizeof(a->noticeLevel), json_gets(j, pl, "level", "info"));
        app__copy(a->noticeKind, sizeof(a->noticeKind), json_gets(j, pl, "kind", "notice"));
        double ttl_ms = json_getn(j, pl, "ttl_ms", 0);
        if (ttl_ms > 0) {
            unsigned frames = (unsigned)((ttl_ms + 32.0) / 33.0);
            if (!frames) frames = 1;
            if (frames > 0x7fffffffu) frames = 0x7fffffffu;
            a->noticeExpires = a->frame + frames;
        } else a->noticeExpires = 0;
        app_add_activity(a, "NOTIFICATION", text, strcmp(a->noticeLevel, "error") == 0);
        return;
    }

    if (strcmp(type, "notification.clear") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *key = json_gets(j, pl, "key", NULL);
        if (key && strcmp(key, a->noticeKey) == 0) app__clear_notice(a);
        return;
    }

    if (strcmp(type, "moa.reference") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        const char *text = json_gets(j, pl, "text", "");
        if (!app__nonblank(text)) return;
        const char *label = json_gets(j, pl, "label", "reference");
        int index = (int)json_getn(j, pl, "index", 0);
        int count = (int)json_getn(j, pl, "count", 0);
        Block *b = app_push_block(a, BLK_MOA_REFERENCE);
        if (b) {
            if (index > 0 && count > 0)
                _snprintf(b->title, sizeof(b->title), "MOA REF %d/%d - %s", index, count, label);
            else _snprintf(b->title, sizeof(b->title), "MOA REFERENCE - %s", label);
            b->title[sizeof(b->title) - 1] = '\0';
            str_set(&b->text, text);
            b->done = 1;
        }
        a->moaActive = 1;
        return;
    }

    if (strcmp(type, "moa.progress") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        int done = (int)json_getn(j, pl, "refs_done", 0);
        int total = (int)json_getn(j, pl, "refs_total", 0);
        if (done < 0) done = 0;
        if (total < 0) total = 0;
        if (total && done > total) done = total;
        /* A reset to 1/N deterministically starts a new fan-out. */
        if (done == 1 && a->moaRefsDone >= done) a->moaPhase[0] = a->moaAggregator[0] = '\0';
        a->moaActive = 1; a->moaRefsDone = done; a->moaRefsTotal = total;
        app__copy(a->moaLabel, sizeof(a->moaLabel), json_gets(j, pl, "label", ""));
        return;
    }

    if (strcmp(type, "moa.phase") == 0 || strcmp(type, "moa.aggregating") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        a->moaActive = 1;
        app__copy(a->moaPhase, sizeof(a->moaPhase),
                  strcmp(type, "moa.aggregating") == 0 ? "aggregator" : json_gets(j, pl, "phase", ""));
        app__copy(a->moaAggregator, sizeof(a->moaAggregator), json_gets(j, pl, "aggregator", ""));
        if (strcmp(type, "moa.phase") == 0) {
            a->moaRefsDone = (int)json_getn(j, pl, "refs_done", a->moaRefsDone);
            a->moaRefsTotal = (int)json_getn(j, pl, "refs_total", a->moaRefsTotal);
        }
        return;
    }

    if (strcmp(type, "status.update") == 0) {
        const char *text = json_gets(j, pl, "text", "");
        if (text && *text) {
            app__copy(a->notice, sizeof(a->notice), text);
            app__copy(a->thinking, sizeof(a->thinking), text);
            int isFail = (strstr(text, "failed") || strstr(text, "Failed")) ? 1 : 0;
            app_add_activity(a, "STATUS_UPDATE", text, isFail);
            if (isFail) {
                Block *b = app_push_block(a, BLK_SYSTEM);
                if (b) { str_set(&b->text, text); b->done = 1; b->failed = 1; }
            }
        }
        return;
    }

    if (strcmp(type, "session.info") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        app__apply_usage(a, j, json_get(j, pl, "usage"));
        app__apply_info(a, j, pl);
        app_add_activity(a, "SESSION_INFO", a->model[0] ? a->model : "Updated info", 0);
        return;
    }

    if (strcmp(type, "session.usage") == 0) {
        if (!app__event_for_active_session(a, j, params)) return;
        int usage = json_get(j, pl, "usage");
        app__apply_usage(a, j, usage >= 0 ? usage : pl);
        return;
    }

    if (strcmp(type, "session.title") == 0) {
        const char *t = json_gets(j, pl, "title", NULL);
        if (t) {
            app__copy(a->sessionTitle, sizeof(a->sessionTitle), t);
            app_add_activity(a, "SESSION_TITLE", t, 0);
        }
        return;
    }

    if (strcmp(type, "sessions.changed") == 0) {
        app_rpc(a, "session.list", "{}");
        app_add_activity(a, "SESSIONS_CHANGED", "List updated", 0);
        return;
    }

    if (strcmp(type, "clarify.request") == 0 ||
        strcmp(type, "sudo.request") == 0 ||
        strcmp(type, "secret.request") == 0) {
        /* A replacement request must scrub a previous credential first. */
        if (a->interactivePending) app_interactive_clear(a);
        a->interactivePending = 1;
        a->interactiveKind = strcmp(type, "clarify.request") == 0 ? INTERACTIVE_CLARIFY :
                             strcmp(type, "sudo.request") == 0 ? INTERACTIVE_SUDO : INTERACTIVE_SECRET;
        app__copy(a->interactiveRequestId, sizeof(a->interactiveRequestId),
                  json_gets(j, pl, "request_id", ""));
        const char *origin = json_gets(j, params, "session_id", NULL);
        app__copy(a->interactiveSessionId, sizeof(a->interactiveSessionId),
                  origin ? origin : a->sessionId);
        const char *question = a->interactiveKind == INTERACTIVE_CLARIFY ?
                               json_gets(j, pl, "question", "Input required") :
                               json_gets(j, pl, "prompt",
                                   a->interactiveKind == INTERACTIVE_SUDO ?
                                   "Enter sudo password" : "Enter secret credential");
        app__copy(a->interactiveQuestion, sizeof(a->interactiveQuestion), question);
        a->interactiveChoiceCount = 0;
        if (a->interactiveKind == INTERACTIVE_CLARIFY) {
            int choices = json_get(j, pl, "choices");
            int n = json_len(j, choices);
            for (int i = 0; i < n && i < APP_MAX_CHOICES; i++) {
                const char *choice = json_str(j, json_at(j, choices, i), NULL);
                if (choice) app__copy(a->interactiveChoices[a->interactiveChoiceCount++],
                                      sizeof(a->interactiveChoices[0]), choice);
            }
        }
        app__interactive_mark_session(a, a->interactiveSessionId, 1);
        return;
    }

    if (strcmp(type, "clarify.expire") == 0 ||
        strcmp(type, "sudo.expire") == 0 ||
        strcmp(type, "secret.expire") == 0) {
        const char *rid = json_gets(j, pl, "request_id", "");
        /* Ignore stale expiry notifications for a newer prompt. */
        if (a->interactivePending && strcmp(rid, a->interactiveRequestId) == 0)
            app_interactive_clear(a);
        return;
    }

    if (strcmp(type, "approval.request") == 0) {
        a->approvalPending = 1;
        const char *approvalSessionId = json_gets(j, params, "session_id", NULL);
        app__copy(a->approvalSessionId, sizeof(a->approvalSessionId),
                  approvalSessionId ? approvalSessionId : a->sessionId);
        const char *tool = json_gets(j, pl, "tool", NULL);
        if (!tool) tool = json_gets(j, pl, "name", "action");
        _snprintf(a->approvalTitle, sizeof(a->approvalTitle), "%s", tool);
        a->approvalTitle[sizeof(a->approvalTitle) - 1] = '\0';

        const char *cmd = json_gets(j, pl, "command", NULL);
        if (!cmd) cmd = json_gets(j, pl, "detail", NULL);
        if (!cmd) cmd = json_gets(j, pl, "context", "");
        app__copy(a->approvalBody, sizeof(a->approvalBody), cmd);

        a->choiceCount = 0;
        int ch = json_get(j, pl, "choices");
        int n = json_len(j, ch);
        for (int i = 0; i < n && a->choiceCount < APP_MAX_CHOICES; i++) {
            const char *c = json_str(j, json_at(j, ch, i), NULL);
            if (c) app__copy(a->choices[a->choiceCount++], 24, c);
        }
        if (a->choiceCount == 0) {
            app__copy(a->choices[0], 24, "once");
            app__copy(a->choices[1], 24, "deny");
            a->choiceCount = 2;
        }
        app_add_activity(a, "APPROVAL_REQUEST", a->approvalTitle, 0);
        app_add_task_step(a, "approval_request", "Awaiting Approval");
        return;
    }

    if (strcmp(type, "turn.error") == 0 || strcmp(type, "control.error") == 0) {
        if (strcmp(type, "turn.error") == 0 && !app__event_for_active_session(a, j, params)) return;
        const char *msg = json_gets(j, pl, "message", NULL);
        if (!msg) msg = json_gets(j, pl, "error", "The turn failed.");
        Block *b = app_push_block(a, BLK_SYSTEM);
        if (b) { str_set(&b->text, msg); b->done = 1; b->failed = 1; }
        a->streaming = 0;
        a->thinking[0] = '\0';
        app_add_activity(a, "TURN_ERROR", msg, 1);
        app_update_task_step(a, "msg_gen", 0, 1);
        return;
    }

    if (strcmp(type, "turn.end") == 0 || strcmp(type, "interrupt.ack") == 0) {
        if (strcmp(type, "turn.end") == 0 && !app__event_for_active_session(a, j, params)) return;
        a->streaming = 0;
        a->thinking[0] = '\0';
        for (int i = 0; i < a->blockCount; i++) a->blocks[i].done = 1;
        for (int i = 0; i < a->taskChecklistCount; i++) a->taskChecklist[i].completed = 1;
        app_add_activity(a, "TURN_END", "Turn ended", 0);
        app__on_turn_end(a);
        if (a->queuedCount > 0 && !a->streaming) {
            app_pop_queued_prompt(a);
        }
        return;
    }
}

/* -------------------------------------------------- module panel responses */

/* Copies an object member's key (from the parse string pool) as a C string. */
static void app__member_key(Json *j, int node, char *dst, size_t cap) {
    dst[0] = '\0';
    if (node < 0 || node >= j->nodeCount) return;
    if (j->nodes[node].keyOff < 0) return;
    int n = j->nodes[node].keyLen;
    if (n > (int)cap - 1) n = (int)cap - 1;
    memcpy(dst, j->sbuf + j->nodes[node].keyOff, (size_t)n);
    dst[n] = '\0';
}

/* Ask the gateway for the active session's authoritative policy snapshot. */
static void app__request_active_info(App *a) {
    if (!a->sessionId[0]) return;
    char params[192] = "{\"session_id\":";
    json_escape_into(params, sizeof(params), a->sessionId);
    strncat(params, "}", sizeof(params) - strlen(params) - 1);
    app_rpc(a, "session.status", params);
}

static int app__policy_origin_is_active(App *a, const char *originSession) {
    if (originSession && strcmp(originSession, "GLOBAL") == 0) return 1;
    if (!originSession || !*originSession) return 0;
    return (a->sessionId[0] && strcmp(originSession, a->sessionId) == 0) ||
           (a->storedId[0] && strcmp(originSession, a->storedId) == 0);
}

static int app__supported_effort(App *a, const char *value) {
    if (!value || !*value) return 0;
    if (strcmp(value, "none") == 0 || strcmp(value, "low") == 0 ||
        strcmp(value, "medium") == 0 || strcmp(value, "high") == 0) return 1;
    for (int i = 0; i < a->effortCount; i++)
        if (strcmp(value, a->effortLevels[i]) == 0) return 1;
    return 0;
}

/* Handles one tracked module response; result/error node indices from the
 * frame (either may be -1). Returns nothing — always leaves App consistent. */
static void app__on_module_response(App *a, Json *j, int result, int error, int kind,
                                    const char *originSession, const char *requestedTarget) {
    if ((kind == REQ_YOLO_SET || kind == REQ_EFFORT_SET) &&
        !app__policy_origin_is_active(a, originSession)) {
        if (kind == REQ_YOLO_SET) a->yoloPending = 0;
        if (kind == REQ_EFFORT_SET) a->effortPending = 0;
        app__copy(a->policyMessage, sizeof(a->policyMessage),
                  "Policy response ignored after session switch; refreshing active session");
        app__request_active_info(a);
        return;
    }
    if (error >= 0) {
        const char *msg = json_gets(j, error, "message", "module request failed");
        if (kind == REQ_YOLO_SET) {
            a->yoloPending = 0;
            a->fKeyStates.yoloMode = a->yoloPrevious;
            app__copy(a->policyMessage, sizeof(a->policyMessage), msg);
        } else if (kind == REQ_APPROVAL_MODE_SET) {
            a->approvalModePending = 0;
            app__copy(a->approvalMode, sizeof(a->approvalMode), a->approvalModePrevious);
            a->fKeyStates.approvalsOn = strcmp(a->approvalMode, "off") != 0;
            app__copy(a->policyMessage, sizeof(a->policyMessage), msg);
        } else if (kind == REQ_EFFORT_SET) {
            a->effortPending = 0;
            a->effortSelected = a->effortPrevious;
            app__copy(a->policyMessage, sizeof(a->policyMessage), msg);
        } else if (kind == REQ_MODEL_OPTIONS) {
            a->modelOptionsLoading = 0;
            app__copy(a->modelSwitchMessage, sizeof(a->modelSwitchMessage), msg);
        } else if (kind == REQ_MODEL_SET) {
            a->modelSwitchPending = 0;
            a->modelSwitchTargetIdx = -1;
            app__copy(a->modelSwitchMessage, sizeof(a->modelSwitchMessage), msg);
        } else if (kind == REQ_AGENTS_LIST) {
            a->agentListLoading = 0;
        } else if (kind == REQ_PLUGIN_TOGGLE) {
            if (a->pluginToggleTarget >= 0 && a->pluginToggleTarget < a->skillListCount)
                a->skillList[a->pluginToggleTarget].pending = 0;
            a->pluginTogglePending = 0;
            a->pluginToggleTarget = -1;
        } else if (kind == REQ_CRON_TOGGLE) {
            if (a->cronToggleTarget >= 0 && a->cronToggleTarget < a->cronCount)
                a->cronList[a->cronToggleTarget].pending = 0;
            a->cronTogglePending = 0;
            a->cronToggleTarget = -1;
        }
        app__copy(a->moduleError, sizeof(a->moduleError), msg);
        a->moduleLoading = (a->activeModule == MOD_AGENTS) ?
                           (a->agentListLoading || a->modelOptionsLoading) : 0;
        app_add_activity(a, kind == REQ_MODEL_SET ? "MODEL_SWITCH_ERROR" : "MODULE_ERROR", msg, 1);
        return;
    }
    if (result < 0) {
        if (kind == REQ_YOLO_SET) a->yoloPending = 0;
        if (kind == REQ_APPROVAL_MODE_SET) a->approvalModePending = 0;
        if (kind == REQ_EFFORT_SET) a->effortPending = 0;
        if (kind == REQ_MODEL_OPTIONS) a->modelOptionsLoading = 0;
        if (kind == REQ_MODEL_SET) {
            a->modelSwitchPending = 0;
            app__copy(a->modelSwitchMessage, sizeof(a->modelSwitchMessage), "Model switch returned no result");
            app__copy(a->moduleError, sizeof(a->moduleError), a->modelSwitchMessage);
        }
        if (kind == REQ_AGENTS_LIST) a->agentListLoading = 0;
        if (kind == REQ_PLUGIN_TOGGLE) {
            if (a->pluginToggleTarget >= 0 && a->pluginToggleTarget < a->skillListCount)
                a->skillList[a->pluginToggleTarget].pending = 0;
            a->pluginTogglePending = 0;
            a->pluginToggleTarget = -1;
            app__copy(a->moduleError, sizeof(a->moduleError), "plugin toggle returned no result");
        }
        if (kind == REQ_CRON_TOGGLE) {
            if (a->cronToggleTarget >= 0 && a->cronToggleTarget < a->cronCount)
                a->cronList[a->cronToggleTarget].pending = 0;
            a->cronTogglePending = 0;
            a->cronToggleTarget = -1;
            app__copy(a->moduleError, sizeof(a->moduleError), "cron toggle returned no result");
        }
        a->moduleLoading = (a->activeModule == MOD_AGENTS) ?
                           (a->agentListLoading || a->modelOptionsLoading) : 0;
        return;
    }

    switch (kind) {

    case REQ_AGENTS_LIST: {
        /* {"processes":[{"session_id","command","status","uptime"}]} */
        a->agentCount = 0;
        int procs = json_get(j, result, "processes");
        if (json_type(j, procs) != JS_ARR) {
            app__copy(a->moduleError, sizeof(a->moduleError), "agents.list: unexpected shape");
        } else {
            int n = json_len(j, procs);
            for (int i = 0; i < n && a->agentCount < APP_MAX_AGENTS; i++) {
                int p = json_at(j, procs, i);
                AgentInfo *ag = &a->agentList[a->agentCount++];
                memset(ag, 0, sizeof(*ag));
                app__copy(ag->name, sizeof(ag->name), json_gets(j, p, "session_id", "agent"));
                const char *cmd = json_gets(j, p, "command", "");
                const char *st  = json_gets(j, p, "status", "");
                _snprintf(ag->desc, sizeof(ag->desc), "%s%s%s",
                          st, (st[0] && cmd[0]) ? " — " : "", cmd);
                ag->desc[sizeof(ag->desc) - 1] = '\0';
                ag->isActive = (strcmp(st, "running") == 0);
            }
        }
        a->agentListLoading = 0;
        a->moduleLoading = a->modelOptionsLoading;
        break;
    }

    case REQ_MODEL_OPTIONS: {
        /* Live shape: {providers:[{slug,label,authenticated,models:[string]}],
         * model,provider}.  Never expose providers known to be unauthenticated. */
        const char *currentModel = json_gets(j, result, "model", NULL);
        const char *currentProvider = json_gets(j, result, "provider", NULL);
        if (currentModel && *currentModel) {
            app__copy(a->model, sizeof(a->model), currentModel);
            app__copy(a->modelName, sizeof(a->modelName), currentModel);
        }
        if (currentProvider && *currentProvider)
            app__copy(a->provider, sizeof(a->provider), currentProvider);

        a->availableModelCount = 0;
        a->selectedModelIdx = -1;
        int providers = json_get(j, result, "providers");
        if (json_type(j, providers) == JS_ARR) {
            int pn = json_len(j, providers);
            for (int pi = 0; pi < pn && a->availableModelCount < 64; pi++) {
                int p = json_at(j, providers, pi);
                int auth = json_get(j, p, "authenticated");
                if (auth >= 0 && !json_bool(j, auth, 0)) continue;
                const char *slug = json_gets(j, p, "slug", "");
                const char *label = json_gets(j, p, "label", slug);
                int models = json_get(j, p, "models");
                if (json_type(j, models) != JS_ARR) continue;
                int mn = json_len(j, models);
                for (int mi = 0; mi < mn && a->availableModelCount < 64; mi++) {
                    const char *m = json_str(j, json_at(j, models, mi), NULL);
                    if (!m || !*m) continue;
                    int idx = a->availableModelCount++;
                    app__copy(a->availableModels[idx], sizeof(a->availableModels[idx]), m);
                    app__copy(a->availableModelProviders[idx], sizeof(a->availableModelProviders[idx]), slug);
                    app__copy(a->availableModelLabels[idx], sizeof(a->availableModelLabels[idx]), label);
                    const char *wantModel = currentModel && *currentModel ? currentModel : a->model;
                    const char *wantProvider = currentProvider && *currentProvider ? currentProvider : a->provider;
                    if (wantModel[0]) {
                        char qualified[192];
                        _snprintf(qualified, sizeof(qualified), "%s/%s", slug, m);
                        qualified[sizeof(qualified) - 1] = '\0';
                        if ((app__icmp(m, wantModel) == 0 || app__icmp(qualified, wantModel) == 0) &&
                            (!wantProvider[0] || app__icmp(slug, wantProvider) == 0))
                            a->selectedModelIdx = idx;
                    }
                }
            }
        }
        if (a->availableModelCount == 0) {
            app_init_models(a); /* seeds only the actual current model, if known */
            app__copy(a->modelSwitchMessage, sizeof(a->modelSwitchMessage),
                      "No authenticated model choices were returned");
            app__copy(a->moduleError, sizeof(a->moduleError), a->modelSwitchMessage);
        }

        /* look for an efforts list if one exists, else keep the hardcoded fallback dial. */
        int arr = json_get(j, result, "reasoning_efforts");
        if (json_type(j, arr) != JS_ARR) arr = json_get(j, result, "efforts");
        if (json_type(j, arr) == JS_ARR && json_len(j, arr) > 0) {
            a->effortCount = 0;
            int n = json_len(j, arr);
            for (int i = 0; i < n && a->effortCount < 6; i++) {
                const char *lv = json_str(j, json_at(j, arr, i), NULL);
                if (lv && *lv) app__copy(a->effortLevels[a->effortCount++], 16, lv);
            }
        }
        if (a->effortCount == 0) app__effort_defaults(a);
        for (int i = 0; i < a->effortCount; i++)
            if (a->effort[0] && app__icmp(a->effortLevels[i], a->effort) == 0) { a->effortSelected = i; break; }
        a->modelOptionsLoading = 0;
        a->moduleLoading = (a->activeModule == MOD_AGENTS) ? a->agentListLoading : 0;
        break;
    }

    case REQ_MODEL_SET: {
        int confirmNode = json_get(j, result, "confirm_required");
        int confirmRequired = (confirmNode >= 0) ? json_bool(j, confirmNode, 0) : 0;
        const char *warning = json_gets(j, result, "warning", NULL);
        const char *confirmMessage = json_gets(j, result, "confirm_message", NULL);
        int deferredNode = json_get(j, result, "deferred");
        int deferred = (deferredNode >= 0) ? json_bool(j, deferredNode, 0) : 0;
        int idx = a->modelSwitchTargetIdx;
        a->modelSwitchPending = 0;

        if (confirmRequired) {
            const char *msg = (confirmMessage && *confirmMessage) ? confirmMessage :
                              "Model switch requires confirmation and was not applied";
            app__copy(a->modelSwitchMessage, sizeof(a->modelSwitchMessage), msg);
            app__copy(a->moduleError, sizeof(a->moduleError), msg);
            app_add_activity(a, "MODEL_SWITCH_CONFIRM_REQUIRED", msg, 1);
        } else if (idx < 0 || idx >= a->availableModelCount) {
            app__copy(a->modelSwitchMessage, sizeof(a->modelSwitchMessage),
                      "Model switch response no longer matches the catalog");
            app__copy(a->moduleError, sizeof(a->moduleError), a->modelSwitchMessage);
            app_add_activity(a, "MODEL_SWITCH_ERROR", a->modelSwitchMessage, 1);
        } else {
            const char *resultModel = json_gets(j, result, "model", NULL);
            const char *resultProvider = json_gets(j, result, "provider", NULL);
            const char *resultValue = json_gets(j, result, "value", NULL);
            if ((!resultModel || !*resultModel) && resultValue && *resultValue &&
                strncmp(resultValue, "--provider ", 11) != 0)
                resultModel = resultValue;
            if (!resultModel || !*resultModel) resultModel = a->availableModels[idx];
            if (!resultProvider || !*resultProvider) resultProvider = a->availableModelProviders[idx];
            app__copy(a->model, sizeof(a->model), resultModel);
            app__copy(a->modelName, sizeof(a->modelName), resultModel);
            app__copy(a->provider, sizeof(a->provider), resultProvider);
            a->selectedModelIdx = idx;
            a->moduleError[0] = '\0';
            if (warning && *warning)
                app__copy(a->modelSwitchMessage, sizeof(a->modelSwitchMessage), warning);
            else if (deferred)
                app__copy(a->modelSwitchMessage, sizeof(a->modelSwitchMessage),
                          "Model switch accepted and deferred by the gateway");
            else {
                _snprintf(a->modelSwitchMessage, sizeof(a->modelSwitchMessage),
                          "Switched to %s", resultModel);
                a->modelSwitchMessage[sizeof(a->modelSwitchMessage) - 1] = '\0';
            }
            app_add_activity(a, deferred ? "MODEL_SWITCH_DEFERRED" : "MODEL_SWITCH_OK",
                             a->modelSwitchMessage, 0);
        }
        a->modelSwitchTargetIdx = -1;
        break;
    }

    case REQ_SKILLS_LIST: {
        /* {"skills": {"<category>": ["name", ...], ...}} */
        int sk = json_get(j, result, "skills");
        if (json_type(j, sk) != JS_OBJ) {
            app__copy(a->moduleError, sizeof(a->moduleError), "skills.manage: unexpected shape");
        } else {
            /* keep any plugins already merged in; rebuild the skill rows */
            SkillInfo plugins[APP_MAX_SKILLS];
            int pn = 0;
            for (int i = 0; i < a->skillListCount && pn < APP_MAX_SKILLS; i++)
                if (a->skillList[i].isPlugin) plugins[pn++] = a->skillList[i];
            a->skillListCount = 0;

            char cat[64];
            for (int c = j->nodes[sk].first; c >= 0; c = j->nodes[c].next) {
                app__member_key(j, c, cat, sizeof(cat));
                if (json_type(j, c) != JS_ARR) continue;
                int n = json_len(j, c);
                for (int i = 0; i < n && a->skillListCount < APP_MAX_SKILLS; i++) {
                    const char *nm = json_str(j, json_at(j, c, i), NULL);
                    if (!nm || !*nm) continue;
                    SkillInfo *s = &a->skillList[a->skillListCount++];
                    memset(s, 0, sizeof(*s));
                    app__copy(s->name, sizeof(s->name), nm);
                    app__copy(s->desc, sizeof(s->desc), cat[0] ? cat : "general");
                    s->enabled = 1;
                    s->isPlugin = 0;
                }
            }
            for (int i = 0; i < pn && a->skillListCount < APP_MAX_SKILLS; i++)
                a->skillList[a->skillListCount++] = plugins[i];
            a->skillCount = a->skillListCount;
        }
        a->moduleLoading = 0;
        break;
    }

    case REQ_PLUGINS_LIST: {
        /* {"plugins":[{"name","version","enabled"}]} — merge, isPlugin=1 */
        int pl = json_get(j, result, "plugins");
        if (json_type(j, pl) != JS_ARR) {
            app__copy(a->moduleError, sizeof(a->moduleError), "plugins.list: unexpected shape");
        } else {
            /* drop previous plugin rows, then append fresh ones */
            int w = 0;
            for (int i = 0; i < a->skillListCount; i++)
                if (!a->skillList[i].isPlugin) a->skillList[w++] = a->skillList[i];
            a->skillListCount = w;

            int n = json_len(j, pl);
            for (int i = 0; i < n && a->skillListCount < APP_MAX_SKILLS; i++) {
                int p = json_at(j, pl, i);
                const char *nm = json_gets(j, p, "name", NULL);
                if (!nm || !*nm) continue;
                SkillInfo *s = &a->skillList[a->skillListCount++];
                memset(s, 0, sizeof(*s));
                app__copy(s->name, sizeof(s->name), nm);
                app__copy(s->key, sizeof(s->key), json_gets(j, p, "key", ""));
                s->pending = a->pluginTogglePending &&
                             strcmp(s->key, a->pluginToggleKey) == 0;
                const char *ver = json_gets(j, p, "version", "");
                const char *dsc = json_gets(j, p, "description", "");
                if (dsc[0]) app__copy(s->desc, sizeof(s->desc), dsc);
                else {
                    _snprintf(s->desc, sizeof(s->desc), "plugin %s", ver);
                    s->desc[sizeof(s->desc) - 1] = '\0';
                }
                int en = json_get(j, p, "enabled");
                s->enabled = (en >= 0) ? json_bool(j, en, 1) : 1;
                /* plugins.manage rows report "status" instead */
                const char *st = json_gets(j, p, "status", NULL);
                if (st) s->enabled = (strcmp(st, "enabled") == 0);
                s->isPlugin = 1;
            }
        }
        a->moduleLoading = 0;
        break;
    }

    case REQ_CRON_LIST: {
        /* cronjob list JSON: {"success":true,"count":N,"jobs":[{...}]} */
        a->cronCount = 0;
        int jobs = json_get(j, result, "jobs");
        if (json_type(j, jobs) != JS_ARR) {
            int ok = json_get(j, result, "success");
            if (ok >= 0 && !json_bool(j, ok, 1))
                app__copy(a->moduleError, sizeof(a->moduleError),
                          json_gets(j, result, "error", "cron list failed"));
            else
                app__copy(a->moduleError, sizeof(a->moduleError), "cron.manage: unexpected shape");
        } else {
            int n = json_len(j, jobs);
            for (int i = 0; i < n && a->cronCount < APP_MAX_CRON; i++) {
                int job = json_at(j, jobs, i);
                CronJob *cj = &a->cronList[a->cronCount++];
                memset(cj, 0, sizeof(*cj));
                app__copy(cj->id, sizeof(cj->id), json_gets(j, job, "job_id", "?"));
                cj->pending = a->cronTogglePending &&
                              strcmp(cj->id, a->cronToggleId) == 0;
                app__copy(cj->schedule, sizeof(cj->schedule), json_gets(j, job, "schedule", "?"));
                const char *cmd = json_gets(j, job, "prompt_preview", NULL);
                if (!cmd || !*cmd) cmd = json_gets(j, job, "name", "");
                app__copy(cj->command, sizeof(cj->command), cmd);
                int en = json_get(j, job, "enabled");
                cj->enabled = (en >= 0) ? json_bool(j, en, 1) : 1;
            }
        }
        a->moduleLoading = 0;
        break;
    }

    case REQ_CONFIG_GET: {
        /* config.get key=provider → {"model","provider","providers"} */
        char *out = a->settingsAgentSummary;
        size_t cap = sizeof(a->settingsAgentSummary);
        out[0] = '\0';
        const char *m = json_gets(j, result, "model", NULL);
        const char *p = json_gets(j, result, "provider", NULL);
        _snprintf(out, cap, "model: %s\nprovider: %s\napproval: %s\neffort: %s\ncwd: %s",
                  m ? m : (a->model[0] ? a->model : "?"),
                  p ? p : (a->provider[0] ? a->provider : "?"),
                  a->approvalMode[0] ? a->approvalMode : "?",
                  a->effort[0] ? a->effort : "?",
                  a->cwd[0] ? a->cwd : "?");
        out[cap - 1] = '\0';
        a->moduleLoading = 0;
        break;
    }

    case REQ_YOLO_SET: {
        const char *v = json_gets(j, result, "value", NULL);
        const char *scope = json_gets(j, result, "scope", NULL);
        if (v && requestedTarget && strcmp(v, requestedTarget) == 0 &&
            scope && strcmp(scope, "session") == 0 &&
            (strcmp(v, "0") == 0 || strcmp(v, "1") == 0)) {
            a->fKeyStates.yoloMode = strcmp(v, "1") == 0;
            _snprintf(a->policyMessage, sizeof(a->policyMessage), "YOLO session policy is %s",
                      a->fKeyStates.yoloMode ? "ON" : "OFF");
        } else {
            app__copy(a->policyMessage, sizeof(a->policyMessage), "Invalid or mismatched YOLO response");
            app__request_active_info(a);
        }
        a->yoloPending = 0;
        break;
    }

    case REQ_APPROVAL_MODE_SET: {
        const char *v = json_gets(j, result, "value", NULL);
        if (v && requestedTarget && strcmp(v, requestedTarget) == 0 &&
            (strcmp(v, "manual") == 0 || strcmp(v, "smart") == 0 || strcmp(v, "off") == 0)) {
            app__copy(a->approvalMode, sizeof(a->approvalMode), v);
            a->fKeyStates.approvalsOn = strcmp(v, "off") != 0;
            _snprintf(a->policyMessage, sizeof(a->policyMessage), "GLOBAL approval mode: %s", v);
        } else app__copy(a->policyMessage, sizeof(a->policyMessage), "Invalid approval response");
        a->approvalModePending = 0;
        break;
    }

    case REQ_EFFORT_SET: {
        const char *v = json_gets(j, result, "value", NULL);
        const char *scope = json_gets(j, result, "scope", NULL);
        int sessionScoped = originSession && strcmp(originSession, "GLOBAL") != 0;
        int scopeOk = sessionScoped ? (!scope || strcmp(scope, "session") == 0) :
                                      (!scope || strcmp(scope, "global") == 0);
        /* Baseline supported values: none, low, medium, high; the live
         * effortLevels catalog may additionally authorize real gateway values. */
        if (v && requestedTarget && strcmp(v, requestedTarget) == 0 &&
            app__supported_effort(a, v) && scopeOk) {
            app__copy(a->effort, sizeof(a->effort), v);
            for (int i = 0; i < a->effortCount; i++)
                if (app__icmp(a->effortLevels[i], v) == 0) { a->effortSelected = i; break; }
            _snprintf(a->policyMessage, sizeof(a->policyMessage), "Reasoning effort: %s", v);
        } else {
            a->effortSelected = a->effortPrevious;
            app__copy(a->policyMessage, sizeof(a->policyMessage),
                      "Invalid or mismatched reasoning effort response");
            if (sessionScoped) app__request_active_info(a);
        }
        a->effortPending = 0;
        break;
    }

    case REQ_PLUGIN_TOGGLE: {
        int ok = json_get(j, result, "ok");
        int plugin = json_get(j, result, "plugin");
        if (ok >= 0 && json_bool(j, ok, 0) && json_type(j, plugin) == JS_OBJ) {
            const char *key = json_gets(j, plugin, "key", a->pluginToggleKey);
            const char *status = json_gets(j, plugin, "status", NULL);
            int enabledNode = json_get(j, plugin, "enabled");
            int enabled = status ? strcmp(status, "enabled") == 0 : json_bool(j, enabledNode, 0);
            for (int i = 0; i < a->skillListCount; i++)
                if (a->skillList[i].isPlugin && strcmp(a->skillList[i].key, key) == 0) {
                    a->skillList[i].enabled = enabled;
                    a->skillList[i].pending = 0;
                    break;
                }
            a->moduleError[0] = '\0';
            app_add_activity(a, enabled ? "PLUGIN_ENABLE" : "PLUGIN_DISABLE", key, 0);
            app_rpc_tracked(a, "skills.reload", "{}", REQ_SKILLS_RELOAD);
            /* Canonical plugins.list refresh is plugins.manage action=list. */
            app_rpc_tracked(a, "plugins.manage", "{\"action\":\"list\"}", REQ_PLUGINS_LIST);
        } else if (ok >= 0 && json_bool(j, ok, 0)) {
            app_rpc_tracked(a, "plugins.manage", "{\"action\":\"list\"}", REQ_PLUGINS_LIST);
        } else {
            app__copy(a->moduleError, sizeof(a->moduleError),
                      json_gets(j, result, "error", "plugin toggle failed"));
        }
        if (a->pluginToggleTarget >= 0 && a->pluginToggleTarget < a->skillListCount)
            a->skillList[a->pluginToggleTarget].pending = 0;
        a->pluginTogglePending = 0;
        a->pluginToggleTarget = -1;
        break;
    }

    case REQ_CRON_TOGGLE: {
        int ok = json_get(j, result, "success");
        int job = json_get(j, result, "job");
        if (ok >= 0 && json_bool(j, ok, 0) && json_type(j, job) == JS_OBJ) {
            const char *id = json_gets(j, job, "job_id", a->cronToggleId);
            int enabledNode = json_get(j, job, "enabled");
            if (enabledNode >= 0) {
                int enabled = json_bool(j, enabledNode, 0);
                for (int i = 0; i < a->cronCount; i++)
                    if (strcmp(a->cronList[i].id, id) == 0) {
                        a->cronList[i].enabled = enabled;
                        a->cronList[i].pending = 0;
                        break;
                    }
                a->moduleError[0] = '\0';
                app_add_activity(a, enabled ? "CRON_RESUME" : "CRON_PAUSE", id, 0);
            } else app__copy(a->moduleError, sizeof(a->moduleError), "cron response missing job.enabled");
        } else
            app__copy(a->moduleError, sizeof(a->moduleError),
                      json_gets(j, result, "error", "cron toggle failed"));
        if (a->cronToggleTarget >= 0 && a->cronToggleTarget < a->cronCount)
            a->cronList[a->cronToggleTarget].pending = 0;
        a->cronTogglePending = 0;
        a->cronToggleTarget = -1;
        break;
    }

    case REQ_SKILLS_RELOAD:
        app_add_activity(a, "SKILLS_RELOAD", "Skill set reloaded", 0);
        break;

    default:
        break;
    }
}

static void app__on_response(App *a, Json *j, int root) {
    int result = json_get(j, root, "result");
    int error  = json_get(j, root, "error");

    /* Route tracked module responses via the rid ring before the generic
     * shape-sniffing below (a module frame must not fall through to it). */
    {
        double idn = json_getn(j, root, "id", -1);
        if (idn >= 0) {
            int slot = ((int)idn) % APP_RID_RING;
            int kind = a->ridMethod[slot];
            if (kind != REQ_NONE && a->ridId[slot] == (int)idn) {
                char originSession[96], requestedTarget[32];
                app__copy(originSession, sizeof(originSession), a->ridSession[slot]);
                app__copy(requestedTarget, sizeof(requestedTarget), a->ridTarget[slot]);
                a->ridMethod[slot] = REQ_NONE;
                a->ridId[slot] = -1;
                a->ridSession[slot][0] = '\0';
                a->ridTarget[slot][0] = '\0';
                app__on_module_response(a, j, result, error, kind,
                                        originSession, requestedTarget);
                return;
            }
        }
    }

    if (error >= 0) {
        const char *msg = json_gets(j, error, "message", "request failed");
        Block *b = app_push_block(a, BLK_SYSTEM);
        if (b) { str_set(&b->text, msg); b->done = 1; b->failed = 1; }
        return;
    }
    if (result < 0) return;

    const char *status = json_gets(j, result, "status", NULL);
    if (status && strcmp(status, "interrupted") == 0) {
        a->streaming = 0;
        a->thinking[0] = '\0';
        for (int i = 0; i < a->blockCount; i++) {
            if (!a->blocks[i].done && a->blocks[i].kind == BLK_TOOL)
                app__copy(a->blocks[i].meta, sizeof(a->blocks[i].meta), "stopped");
            a->blocks[i].done = 1;
        }
        app_system(a, "Turn interrupted.");
        return;
    }

    const char *sid = json_gets(j, result, "session_id", NULL);
    if (sid) {
        app__copy(a->sessionId, sizeof(a->sessionId), sid);
        const char *stored = json_gets(j, result, "stored_session_id", NULL);
        if (stored) app__copy(a->storedId, sizeof(a->storedId), stored);
        app__apply_info(a, j, json_get(j, result, "info"));

        int msgs = json_get(j, result, "messages");
        app_clear_transcript(a);
        if (json_len(j, msgs) > 0) {
            app__load_history(a, j, msgs);
        } else {
            app_system(a, "Ready. Type below and press Enter to send.");
        }
        return;
    }

    int sessions = json_get(j, result, "sessions");
    if (json_type(j, sessions) == JS_ARR) {
        a->sessionCount = 0;
        int n = json_len(j, sessions);
        for (int i = 0; i < n && a->sessionCount < APP_MAX_SESSIONS; i++) {
            int s = json_at(j, sessions, i);
            const char *id = json_gets(j, s, "session_id", NULL);
            if (!id) id = json_gets(j, s, "id", NULL);
            if (!id) continue;
            const char *t = json_gets(j, s, "title", NULL);
            if (!t || !*t) t = json_gets(j, s, "preview", "(untitled)");
            SessionRow *row = &a->sessions[a->sessionCount++];
            app__copy(row->id, sizeof(row->id), id);
            app__copy(row->title, sizeof(row->title), t);
            row->live = (strcmp(id, a->storedId) == 0);
            row->blockedInput = a->interactivePending &&
                                strcmp(id, a->interactiveSessionId) == 0;
        }
        return;
    }

    int cfg = json_get(j, result, "provider_configured");
    if (cfg >= 0 && !json_bool(j, cfg, 1))
        app_system(a, "No model provider is configured. Run `hermes` in a terminal to sign in.");
}

static void app_reconnect(App *a) {
    gw_stop(&a->gw);
    a->connected = 0;
    a->streaming = 0;
    a->approvalPending = 0;
    if (a->interactivePending) app_interactive_clear(a);
    a->sessionId[0] = a->storedId[0] = '\0';
    a->sessionCount = 0;
    app_clear_transcript(a);

    if (gw_start(&a->gw)) {
        a->failed = 0;
        app__copy(a->status, sizeof(a->status), "reconnecting...");
        app_system(a, "Reconnecting to the Hermes gateway...");
    } else {
        a->failed = 1;
        app__copy(a->status, sizeof(a->status), a->gw.lastError);
    }
}

static void app__trace(App *a, const char *line) {
    static FILE *f = NULL;
    static int   tried = 0;
    if (!tried) {
        tried = 1;
        if (getenv("HERMES_TRACE")) {
            char path[MAX_PATH];
            DWORD n = GetTempPathA(MAX_PATH, path);
            if (n == 0 || n >= MAX_PATH) strcpy(path, ".\\");
            strncat(path, "hermes-console-frames.log", MAX_PATH - strlen(path) - 1);
            f = fopen(path, "w");
        }
    }
    if (f) { fputs(line, f); fputc('\n', f); fflush(f); }
    (void)a;
}

static int app_pump(App *a) {
    app_update_clock(a);
    app_expire_modern_state(a);
    int dirty = 0;
    char *line;
    while ((line = gw_poll(&a->gw)) != NULL) {
        app__trace(a, line);
        a->lastFrameAt = a->frame;
        Json j;
        int root = json_parse(&j, line, (int)strlen(line));
        if (root >= 0) {
            const char *method = json_gets(&j, root, "method", "");
            if (strcmp(method, "event") == 0) {
                int params = json_get(&j, root, "params");
                if (params >= 0) app__on_event(a, &j, params);
            } else {
                app__on_response(a, &j, root);
            }
            dirty = 1;
        }
        json_free(&j);
        free(line);
    }

    if (a->connected && !gw_alive(&a->gw)) {
        a->connected = 0;
        a->failed = 1;
        app__copy(a->status, sizeof(a->status), "LINK LOST — the gateway exited.");
        a->streaming = 0;
        if (a->autoRevives > 0) {
            a->autoRevives--;
            app_reconnect(a);
        }
        dirty = 1;
    }
    return dirty;
}

#endif /* HERMES_APP_H */
