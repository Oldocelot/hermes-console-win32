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

static void read_request(HANDLE read_end, char *sent, DWORD cap) {
    DWORD got = 0;
    assert(ReadFile(read_end, sent, cap - 1, &got, NULL));
    sent[got] = '\0';
}

static void apply_response(App *a, const char *text) {
    Json j;
    int root = parse_frame(&j, text);
    assert(root >= 0);
    app__on_response(a, &j, root);
    json_free(&j);
}

static void test_yolo_is_session_scoped_pending_then_response_committed(void) {
    App a;
    HANDLE read_end;
    char sent[1024];
    memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "live-session");
    a.nextRid = 10;
    install_capture_pipe(&a, &read_end);

    app_fkey_press(&a, 2);
    read_request(read_end, sent, sizeof(sent));
    assert(strstr(sent, "\"method\":\"config.set\"") != NULL);
    assert(strstr(sent, "\"key\":\"yolo\"") != NULL);
    assert(strstr(sent, "\"value\":\"1\"") != NULL);
    assert(strstr(sent, "\"session_id\":\"live-session\"") != NULL);
    assert(a.yoloPending == 1);
    assert(a.yoloTarget == 1);
    assert(a.fKeyStates.yoloMode == 0);

    app_fkey_press(&a, 2); /* duplicate click is blocked */
    assert(a.nextRid == 11);

    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":10,\"result\":{\"value\":\"1\",\"scope\":\"session\"}}");
    assert(a.yoloPending == 0);
    assert(a.fKeyStates.yoloMode == 1);
    assert(strstr(a.policyMessage, "YOLO") != NULL);
    close_capture_pipe(&a, read_end);
}

static void test_approval_global_cycle_and_error_preserves_previous(void) {
    App a;
    HANDLE read_end;
    char sent[1024];
    memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "live-session");
    strcpy(a.approvalMode, "manual");
    a.fKeyStates.approvalsOn = 1;
    a.nextRid = 20;
    install_capture_pipe(&a, &read_end);

    app_fkey_press(&a, 3);
    read_request(read_end, sent, sizeof(sent));
    assert(strstr(sent, "\"key\":\"approval_mode\"") != NULL);
    assert(strstr(sent, "\"value\":\"smart\"") != NULL);
    assert(strstr(sent, "\"scope\":\"global\"") != NULL);
    assert(strstr(sent, "session_id") == NULL);
    assert(a.approvalModePending == 1);
    assert(strcmp(a.approvalMode, "manual") == 0);

    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":20,\"error\":{\"message\":\"policy denied\"}}");
    assert(a.approvalModePending == 0);
    assert(strcmp(a.approvalMode, "manual") == 0);
    assert(strstr(a.policyMessage, "policy denied") != NULL);
    close_capture_pipe(&a, read_end);
}

static void test_switch_before_policy_response_does_not_paint_new_session(void) {
    App a;
    HANDLE read_end;
    char sent[1024];
    memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "session-A");
    a.nextRid = 40;
    install_capture_pipe(&a, &read_end);

    app_fkey_press(&a, 2);
    read_request(read_end, sent, sizeof(sent));
    strcpy(a.sessionId, "session-B");
    a.fKeyStates.yoloMode = 0;

    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":40,\"result\":{\"value\":\"1\",\"scope\":\"session\"}}");
    assert(a.yoloPending == 0);
    assert(a.fKeyStates.yoloMode == 0);
    assert(strstr(a.policyMessage, "session") != NULL);
    read_request(read_end, sent, sizeof(sent));
    assert(strstr(sent, "\"method\":\"session.status\"") != NULL);
    assert(strstr(sent, "\"session_id\":\"session-B\"") != NULL);
    close_capture_pipe(&a, read_end);
}

