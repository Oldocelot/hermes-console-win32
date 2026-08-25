#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "src/app.h"

static void event(App *a, const char *line) {
    Json j;
    int root = json_parse(&j, line, (int)strlen(line));
    assert(root >= 0);
    int params = json_get(&j, root, "params");
    assert(params >= 0);
    app__on_event(a, &j, params);
    json_free(&j);
}

static void dispose(App *a) {
    int i;
    for (i = 0; i < a->blockCount; ++i) str_free(&a->blocks[i].text);
    free(a->blocks);
}

static void test_background_core_events_cannot_mutate_active_state(void) {
    App a;
    int before;
    memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "active");
    a.agentBlock = a.reasonBlock = -1;
    a.streaming = 1;
    a.tokIn = 11; a.tokOut = 12; a.tokTotal = 23; a.ctxPct = 7; a.contextKnown = 1;

    event(&a, "{\"params\":{\"type\":\"message.start\",\"session_id\":\"background\",\"payload\":{}}}");
    event(&a, "{\"params\":{\"type\":\"message.delta\",\"session_id\":\"background\",\"payload\":{\"text\":\"LEAK\"}}}");
    event(&a, "{\"params\":{\"type\":\"reasoning.delta\",\"session_id\":\"background\",\"payload\":{\"text\":\"SECRET\"}}}");
    event(&a, "{\"params\":{\"type\":\"reasoning.available\",\"session_id\":\"background\",\"payload\":{}}}");
    event(&a, "{\"params\":{\"type\":\"thinking.delta\",\"session_id\":\"background\",\"payload\":{\"text\":\"foreign thought\"}}}");
    event(&a, "{\"params\":{\"type\":\"tool.start\",\"session_id\":\"background\",\"payload\":{\"tool_id\":\"foreign\",\"name\":\"terminal\"}}}");
    event(&a, "{\"params\":{\"type\":\"tool.progress\",\"session_id\":\"background\",\"payload\":{\"tool_id\":\"foreign\"}}}");
    event(&a, "{\"params\":{\"type\":\"tool.generating\",\"session_id\":\"background\",\"payload\":{\"tool_id\":\"foreign\"}}}");
    event(&a, "{\"params\":{\"type\":\"tool.complete\",\"session_id\":\"background\",\"payload\":{\"tool_id\":\"foreign\",\"name\":\"terminal\"}}}");
    event(&a, "{\"params\":{\"type\":\"message.complete\",\"session_id\":\"background\",\"payload\":{\"text\":\"LEAK FINAL\",\"usage\":{\"input\":999,\"output\":999,\"total\":1998,\"context_percent\":99}}}}}");
    event(&a, "{\"params\":{\"type\":\"turn.error\",\"session_id\":\"background\",\"payload\":{\"message\":\"foreign failure\"}}}");
    event(&a, "{\"params\":{\"type\":\"turn.end\",\"session_id\":\"background\",\"payload\":{}}}");

    assert(a.blockCount == 0);
    assert(a.streaming == 1);
    assert(a.thinking[0] == '\0');
    assert(a.tokIn == 11 && a.tokOut == 12 && a.tokTotal == 23);
    assert(a.ctxPct == 7 && a.contextKnown == 1);

    before = a.blockCount;
    event(&a, "{\"params\":{\"type\":\"message.delta\",\"payload\":{\"text\":\"unscoped accepted\"}}}");
    assert(a.blockCount == before + 1);
    assert(strcmp(str_c(&a.blocks[a.agentBlock].text), "unscoped accepted") == 0);
    dispose(&a);
}

static void test_shared_usage_is_authoritative_and_context_can_be_unknown(void) {
    App a;
    memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "active");
    a.agentBlock = a.reasonBlock = -1;

    event(&a, "{\"params\":{\"type\":\"message.complete\",\"session_id\":\"active\",\"payload\":{\"text\":\"ok\",\"usage\":{\"input\":10,\"output\":20,\"reasoning\":3,\"prompt\":8,\"completion\":22,\"total\":30,\"calls\":2}}}}}");
    assert(a.tokIn == 10 && a.tokOut == 20 && a.tokReasoning == 3);
    assert(a.tokPrompt == 8 && a.tokCompletion == 22 && a.tokTotal == 30 && a.usageCalls == 2);
    assert(a.contextKnown == 0);

    event(&a, "{\"params\":{\"type\":\"session.info\",\"session_id\":\"active\",\"payload\":{\"usage\":{\"context_used\":4096,\"context_max\":32768,\"context_percent\":12.5}}}}}");
    assert(a.contextKnown == 1 && a.contextUsed == 4096 && a.contextMax == 32768 && a.ctxPct == 12.5);

    event(&a, "{\"params\":{\"type\":\"session.usage\",\"session_id\":\"active\",\"payload\":{\"input\":40,\"output\":50,\"total\":90,\"calls\":4}}}");
    assert(a.tokIn == 40 && a.tokOut == 50 && a.tokTotal == 90 && a.usageCalls == 4);
    assert(a.contextKnown == 0);
    dispose(&a);
}

static void test_billing_failure_retains_partial_and_structured_metadata(void) {
    App a;
    Block *b;
    memset(&a, 0, sizeof(a));
    strcpy(a.sessionId, "active");
    a.agentBlock = a.reasonBlock = -1;
    a.streaming = 1;

    event(&a, "{\"params\":{\"type\":\"message.complete\",\"session_id\":\"active\",\"payload\":{\"text\":\"useful partial answer\",\"status\":\"error\",\"error\":\"credits exhausted\",\"partial\":true,\"recoverable\":true,\"failure_reason\":\"billing\",\"billing\":{\"provider\":\"openai\",\"provider_label\":\"OpenAI\",\"model\":\"gpt-test\",\"billing_url\":\"https://example.test/billing\",\"is_nous\":false,\"message\":\"Add provider credits\"}}}}}");

    assert(a.blockCount >= 1);
    b = &a.blocks[0];
    assert(b->kind == BLK_AGENT && b->failed == 1 && b->done == 1);
    assert(strcmp(str_c(&b->text), "useful partial answer") == 0);
    assert(strcmp(a.billingSessionId, "active") == 0);
    assert(strcmp(a.billingProvider, "openai") == 0);
    assert(strcmp(a.billingProviderLabel, "OpenAI") == 0);
    assert(strcmp(a.billingModel, "gpt-test") == 0);
    assert(strcmp(a.billingUrl, "https://example.test/billing") == 0);
    assert(strcmp(a.billingMessage, "Add provider credits") == 0);
    assert(a.billingActive == 1 && a.billingIsNous == 0);
    assert(a.billingPartial == 1 && a.billingRecoverable == 1);
    assert(a.streaming == 0);
    dispose(&a);
}

int main(void) {
    test_background_core_events_cannot_mutate_active_state();
    test_shared_usage_is_authoritative_and_context_can_be_unknown();
    test_billing_failure_retains_partial_and_structured_metadata();
    puts("stream session behavior tests passed");
    return 0;
}
