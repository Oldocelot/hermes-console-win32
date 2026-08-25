#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "src/app.h"

static void event(App *a, const char *line) {
    Json j; int root = json_parse(&j, line, (int)strlen(line));
    assert(root >= 0);
    int params = json_get(&j, root, "params");
    assert(params >= 0);
    app__on_event(a, &j, params);
    json_free(&j);
}

static void init_capture(App *a, HANDLE *readh) {
    HANDLE writeh;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    assert(CreatePipe(readh, &writeh, &sa, 0));
    InitializeCriticalSection(&a->gw.writeLock);
    a->gw.hStdinW = writeh;
    a->nextRid = 41;
}

static void finish_capture(App *a, HANDLE readh, char *out, DWORD cap) {
    DWORD n = 0;
    CloseHandle(a->gw.hStdinW);
    assert(ReadFile(readh, out, cap - 1, &n, NULL));
    out[n] = '\0';
    CloseHandle(readh);
    DeleteCriticalSection(&a->gw.writeLock);
}

static int all_zero(const char *p, size_t n) {
    while (n--) if (*p++) return 0;
    return 1;
}

static void test_clarification_keeps_origin_and_supports_choice_and_free_text(void) {
    App a; HANDLE readh; char sent[2048]; memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "focused-A");
    event(&a, "{\"params\":{\"type\":\"clarify.request\",\"session_id\":\"origin-B\",\"payload\":{\"request_id\":\"req-7\",\"question\":\"Pick one\",\"choices\":[\"red\",\"green\",\"blue\",\"amber\",\"ignored\"]}}}");
    assert(a.interactivePending && a.interactiveKind == INTERACTIVE_CLARIFY);
    assert(strcmp(a.interactiveRequestId, "req-7") == 0);
    assert(strcmp(a.interactiveSessionId, "origin-B") == 0);
    assert(a.interactiveChoiceCount == 4);
    strcpy(a.sessionId, "focused-C");
    app_interactive_set_text(&a, "free form");
    init_capture(&a, &readh);
    app_interactive_respond(&a, NULL);
    finish_capture(&a, readh, sent, sizeof(sent));
    assert(strstr(sent, "\"method\":\"clarify.respond\"") != NULL);
    assert(strstr(sent, "\"request_id\":\"req-7\"") != NULL);
    assert(strstr(sent, "\"answer\":\"free form\"") != NULL);
    assert(strstr(sent, "origin-B") == NULL); /* response contract is request-keyed */
    assert(!a.interactivePending);
}

static void test_sudo_response_is_masked_state_and_scrubbed_without_logging(void) {
    App a; HANDLE readh; char sent[2048]; memset(&a, 0, sizeof(a));
    event(&a, "{\"params\":{\"type\":\"sudo.request\",\"session_id\":\"sudo-origin\",\"payload\":{\"request_id\":\"sudo-1\"}}}");
    assert(a.interactiveKind == INTERACTIVE_SUDO);
    app_interactive_set_text(&a, "p@ssword-RAW");
    assert(a.blockCount == 0 && a.agentActivityCount == 0);
    init_capture(&a, &readh);
    app_interactive_respond(&a, NULL);
    finish_capture(&a, readh, sent, sizeof(sent));
    assert(strstr(sent, "\"method\":\"sudo.respond\"") != NULL);
    assert(strstr(sent, "\"password\":\"p@ssword-RAW\"") != NULL);
    assert(all_zero(a.interactiveInput, sizeof(a.interactiveInput)));
    assert(a.blockCount == 0 && a.agentActivityCount == 0);
}

static void test_secret_cancel_sends_empty_value_and_scrubs(void) {
    App a; HANDLE readh; char sent[2048]; memset(&a, 0, sizeof(a));
    event(&a, "{\"params\":{\"type\":\"secret.request\",\"session_id\":\"secret-origin\",\"payload\":{\"request_id\":\"secret-2\",\"prompt\":\"API token\"}}}");
    app_interactive_set_text(&a, "do-not-leak");
    init_capture(&a, &readh);
    app_interactive_cancel(&a);
    finish_capture(&a, readh, sent, sizeof(sent));
    assert(strstr(sent, "\"method\":\"secret.respond\"") != NULL);
    assert(strstr(sent, "\"value\":\"\"") != NULL);
    assert(strstr(sent, "do-not-leak") == NULL);
    assert(all_zero(a.interactiveInput, sizeof(a.interactiveInput)));
}

static void test_matching_expiry_scrubs_but_stale_expiry_does_not_clear_new_request(void) {
    App a; memset(&a, 0, sizeof(a));
    event(&a, "{\"params\":{\"type\":\"secret.request\",\"session_id\":\"s\",\"payload\":{\"request_id\":\"new\"}}}");
    app_interactive_set_text(&a, "volatile");
    event(&a, "{\"params\":{\"type\":\"secret.expire\",\"session_id\":\"s\",\"payload\":{\"request_id\":\"old\"}}}");
    assert(a.interactivePending && strcmp(a.interactiveInput, "volatile") == 0);
    event(&a, "{\"params\":{\"type\":\"secret.expire\",\"session_id\":\"s\",\"payload\":{\"request_id\":\"new\"}}}");
    assert(!a.interactivePending);
    assert(all_zero(a.interactiveInput, sizeof(a.interactiveInput)));
}

int main(void) {
    test_clarification_keeps_origin_and_supports_choice_and_free_text();
    test_sudo_response_is_masked_state_and_scrubbed_without_logging();
    test_secret_cancel_sends_empty_value_and_scrubs();
    test_matching_expiry_scrubs_but_stale_expiry_does_not_clear_new_request();
    puts("interactive prompt contract tests passed");
    return 0;
}
