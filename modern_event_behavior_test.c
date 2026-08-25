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
    for (int i = 0; i < a->blockCount; ++i) str_free(&a->blocks[i].text);
    free(a->blocks);
}

static void test_interim_seals_streamed_text_without_ending_turn_or_duplication(void) {
    App a; memset(&a, 0, sizeof(a)); strcpy(a.sessionId, "s1");
    a.agentBlock = a.reasonBlock = -1;
    event(&a, "{\"params\":{\"type\":\"message.start\",\"session_id\":\"s1\",\"payload\":{}}}");
    event(&a, "{\"params\":{\"type\":\"message.delta\",\"session_id\":\"s1\",\"payload\":{\"text\":\"draft\"}}}");
    event(&a, "{\"params\":{\"type\":\"message.interim\",\"session_id\":\"s1\",\"payload\":{\"text\":\"draft\",\"already_streamed\":true}}}");
    assert(a.streaming == 1);
    assert(a.blockCount == 1 && a.blocks[0].kind == BLK_INTERIM && a.blocks[0].done);
    assert(strcmp(str_c(&a.blocks[0].text), "draft") == 0);
    event(&a, "{\"params\":{\"type\":\"message.delta\",\"session_id\":\"s1\",\"payload\":{\"text\":\"final\"}}}");
    event(&a, "{\"params\":{\"type\":\"message.complete\",\"session_id\":\"s1\",\"payload\":{\"text\":\"final answer\"}}}");
    assert(a.blockCount >= 2);
    assert(strcmp(str_c(&a.blocks[0].text), "draft") == 0);
    assert(strcmp(str_c(&a.blocks[1].text), "final answer") == 0);
    dispose(&a);
}

static void test_unstreamed_interim_is_distinct_and_blank_or_foreign_is_ignored(void) {
    App a; memset(&a, 0, sizeof(a)); strcpy(a.sessionId, "s1");
    a.agentBlock = a.reasonBlock = -1; a.streaming = 1;
    event(&a, "{\"params\":{\"type\":\"message.interim\",\"session_id\":\"other\",\"payload\":{\"text\":\"leak\",\"already_streamed\":false}}}");
    event(&a, "{\"params\":{\"type\":\"message.interim\",\"session_id\":\"s1\",\"payload\":{\"text\":\"  \\n\",\"already_streamed\":false}}}");
    event(&a, "{\"params\":{\"type\":\"message.interim\",\"session_id\":\"s1\",\"payload\":{\"text\":\"checkpoint\",\"already_streamed\":false}}}");
    assert(a.blockCount == 1 && a.blocks[0].kind == BLK_INTERIM);
    assert(strcmp(str_c(&a.blocks[0].text), "checkpoint") == 0);
    assert(a.streaming == 1 && a.agentBlock == -1);
    dispose(&a);
}

static void test_keyed_notice_latest_wins_matching_clear_and_ttl(void) {
    App a; memset(&a, 0, sizeof(a)); strcpy(a.sessionId, "s1"); a.frame = 100;
    event(&a, "{\"params\":{\"type\":\"notification.show\",\"session_id\":\"s1\",\"payload\":{\"key\":\"build\",\"text\":\"Still starting\",\"level\":\"warning\",\"kind\":\"startup\",\"ttl_ms\":1000}}}");
    assert(strcmp(a.noticeKey, "build") == 0 && strcmp(a.notice, "Still starting") == 0);
    assert(strcmp(a.noticeLevel, "warning") == 0 && strcmp(a.noticeKind, "startup") == 0);
    assert(a.noticeExpires > 100);
    event(&a, "{\"params\":{\"type\":\"notification.clear\",\"session_id\":\"s1\",\"payload\":{\"key\":\"other\"}}}");
    assert(a.notice[0]);
    event(&a, "{\"params\":{\"type\":\"notification.show\",\"session_id\":\"s1\",\"payload\":{\"key\":\"new\",\"text\":\"Latest\",\"level\":\"info\",\"kind\":\"status\",\"ttl_ms\":1}}}");
    assert(strcmp(a.noticeKey, "new") == 0 && strcmp(a.notice, "Latest") == 0);
    a.frame = a.noticeExpires;
    app_expire_modern_state(&a);
    assert(!a.notice[0] && !a.noticeKey[0] && a.noticeExpires == 0);
}

static void test_moa_progress_phase_and_references(void) {
    App a; memset(&a, 0, sizeof(a)); strcpy(a.sessionId, "s1"); a.agentBlock = a.reasonBlock = -1;
    event(&a, "{\"params\":{\"type\":\"moa.progress\",\"session_id\":\"s1\",\"payload\":{\"label\":\"model-a\",\"refs_done\":1,\"refs_total\":3}}}");
    assert(a.moaActive && a.moaRefsDone == 1 && a.moaRefsTotal == 3);
    assert(strcmp(a.moaLabel, "model-a") == 0);
    event(&a, "{\"params\":{\"type\":\"moa.phase\",\"session_id\":\"s1\",\"payload\":{\"phase\":\"aggregator\",\"aggregator\":\"agg\",\"refs_done\":3,\"refs_total\":3}}}");
    assert(strcmp(a.moaPhase, "aggregator") == 0 && strcmp(a.moaAggregator, "agg") == 0);
    event(&a, "{\"params\":{\"type\":\"moa.aggregating\",\"session_id\":\"s1\",\"payload\":{\"aggregator\":\"agg-2\"}}}");
    assert(strcmp(a.moaPhase, "aggregator") == 0 && strcmp(a.moaAggregator, "agg-2") == 0);
    event(&a, "{\"params\":{\"type\":\"moa.reference\",\"session_id\":\"s1\",\"payload\":{\"label\":\"model-a\",\"text\":\"reference advice\",\"index\":1,\"count\":3}}}");
    assert(a.blockCount == 1 && a.blocks[0].kind == BLK_MOA_REFERENCE);
    assert(strcmp(a.blocks[0].title, "MOA REF 1/3 - model-a") == 0);
    assert(strcmp(str_c(&a.blocks[0].text), "reference advice") == 0);
    dispose(&a);
}

