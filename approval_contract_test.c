#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/app.h"

static int parse_frame(Json *j, const char *text) {
    return json_parse(j, text, (int)strlen(text));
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

static void close_capture_pipe(App *a, HANDLE read_end) {
    CloseHandle(a->gw.hStdinW);
    CloseHandle(read_end);
    DeleteCriticalSection(&a->gw.writeLock);
}

static void test_approval_response_uses_origin_session_and_matching_task_id(void) {
    App a;
    Json j;
    HANDLE read_end;
    char sent[1024];
    DWORD got = 0;
    const char *event =
        "{\"type\":\"approval.request\",\"session_id\":\"origin-session\","
        "\"payload\":{\"tool\":\"terminal\",\"command\":\"dir\","
        "\"choices\":[\"once\",\"deny\"]}}";

    memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "focused-session");
    a.nextRid = 1;
    install_capture_pipe(&a, &read_end);

    int root = parse_frame(&j, event);
    assert(root >= 0);
    app__on_event(&a, &j, root);
    json_free(&j);

    assert(a.approvalPending == 1);
    assert(strcmp(a.approvalSessionId, "origin-session") == 0);
    assert(a.taskChecklistCount == 1);
    assert(strcmp(a.taskChecklist[0].id, "approval_request") == 0);

    app_answer_approval(&a, 0);
    assert(ReadFile(read_end, sent, sizeof(sent) - 1, &got, NULL));
    sent[got] = '\0';
    assert(strstr(sent, "\"method\":\"approval.respond\"") != NULL);
    assert(strstr(sent, "\"session_id\":\"origin-session\"") != NULL);
    assert(strstr(sent, "focused-session") == NULL);
    assert(a.approvalPending == 0);
    assert(a.approvalSessionId[0] == '\0');
    assert(a.taskChecklist[0].completed == 1);

    close_capture_pipe(&a, read_end);
}

static void test_approval_without_origin_session_falls_back_to_focused_session(void) {
    App a;
    Json j;
    const char *event =
        "{\"type\":\"approval.request\",\"payload\":{\"tool\":\"terminal\"}}";

    memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "focused-session");
    int root = parse_frame(&j, event);
    assert(root >= 0);
    app__on_event(&a, &j, root);
    json_free(&j);

    assert(strcmp(a.approvalSessionId, "focused-session") == 0);
}

static void test_untracked_rpc_error_preserves_active_turn(void) {
    App a;
    Json j;
    const char *response =
        "{\"jsonrpc\":\"2.0\",\"id\":999,"
        "\"error\":{\"code\":-32601,\"message\":\"unknown auxiliary method\"}}";

    memset(&a, 0, sizeof(a));
    a.streaming = 1;
    int root = parse_frame(&j, response);
    assert(root >= 0);
    app__on_response(&a, &j, root);
    json_free(&j);

    assert(a.streaming == 1);
    assert(a.blockCount == 1);
    assert(a.blocks[0].kind == BLK_SYSTEM);
    assert(a.blocks[0].failed == 1);
    assert(strcmp(str_c(&a.blocks[0].text), "unknown auxiliary method") == 0);
    str_free(&a.blocks[0].text);
    free(a.blocks);
}

int main(void) {
    test_approval_response_uses_origin_session_and_matching_task_id();
    test_approval_without_origin_session_falls_back_to_focused_session();
    test_untracked_rpc_error_preserves_active_turn();
    puts("approval contract tests passed");
    return 0;
}
