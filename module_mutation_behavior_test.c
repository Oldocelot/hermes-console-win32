#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/app.h"

static int parse_frame(Json *j, const char *text) {
    return json_parse(j, text, (int)strlen(text));
}

static void apply_response(App *a, const char *text) {
    Json j;
    int root = parse_frame(&j, text);
    assert(root >= 0);
    app__on_response(a, &j, root);
    json_free(&j);
}

static void install_capture_pipe(App *a, HANDLE *read_end) {
    HANDLE write_end = NULL;
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    assert(CreatePipe(read_end, &write_end, &sa, 0));
    InitializeCriticalSection(&a->gw.writeLock);
    a->gw.hStdinW = write_end;
}

static int read_available(HANDLE read_end, char *dst, int cap) {
    DWORD available = 0, got = 0;
    assert(PeekNamedPipe(read_end, NULL, 0, NULL, &available, NULL));
    assert((int)available < cap);
    if (available) assert(ReadFile(read_end, dst, available, &got, NULL));
    dst[got] = '\0';
    return (int)got;
}

static void close_capture_pipe(App *a, HANDLE read_end) {
    CloseHandle(a->gw.hStdinW);
    CloseHandle(read_end);
    DeleteCriticalSection(&a->gw.writeLock);
}

static void test_plugin_and_cron_are_response_driven_when_replies_reverse(void) {
    App a;
    HANDLE read_end;
    char sent[4096];
    memset(&a, 0, sizeof(a));
    a.nextRid = 10;
    a.skillListCount = 1;
    strcpy(a.skillList[0].name, "Pretty Name");
    strcpy(a.skillList[0].key, "image_gen/fal");
    a.skillList[0].isPlugin = 1;
    a.skillList[0].enabled = 1;
    a.cronCount = 1;
    strcpy(a.cronList[0].id, "nightly-id");
    a.cronList[0].enabled = 1;
    install_capture_pipe(&a, &read_end);

    app_skill_toggle(&a, 0);
    app_cron_toggle(&a, 0);
    read_available(read_end, sent, sizeof(sent));
    assert(strstr(sent, "\"method\":\"plugins.manage\"") != NULL);
    assert(strstr(sent, "\"key\":\"image_gen/fal\"") != NULL);
    assert(strstr(sent, "\"enable\":false") != NULL);
    assert(strstr(sent, "\"action\":\"pause\"") != NULL);
    assert(a.skillList[0].enabled == 1);
    assert(a.cronList[0].enabled == 1);
    assert(a.pluginTogglePending == 1 && a.pluginToggleTarget == 0);
    assert(a.cronTogglePending == 1 && a.cronToggleTarget == 0);

    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":11,\"result\":{\"success\":true,\"job\":{\"job_id\":\"nightly-id\",\"enabled\":false}}}");
    assert(a.cronTogglePending == 0);
    assert(a.cronList[0].enabled == 0);
    assert(a.pluginTogglePending == 1);
    assert(a.skillList[0].enabled == 1);

    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":10,\"error\":{\"code\":5026,\"message\":\"plugin failed\"}}");
    assert(a.pluginTogglePending == 0);
    assert(a.skillList[0].enabled == 1);
    assert(strstr(a.moduleError, "plugin failed") != NULL);

    close_capture_pipe(&a, read_end);
}

static void test_domain_failures_preserve_confirmed_values(void) {
    App a;
    HANDLE read_end;
    memset(&a, 0, sizeof(a));
    a.nextRid = 20;
    a.cronCount = 1;
    strcpy(a.cronList[0].id, "job-a");
    a.cronList[0].enabled = 0;
    install_capture_pipe(&a, &read_end);
    app_cron_toggle(&a, 0);
    assert(a.cronList[0].enabled == 0);
    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":20,\"result\":{\"success\":false,\"error\":\"not allowed\"}}");
    assert(a.cronTogglePending == 0);
    assert(a.cronList[0].enabled == 0);
    assert(strstr(a.moduleError, "not allowed") != NULL);
    close_capture_pipe(&a, read_end);
}

int main(void) {
    test_plugin_and_cron_are_response_driven_when_replies_reverse();
    test_domain_failures_preserve_confirmed_values();
    puts("module mutation behavior tests passed");
    return 0;
}