static void test_tool_risk_attaches_metadata_and_never_reveals_redacted_output(void) {
    App a; memset(&a, 0, sizeof(a)); strcpy(a.sessionId, "s1"); a.agentBlock = a.reasonBlock = -1;
    event(&a, "{\"params\":{\"type\":\"tool.start\",\"session_id\":\"s1\",\"payload\":{\"tool_id\":\"t1\",\"name\":\"terminal\",\"context\":\"safe command\"}}}");
    event(&a, "{\"params\":{\"type\":\"tool.output_risk\",\"session_id\":\"s1\",\"payload\":{\"tool_id\":\"t1\",\"name\":\"terminal\",\"risk\":\"high\",\"findings\":[\"credential-like output\",\"private key\"],\"redacted\":true,\"output\":\"SECRET-MUST-NOT-APPEAR\"}}}");
    assert(a.blockCount == 1);
    assert(strcmp(a.blocks[0].risk, "high") == 0 && a.blocks[0].riskRedacted == 1);
    assert(strstr(a.blocks[0].riskFindings, "credential-like output") != NULL);
    assert(strstr(a.blocks[0].riskFindings, "private key") != NULL);
    assert(strstr(str_c(&a.blocks[0].text), "SECRET-MUST-NOT-APPEAR") == NULL);
    assert(strstr(a.blocks[0].riskFindings, "SECRET-MUST-NOT-APPEAR") == NULL);
    dispose(&a);
}

static void test_redacted_tool_completion_is_permanently_suppressed_by_tool_id(void) {
    App a; memset(&a, 0, sizeof(a)); strcpy(a.sessionId, "s1"); a.agentBlock = a.reasonBlock = -1;
    event(&a, "{\"params\":{\"type\":\"tool.start\",\"session_id\":\"s1\",\"payload\":{\"tool_id\":\"t1\",\"name\":\"terminal\",\"context\":\"\"}}}");
    event(&a, "{\"params\":{\"type\":\"tool.start\",\"session_id\":\"s1\",\"payload\":{\"tool_id\":\"t2\",\"name\":\"terminal\",\"context\":\"\"}}}");
    event(&a, "{\"params\":{\"type\":\"tool.output_risk\",\"session_id\":\"s1\",\"payload\":{\"tool_id\":\"t1\",\"name\":\"terminal\",\"risk\":\"critical\",\"findings\":[\"credential-like output\"],\"redacted\":true}}}");
    event(&a, "{\"params\":{\"type\":\"tool.output_risk\",\"session_id\":\"s1\",\"payload\":{\"tool_id\":\"t1\",\"name\":\"terminal\",\"risk\":\"critical\",\"findings\":[\"credential-like output\"],\"redacted\":false}}}");
    event(&a, "{\"params\":{\"type\":\"tool.complete\",\"session_id\":\"s1\",\"payload\":{\"tool_id\":\"t2\",\"name\":\"terminal\",\"result\":\"SAFE-OTHER-TOOL\"}}}");
    event(&a, "{\"params\":{\"type\":\"tool.complete\",\"session_id\":\"s1\",\"payload\":{\"tool_id\":\"t1\",\"name\":\"terminal\",\"result\":\"SECRET-LEAK\",\"output\":\"SECRET-OUTPUT-LEAK\"}}}");

    Block *redacted = app_find_tool(&a, "t1");
    Block *unrelated = app_find_tool(&a, "t2");
    assert(redacted && unrelated);
    assert(redacted->riskRedacted == 1);
    assert(strcmp(redacted->risk, "critical") == 0);
    assert(strstr(redacted->riskFindings, "credential-like output") != NULL);
    assert(strcmp(redacted->meta, "RISK · REDACTED") == 0);
    assert(strcmp(str_c(&redacted->text), "") == 0);
    assert(strcmp(str_c(&unrelated->text), "SAFE-OTHER-TOOL") == 0);
    for (int i = 0; i < a.blockCount; ++i) {
        assert(strstr(str_c(&a.blocks[i].text), "SECRET-LEAK") == NULL);
        assert(strstr(str_c(&a.blocks[i].text), "SECRET-OUTPUT-LEAK") == NULL);
    }
    for (int i = 0; i < a.agentActivityCount; ++i) {
        assert(strstr(a.agentActivity[i].action, "SECRET") == NULL);
        assert(strstr(a.agentActivity[i].detail, "SECRET") == NULL);
    }
    assert(strstr(a.notice, "SECRET") == NULL);
    dispose(&a);
}

int main(void) {
    test_interim_seals_streamed_text_without_ending_turn_or_duplication();
    test_unstreamed_interim_is_distinct_and_blank_or_foreign_is_ignored();
    test_keyed_notice_latest_wins_matching_clear_and_ttl();
    test_moa_progress_phase_and_references();
    test_tool_risk_attaches_metadata_and_never_reveals_redacted_output();
    test_redacted_tool_completion_is_permanently_suppressed_by_tool_id();
    puts("modern event behavior tests passed");
    return 0;
}
