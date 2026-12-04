#include "asset_json.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *space(const char *text) {
    while (isspace((unsigned char)*text)) ++text;
    return text;
}

static int primitive(const char *start, const char *end) {
    size_t length = (size_t)(end - start);
    if ((length == 4 && (!memcmp(start, "true", 4) || !memcmp(start, "null", 4))) ||
        (length == 5 && !memcmp(start, "false", 5))) return 1;
    const char *p = start;
    if (p < end && *p == '-') p++;
    if (p == end || !isdigit((unsigned char)*p)) return 0;
    if (*p == '0') p++;
    else while (p < end && isdigit((unsigned char)*p)) p++;
    if (p < end && *p == '.') {
        p++;
        if (p == end || !isdigit((unsigned char)*p)) return 0;
        while (p < end && isdigit((unsigned char)*p)) p++;
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
        p++;
        if (p < end && (*p == '-' || *p == '+')) p++;
        if (p == end || !isdigit((unsigned char)*p)) return 0;
        while (p < end && isdigit((unsigned char)*p)) p++;
    }
    return p == end;
}

static int parse(asset_json *doc, const char **position, int depth) {
    const char *p = space(*position);
    if (depth > 64 || !*p) return -1;
    if (doc->count == doc->capacity) {
        int next = doc->capacity ? doc->capacity * 2 : 128;
        asset_json_token *tokens = realloc(doc->tokens, (size_t)next * sizeof *tokens);
        if (!tokens) return -1;
        doc->tokens = tokens;
        doc->capacity = next;
    }
    int index = doc->count++;
    asset_json_token *token = &doc->tokens[index];
    *token = (asset_json_token){(int)(p - doc->text), 0, 0, 0};
    if (*p == '{' || *p == '[') {
        char end = *p++ == '{' ? '}' : ']';
        p = space(p);
        while (*p != end) {
            if (!*p || (token->count && *p++ != ',')) return -1;
            p = space(p);
            if (end == '}' && *p != '"') return -1;
            if (parse(doc, &p, depth + 1) < 0) return -1;
            if (end == '}') {
                p = space(p);
                if (*p++ != ':') return -1;
                if (parse(doc, &p, depth + 1) < 0) return -1;
            }
            token = &doc->tokens[index];
            token->count++;
            p = space(p);
        }
        p++;
    } else if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            if (*p == '\\') {
                p++;
                if (*p == 'u') {
                    for (int i = 1; i <= 4; i++)
                        if (!isxdigit((unsigned char)p[i])) return -1;
                    p += 4;
                } else if (!*p || !strchr("\"\\/bfnrt", *p)) return -1;
            } else if ((unsigned char)*p < 32) return -1;
            p++;
        }
        if (*p++ != '"') return -1;
    } else {
        const char *start = p;
        while (*p && !isspace((unsigned char)*p) && *p != ',' && *p != '}' && *p != ']')
            p++;
        if (start == p || !primitive(start, p)) return -1;
    }
    doc->tokens[index].end = (int)(p - doc->text);
    doc->tokens[index].next = doc->count;
    *position = p;
    return index;
}

int asset_json_open(asset_json *doc, const char *path) {
    memset(doc, 0, sizeof *doc);
    FILE *file = fopen(path, "rb");
    if (!file || fseek(file, 0, SEEK_END)) { if (file) fclose(file); return 0; }
    long length = ftell(file);
    if (length < 0 || fseek(file, 0, SEEK_SET)) { fclose(file); return 0; }
    doc->text = malloc((size_t)length + 1);
    int ok = doc->text && fread(doc->text, 1, (size_t)length, file) == (size_t)length;
    fclose(file);
    if (ok) {
        doc->text[length] = '\0';
        const char *p = doc->text;
        ok = parse(doc, &p, 0) == 0 && !*space(p);
    }
    if (!ok) asset_json_close(doc);
    return ok;
}

void asset_json_close(asset_json *doc) {
    free(doc->tokens);
    free(doc->text);
    memset(doc, 0, sizeof *doc);
}

int asset_json_equal(const asset_json *doc, int token, const char *value) {
    if (token < 0 || token >= doc->count) return 0;
    const asset_json_token *t = &doc->tokens[token];
    size_t length = strlen(value);
    if (doc->text[t->start] == '"')
        return t->end - t->start == (int)length + 2 &&
               !memcmp(doc->text + t->start + 1, value, length);
    return t->end - t->start == (int)length &&
           !memcmp(doc->text + t->start, value, length);
}

int asset_json_get(const asset_json *doc, int object, const char *key) {
    if (object < 0 || object >= doc->count || doc->text[doc->tokens[object].start] != '{')
        return -1;
    int cursor = object + 1;
    for (int i = 0; i < doc->tokens[object].count; i++) {
        int value = cursor + 1;
        if (asset_json_equal(doc, cursor, key)) return value;
        cursor = doc->tokens[value].next;
    }
    return -1;
}

int asset_json_at(const asset_json *doc, int array, int index) {
    if (array < 0 || array >= doc->count || index < 0 ||
        doc->text[doc->tokens[array].start] != '[' ||
        index >= doc->tokens[array].count) return -1;
    int cursor = array + 1;
    while (index--) cursor = doc->tokens[cursor].next;
    return cursor;
}

int asset_json_string(const asset_json *doc, int token, char *buffer, size_t capacity) {
    if (token < 0 || token >= doc->count || !capacity) return 0;
    const asset_json_token *t = &doc->tokens[token];
    if (doc->text[t->start] != '"' || (size_t)(t->end - t->start - 2) >= capacity) return 0;
    size_t length = (size_t)(t->end - t->start - 2);
    memcpy(buffer, doc->text + t->start + 1, length);
    buffer[length] = '\0';
    return 1;
}

double asset_json_number(const asset_json *doc, int token, double fallback) {
    if (token < 0 || token >= doc->count) return fallback;
    const char *p = doc->text + doc->tokens[token].start;
    char *end;
    double value = strtod(p, &end);
    return end == doc->text + doc->tokens[token].end ? value : fallback;
}

int asset_json_bool(const asset_json *doc, int token, int fallback) {
    if (asset_json_equal(doc, token, "true")) return 1;
    if (asset_json_equal(doc, token, "false")) return 0;
    return fallback;
}
