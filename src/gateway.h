/* gateway.h — child-process transport to the local Hermes agent.
 *
 * Hermes ships a JSON-RPC gateway (`python -m tui_gateway.entry`) that speaks
 * newline-delimited JSON over stdio. That is the same dispatcher the official
 * TUI and desktop clients use, so everything they can do is reachable here.
 *
 * We spawn it as a child process, pump stdout on a dedicated reader thread, and
 * hand complete lines to the UI thread through a small locked queue. The UI
 * thread never blocks on the pipe. */
#ifndef HERMES_GATEWAY_H
#define HERMES_GATEWAY_H

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GW_QUEUE_CAP 4096

typedef struct {
    HANDLE hProc;
    HANDLE hStdinW;         /* we write requests here      */
    HANDLE hStdoutR;        /* reader thread drains this   */
    HANDLE hReader;
    volatile LONG running;

    CRITICAL_SECTION lock;
    char *queue[GW_QUEUE_CAP];
    int qHead, qTail;

    CRITICAL_SECTION writeLock;

    char exePath[MAX_PATH];
    char baseDir[MAX_PATH];
    char logPath[MAX_PATH];
    char lastError[512];
} Gateway;

/* ------------------------------------------------------------- discovery */

/* Locates the Hermes install. Honours HERMES_AGENT_DIR, else falls back to the
 * standard per-user install under %LOCALAPPDATA%. Returns 1 on success. */
static int gw_locate(Gateway *g) {
    char base[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("HERMES_AGENT_DIR", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        char local[MAX_PATH];
        n = GetEnvironmentVariableA("LOCALAPPDATA", local, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) {
            strcpy(g->lastError, "LOCALAPPDATA is not set; cannot locate Hermes.");
            return 0;
        }
        _snprintf(base, MAX_PATH, "%s\\hermes\\hermes-agent", local);
        base[MAX_PATH - 1] = '\0';
    }

    char py[MAX_PATH];
    _snprintf(py, MAX_PATH, "%s\\venv\\Scripts\\python.exe", base);
    py[MAX_PATH - 1] = '\0';

    if (GetFileAttributesA(py) == INVALID_FILE_ATTRIBUTES) {
        _snprintf(g->lastError, sizeof(g->lastError),
                  "Hermes python not found at:\n%s\n\n"
                  "Set HERMES_AGENT_DIR to your hermes-agent folder.", py);
        g->lastError[sizeof(g->lastError) - 1] = '\0';
        return 0;
    }

    strcpy(g->baseDir, base);
    strcpy(g->exePath, py);
    return 1;
}

/* ----------------------------------------------------------------- queue */

static void gw__push(Gateway *g, const char *line, int len) {
    char *copy = (char *)malloc((size_t)len + 1);
    if (!copy) return;
    memcpy(copy, line, (size_t)len);
    copy[len] = '\0';

    EnterCriticalSection(&g->lock);
    int next = (g->qTail + 1) % GW_QUEUE_CAP;
    if (next == g->qHead) {
        /* Queue full: drop the oldest frame rather than stall the reader. In
         * practice this only trips if the UI thread is wedged. */
        free(g->queue[g->qHead]);
        g->qHead = (g->qHead + 1) % GW_QUEUE_CAP;
    }
    g->queue[g->qTail] = copy;
    g->qTail = next;
    LeaveCriticalSection(&g->lock);
}

/* Pops one frame, or returns NULL. Caller owns the returned string. */
static char *gw_poll(Gateway *g) {
    char *out = NULL;
    EnterCriticalSection(&g->lock);
    if (g->qHead != g->qTail) {
        out = g->queue[g->qHead];
        g->qHead = (g->qHead + 1) % GW_QUEUE_CAP;
    }
    LeaveCriticalSection(&g->lock);
    return out;
}

/* ---------------------------------------------------------------- reader */

static DWORD WINAPI gw__readerThread(LPVOID param) {
    Gateway *g = (Gateway *)param;

    size_t cap = 1 << 16, len = 0;
    char *acc = (char *)malloc(cap);
    if (!acc) return 0;

    char chunk[8192];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(g->hStdoutR, chunk, sizeof(chunk), &got, NULL) || got == 0)
            break;

        if (len + got + 1 > cap) {
            while (len + got + 1 > cap) cap *= 2;
            char *grown = (char *)realloc(acc, cap);
            if (!grown) break;
            acc = grown;
        }
        memcpy(acc + len, chunk, got);
        len += got;

        /* Emit every complete line; keep the trailing partial one. */
        size_t start = 0;
        for (size_t i = 0; i < len; i++) {
            if (acc[i] != '\n') continue;
            size_t lineLen = i - start;
            if (lineLen > 0 && acc[i - 1] == '\r') lineLen--;
            if (lineLen > 0) gw__push(g, acc + start, (int)lineLen);
            start = i + 1;
        }
        if (start > 0) {
            memmove(acc, acc + start, len - start);
            len -= start;
        }
    }

    free(acc);
    InterlockedExchange(&g->running, 0);
    return 0;
}

