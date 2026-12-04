#ifndef GTASADS_ASSET_JSON_H
#define GTASADS_ASSET_JSON_H

#include <stddef.h>

typedef struct {
    int start, end, next, count;
} asset_json_token;

typedef struct {
    char *text;
    asset_json_token *tokens;
    int count, capacity;
} asset_json;

int asset_json_open(asset_json *doc, const char *path);
void asset_json_close(asset_json *doc);
int asset_json_get(const asset_json *doc, int object, const char *key);
int asset_json_at(const asset_json *doc, int array, int index);
int asset_json_equal(const asset_json *doc, int token, const char *value);
int asset_json_string(const asset_json *doc, int token, char *buffer, size_t capacity);
double asset_json_number(const asset_json *doc, int token, double fallback);
int asset_json_bool(const asset_json *doc, int token, int fallback);

#endif
