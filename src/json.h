/* json.h — minimal DOM JSON parser + writer for the Hermes gateway protocol.
 *
 * Scope is deliberately narrow: parse one newline-delimited JSON-RPC frame at a
 * time, read a handful of fields out of it, and build small request objects.
 * Strings are decoded into a side buffer and NUL-terminated so they can be used
 * as plain C strings. */
#ifndef HERMES_JSON_H
#define HERMES_JSON_H

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef enum {
    JS_NULL, JS_BOOL, JS_NUM, JS_STR, JS_ARR, JS_OBJ
} JsonType;

typedef struct {
    JsonType type;
    int   first;            /* first child index, or -1 */
    int   next;             /* next sibling index, or -1 */
    int   keyOff, keyLen;   /* member key, offset into Json.sbuf (-1 if none) */
    int   strOff, strLen;   /* string value, offset into Json.sbuf */
    double num;
    int   boolean;
} JsonNode;

typedef struct {
    JsonNode *nodes;
    int nodeCount, nodeCap;
    char *sbuf;
    int sLen, sCap;
    const char *p, *end;
    int ok;
} Json;

/* ---------------------------------------------------------------- internals */

static void json__reserveNode(Json *j) {
    if (j->nodeCount < j->nodeCap) return;
    j->nodeCap = j->nodeCap ? j->nodeCap * 2 : 64;
    j->nodes = (JsonNode *)realloc(j->nodes, (size_t)j->nodeCap * sizeof(JsonNode));
    if (!j->nodes) { j->ok = 0; j->nodeCap = 0; j->nodeCount = 0; }
}

static int json__newNode(Json *j, JsonType t) {
    json__reserveNode(j);
    if (!j->ok) return -1;
    JsonNode *n = &j->nodes[j->nodeCount];
    n->type = t; n->first = -1; n->next = -1;
    n->keyOff = -1; n->keyLen = 0;
    n->strOff = -1; n->strLen = 0;
    n->num = 0; n->boolean = 0;
    return j->nodeCount++;
}

static void json__putc(Json *j, char c) {
    if (j->sLen + 1 >= j->sCap) {
        j->sCap = j->sCap ? j->sCap * 2 : 512;
        j->sbuf = (char *)realloc(j->sbuf, (size_t)j->sCap);
        if (!j->sbuf) { j->ok = 0; j->sCap = 0; j->sLen = 0; return; }
    }
    j->sbuf[j->sLen++] = c;
}

/* Encode a unicode code point as UTF-8 into the string buffer. */
static void json__putCodepoint(Json *j, unsigned cp) {
    if (cp < 0x80) {
        json__putc(j, (char)cp);
    } else if (cp < 0x800) {
        json__putc(j, (char)(0xC0 | (cp >> 6)));
        json__putc(j, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        json__putc(j, (char)(0xE0 | (cp >> 12)));
        json__putc(j, (char)(0x80 | ((cp >> 6) & 0x3F)));
        json__putc(j, (char)(0x80 | (cp & 0x3F)));
    } else {
        json__putc(j, (char)(0xF0 | (cp >> 18)));
        json__putc(j, (char)(0x80 | ((cp >> 12) & 0x3F)));
        json__putc(j, (char)(0x80 | ((cp >> 6) & 0x3F)));
        json__putc(j, (char)(0x80 | (cp & 0x3F)));
    }
}

static void json__skipWs(Json *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' ||
                             *j->p == '\n' || *j->p == '\r')) j->p++;
}

static int json__hex4(const char *s, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i]; v <<= 4;
        if (c >= '0' && c <= '9')      v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}

/* Reads a quoted string into sbuf. Returns the offset, or -1 on failure.
 * *outLen receives the decoded byte length (excluding the NUL terminator). */