/* ----------------------------------------------------------------- start */

static int gw_start(Gateway *g) {
    memset(g, 0, sizeof(*g));
    InitializeCriticalSection(&g->lock);
    InitializeCriticalSection(&g->writeLock);

    if (!gw_locate(g)) return 0;

    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;

    HANDLE inR = NULL, inW = NULL, outR = NULL, outW = NULL;
    if (!CreatePipe(&inR, &inW, &sa, 0) || !CreatePipe(&outR, &outW, &sa, 0)) {
        strcpy(g->lastError, "CreatePipe failed.");
        return 0;
    }
    /* Our own ends must not leak into the child. */
    SetHandleInformation(inW,  HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);

    char cmd[MAX_PATH + 64];
    _snprintf(cmd, sizeof(cmd), "\"%s\" -u -m tui_gateway.entry", g->exePath);
    cmd[sizeof(cmd) - 1] = '\0';

    /* This is a GUI process, so it has no console and STD_ERROR_HANDLE is
     * invalid. Handing that to the child made Python die the first time the
     * gateway logged a warning to stderr, which looked like a random mid-
     * session "link lost". Give it a real file instead — it doubles as the
     * diagnostic log when something goes wrong. */
    char logPath[MAX_PATH];
    DWORD tn = GetTempPathA(MAX_PATH, logPath);
    if (tn == 0 || tn >= MAX_PATH) strcpy(logPath, ".\\");
    strncat(logPath, "hermes-console-gateway.log", MAX_PATH - strlen(logPath) - 1);

    HANDLE hLog = CreateFileA(logPath, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hLog == INVALID_HANDLE_VALUE) hLog = NULL;
    strncpy(g->logPath, logPath, sizeof(g->logPath) - 1);
    g->logPath[sizeof(g->logPath) - 1] = '\0';

    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput  = inR;
    si.hStdOutput = outW;
    si.hStdError  = hLog;

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));

    /* The gateway must see UTF-8 and unbuffered IO, or frames stall in the
     * pipe buffer and the handshake never lands. */
    SetEnvironmentVariableA("PYTHONUNBUFFERED", "1");
    SetEnvironmentVariableA("PYTHONIOENCODING", "utf-8");

    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, NULL, g->baseDir, &si, &pi);

    CloseHandle(inR);
    CloseHandle(outW);
    if (hLog) CloseHandle(hLog);

    if (!ok) {
        CloseHandle(inW);
        CloseHandle(outR);
        _snprintf(g->lastError, sizeof(g->lastError),
                  "Could not launch the Hermes gateway (error %lu).\n%s",
                  (unsigned long)GetLastError(), cmd);
        g->lastError[sizeof(g->lastError) - 1] = '\0';
        return 0;
    }

    CloseHandle(pi.hThread);
    g->hProc    = pi.hProcess;
    g->hStdinW  = inW;
    g->hStdoutR = outR;
    g->running  = 1;
    g->hReader  = CreateThread(NULL, 0, gw__readerThread, g, 0, NULL);
    return 1;
}

static void gw_stop(Gateway *g) {
    if (g->hStdinW)  { CloseHandle(g->hStdinW);  g->hStdinW = NULL; }
    if (g->hProc) {
        /* The gateway exits on stdin EOF; only force it if it lingers. */
        if (WaitForSingleObject(g->hProc, 1500) != WAIT_OBJECT_0)
            TerminateProcess(g->hProc, 0);
        CloseHandle(g->hProc);
        g->hProc = NULL;
    }
    if (g->hStdoutR) { CloseHandle(g->hStdoutR); g->hStdoutR = NULL; }
    if (g->hReader)  { WaitForSingleObject(g->hReader, 1000);
                       CloseHandle(g->hReader); g->hReader = NULL; }
}

/* Writes one JSON-RPC frame. Returns 1 on success. */
static int gw_send(Gateway *g, const char *json) {
    if (!g->hStdinW) return 0;
    size_t len = strlen(json);

    /* Frame and newline go out as one write so a concurrent sender can never
     * interleave between them. Anonymous pipes deliver on WriteFile, so no
     * flush is needed — and FlushFileBuffers on a pipe's write end blocks
     * until the peer drains it, which is a deadlock waiting to happen. */
    char stackBuf[4096];
    char *frame = (len + 2 <= sizeof(stackBuf)) ? stackBuf : (char *)malloc(len + 2);
    if (!frame) return 0;
    memcpy(frame, json, len);
    frame[len] = '\n';

    EnterCriticalSection(&g->writeLock);
    DWORD wrote = 0;
    int ok = WriteFile(g->hStdinW, frame, (DWORD)(len + 1), &wrote, NULL) ? 1 : 0;
    LeaveCriticalSection(&g->writeLock);

    if (frame != stackBuf) free(frame);
    return ok;
}

static int gw_alive(Gateway *g) {
    if (!g->hProc) return 0;
    return WaitForSingleObject(g->hProc, 0) == WAIT_TIMEOUT;
}

#endif /* HERMES_GATEWAY_H */