static void test_info_before_response_invalidates_pending_effort(void) {
    App a;
    HANDLE read_end;
    char sent[1024];
    Json j;
    memset(&a, 0, sizeof(a));
    app__effort_defaults(&a);
    strcpy(a.sessionId, "live-session");
    strcpy(a.effort, "low");
    a.effortSelected = 1;
    a.nextRid = 50;
    install_capture_pipe(&a, &read_end);

    app_agent_set_effort(&a, 3);
    read_request(read_end, sent, sizeof(sent));
    int root = parse_frame(&j, "{\"reasoning_effort\":\"medium\",\"yolo\":\"0\"}");
    assert(root >= 0);
    app__apply_info(&a, &j, root);
    json_free(&j);
    assert(a.effortPending == 0);
    assert(strcmp(a.effort, "medium") == 0);

    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":50,\"result\":{\"value\":\"high\",\"scope\":\"session\"}}");
    assert(strcmp(a.effort, "medium") == 0);
    close_capture_pipe(&a, read_end);
}

static void test_effort_malformed_or_mismatched_response_preserves_confirmed(void) {
    App a;
    HANDLE read_end;
    char sent[1024];
    memset(&a, 0, sizeof(a));
    app__effort_defaults(&a);
    strcpy(a.sessionId, "live-session");
    strcpy(a.effort, "low");
    a.effortSelected = 1;
    a.nextRid = 60;
    install_capture_pipe(&a, &read_end);

    app_agent_set_effort(&a, 3);
    read_request(read_end, sent, sizeof(sent));
    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":60,\"result\":{\"value\":\"medium\",\"scope\":\"session\"}}");
    assert(a.effortPending == 0);
    assert(strcmp(a.effort, "low") == 0);
    assert(a.effortSelected == 1);
    assert(a.policyMessage[0] != '\0');

    a.nextRid = 61;
    app_agent_set_effort(&a, 3);
    read_request(read_end, sent, sizeof(sent));
    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":61,\"result\":{\"value\":\"turbo\",\"scope\":\"session\"}}");
    assert(a.effortPending == 0);
    assert(strcmp(a.effort, "low") == 0);
    assert(a.effortSelected == 1);
    assert(strstr(a.policyMessage, "Invalid") != NULL);
    close_capture_pipe(&a, read_end);
}

static void test_effort_response_and_session_info_are_authoritative(void) {
    App a;
    HANDLE read_end;
    char sent[1024];
    Json j;
    memset(&a, 0, sizeof(a));
    app__effort_defaults(&a);
    strcpy(a.sessionId, "live-session");
    strcpy(a.effort, "low");
    a.effortSelected = 1;
    a.nextRid = 30;
    install_capture_pipe(&a, &read_end);

    app_agent_set_effort(&a, 3);
    read_request(read_end, sent, sizeof(sent));
    assert(strstr(sent, "\"key\":\"reasoning\"") != NULL);
    assert(strstr(sent, "\"session_id\":\"live-session\"") != NULL);
    assert(a.effortPending == 1);
    assert(strcmp(a.effort, "low") == 0);
    assert(a.effortSelected == 1);

    apply_response(&a, "{\"jsonrpc\":\"2.0\",\"id\":30,\"result\":{\"value\":\"high\",\"scope\":\"session\"}}");
    assert(a.effortPending == 0);
    assert(strcmp(a.effort, "high") == 0);

    int root = parse_frame(&j, "{\"yolo\":\"0\",\"approval_mode\":\"off\",\"reasoning_effort\":\"medium\"}");
    assert(root >= 0);
    app__apply_info(&a, &j, root);
    json_free(&j);
    assert(a.fKeyStates.yoloMode == 0);
    assert(strcmp(a.approvalMode, "off") == 0);
    assert(a.fKeyStates.approvalsOn == 0);
    assert(strcmp(a.effort, "medium") == 0);
    close_capture_pipe(&a, read_end);
}

int main(void) {
    test_yolo_is_session_scoped_pending_then_response_committed();
    test_approval_global_cycle_and_error_preserves_previous();
    test_switch_before_policy_response_does_not_paint_new_session();
    test_info_before_response_invalidates_pending_effort();
    test_effort_malformed_or_mismatched_response_preserves_confirmed();
    test_effort_response_and_session_info_are_authoritative();
    puts("policy behavior tests passed");
    return 0;
}