static int json__parseString(Json *j, int *outLen) {
    if (j->p >= j->end || *j->p != '"') { j->ok = 0; return -1; }
    j->p++;
    int off = j->sLen;
    while (j->p < j->end && *j->p != '"') {
        char c = *j->p;
        if (c == '\\') {
            j->p++;
            if (j->p >= j->end) { j->ok = 0; return -1; }
            char e = *j->p++;
            switch (e) {
                case 'n':  json__putc(j, '\n'); break;
                case 't':  json__putc(j, '\t'); break;
                case 'r':  json__putc(j, '\r'); break;
                case 'b':  json__putc(j, '\b'); break;
                case 'f':  json__putc(j, '\f'); break;
                case '/':  json__putc(j, '/');  break;
                case '\\': json__putc(j, '\\'); break;
                case '"':  json__putc(j, '"');  break;
                case 'u': {
                    unsigned cp = 0;
                    if (j->p + 4 > j->end || !json__hex4(j->p, &cp)) { j->ok = 0; return -1; }
                    j->p += 4;
                    /* Combine a surrogate pair when the low half follows. */
                    if (cp >= 0xD800 && cp <= 0xDBFF &&
                        j->p + 6 <= j->end && j->p[0] == '\\' && j->p[1] == 'u') {
                        unsigned lo = 0;
                        if (json__hex4(j->p + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            j->p += 6;
                        }
                    }
                    json__putCodepoint(j, cp);
                    break;
                }
                default: j->ok = 0; return -1;
            }
        } else {
            json__putc(j, c);
            j->p++;
        }
        if (!j->ok) return -1;
    }
    if (j->p >= j->end) { j->ok = 0; return -1; }
    j->p++;                       /* closing quote */
    *outLen = j->sLen - off;
    json__putc(j, '\0');          /* usable as a C string */
    return off;
}

static int json__parseValue(Json *j);

static int json__parseObject(Json *j) {
    int idx = json__newNode(j, JS_OBJ);
    if (idx < 0) return -1;
    j->p++;                       /* '{' */
    json__skipWs(j);
    if (j->p < j->end && *j->p == '}') { j->p++; return idx; }

    int prev = -1;
    for (;;) {
        json__skipWs(j);
        int klen = 0;
        int koff = json__parseString(j, &klen);
        if (!j->ok) return -1;
        json__skipWs(j);
        if (j->p >= j->end || *j->p != ':') { j->ok = 0; return -1; }
        j->p++;
        json__skipWs(j);
        int child = json__parseValue(j);
        if (!j->ok || child < 0) { j->ok = 0; return -1; }
        j->nodes[child].keyOff = koff;
        j->nodes[child].keyLen = klen;
        if (prev < 0) j->nodes[idx].first = child;
        else          j->nodes[prev].next = child;
        prev = child;

        json__skipWs(j);
        if (j->p < j->end && *j->p == ',') { j->p++; continue; }
        if (j->p < j->end && *j->p == '}') { j->p++; return idx; }
        j->ok = 0;
        return -1;
    }
}

static int json__parseArray(Json *j) {
    int idx = json__newNode(j, JS_ARR);
    if (idx < 0) return -1;
    j->p++;                       /* '[' */
    json__skipWs(j);
    if (j->p < j->end && *j->p == ']') { j->p++; return idx; }

    int prev = -1;
    for (;;) {
        json__skipWs(j);
        int child = json__parseValue(j);
        if (!j->ok || child < 0) { j->ok = 0; return -1; }
        if (prev < 0) j->nodes[idx].first = child;
        else          j->nodes[prev].next = child;
        prev = child;

        json__skipWs(j);
        if (j->p < j->end && *j->p == ',') { j->p++; continue; }
        if (j->p < j->end && *j->p == ']') { j->p++; return idx; }
        j->ok = 0;
        return -1;
    }
}

static int json__parseValue(Json *j) {
    json__skipWs(j);
    if (j->p >= j->end) { j->ok = 0; return -1; }
    char c = *j->p;

    if (c == '{') return json__parseObject(j);
    if (c == '[') return json__parseArray(j);

    if (c == '"') {
        int len = 0;
        int off = json__parseString(j, &len);
        if (!j->ok) return -1;
        int idx = json__newNode(j, JS_STR);
        if (idx < 0) return -1;
        j->nodes[idx].strOff = off;
        j->nodes[idx].strLen = len;
        return idx;
    }
    if ((size_t)(j->end - j->p) >= 4 && memcmp(j->p, "true", 4) == 0) {
        j->p += 4;
        int idx = json__newNode(j, JS_BOOL);
        if (idx >= 0) j->nodes[idx].boolean = 1;
        return idx;
    }
    if ((size_t)(j->end - j->p) >= 5 && memcmp(j->p, "false", 5) == 0) {
        j->p += 5;
        return json__newNode(j, JS_BOOL);
    }
    if ((size_t)(j->end - j->p) >= 4 && memcmp(j->p, "null", 4) == 0) {
        j->p += 4;
        return json__newNode(j, JS_NULL);
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        char *endp = NULL;
        double v = strtod(j->p, &endp);
        if (endp == j->p) { j->ok = 0; return -1; }
        j->p = endp;
        int idx = json__newNode(j, JS_NUM);
        if (idx >= 0) j->nodes[idx].num = v;
        return idx;
    }
    j->ok = 0;
    return -1;
}

/* ------------------------------------------------------------- public API */

/* Parses `text`. Returns the root node index, or -1. `text` need not outlive
 * the Json (all string data is copied into the side buffer). */
static int json_parse(Json *j, const char *text, int len) {
    memset(j, 0, sizeof(*j));
    j->ok = 1;
    j->p = text;
    j->end = text + len;
    int root = json__parseValue(j);
    if (!j->ok) return -1;
    return root;
}

static void json_free(Json *j) {
    free(j->nodes);
    free(j->sbuf);
    memset(j, 0, sizeof(*j));
}

/* Looks up a member of an object node. Returns the node index, or -1. */
static int json_get(Json *j, int obj, const char *key) {
    if (obj < 0 || obj >= j->nodeCount || j->nodes[obj].type != JS_OBJ) return -1;
    size_t klen = strlen(key);
    for (int c = j->nodes[obj].first; c >= 0; c = j->nodes[c].next) {
        JsonNode *n = &j->nodes[c];
        if (n->keyOff >= 0 && (size_t)n->keyLen == klen &&
            memcmp(j->sbuf + n->keyOff, key, klen) == 0)
            return c;
    }
    return -1;
}

/* Follows a dotted path, e.g. "params.payload.text". */
static int json_path(Json *j, int node, const char *path) {
    char part[128];
    const char *s = path;
    int cur = node;
    while (*s && cur >= 0) {
        const char *dot = strchr(s, '.');
        size_t n = dot ? (size_t)(dot - s) : strlen(s);
        if (n >= sizeof(part)) return -1;
        memcpy(part, s, n);
        part[n] = '\0';
        cur = json_get(j, cur, part);
        if (!dot) break;
        s = dot + 1;
    }
    return cur;
}

/* Returns a NUL-terminated string for a JS_STR node, else `fallback`. */
static const char *json_str(Json *j, int idx, const char *fallback) {
    if (idx < 0 || idx >= j->nodeCount) return fallback;
    if (j->nodes[idx].type != JS_STR || j->nodes[idx].strOff < 0) return fallback;
    return j->sbuf + j->nodes[idx].strOff;
}

static int json_strlen(Json *j, int idx) {
    if (idx < 0 || idx >= j->nodeCount || j->nodes[idx].type != JS_STR) return 0;
    return j->nodes[idx].strLen;
}

static double json_num(Json *j, int idx, double fallback) {
    if (idx < 0 || idx >= j->nodeCount) return fallback;
    if (j->nodes[idx].type == JS_NUM)  return j->nodes[idx].num;
    if (j->nodes[idx].type == JS_BOOL) return j->nodes[idx].boolean ? 1 : 0;
    return fallback;
}

static int json_bool(Json *j, int idx, int fallback) {
    if (idx < 0 || idx >= j->nodeCount) return fallback;
    if (j->nodes[idx].type == JS_BOOL) return j->nodes[idx].boolean;
    if (j->nodes[idx].type == JS_NUM)  return j->nodes[idx].num != 0;
    return fallback;
}

static int json_type(Json *j, int idx) {
    if (idx < 0 || idx >= j->nodeCount) return JS_NULL;
    return (int)j->nodes[idx].type;
}

static int json_len(Json *j, int idx) {
    if (idx < 0 || idx >= j->nodeCount) return 0;
    int n = 0;
    for (int c = j->nodes[idx].first; c >= 0; c = j->nodes[c].next) n++;
    return n;
}

static int json_at(Json *j, int idx, int i) {
    if (idx < 0 || idx >= j->nodeCount) return -1;
    int k = 0;
    for (int c = j->nodes[idx].first; c >= 0; c = j->nodes[c].next, k++)
        if (k == i) return c;
    return -1;
}

/* Convenience: object member as string / number. */
static const char *json_gets(Json *j, int obj, const char *key, const char *fallback) {
    return json_str(j, json_get(j, obj, key), fallback);
}
static double json_getn(Json *j, int obj, const char *key, double fallback) {
    return json_num(j, json_get(j, obj, key), fallback);
}

/* ------------------------------------------------------------------ writer */

/* Appends `s` to `dst` as a quoted, escaped JSON string. Bounds-checked. */
static void json_escape_into(char *dst, size_t cap, const char *s) {
    size_t o = strlen(dst);
    if (o + 2 >= cap) return;
    dst[o++] = '"';
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        char esc[8];
        int n;
        switch (*p) {
            case '"':  memcpy(esc, "\\\"", 2); n = 2; break;
            case '\\': memcpy(esc, "\\\\", 2); n = 2; break;
            case '\n': memcpy(esc, "\\n", 2);  n = 2; break;
            case '\r': memcpy(esc, "\\r", 2);  n = 2; break;
            case '\t': memcpy(esc, "\\t", 2);  n = 2; break;
            default:
                if (*p < 0x20) { n = sprintf(esc, "\\u%04x", *p); }
                else           { esc[0] = (char)*p; n = 1; }
                break;
        }
        if (o + (size_t)n + 2 >= cap) break;
        memcpy(dst + o, esc, (size_t)n);
        o += (size_t)n;
    }
    dst[o++] = '"';
    dst[o] = '\0';
}

#endif /* HERMES_JSON_H */
