#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { OBJECT, ARRAY, STRING, NUMBER, BOOLEAN } type;
typedef struct node {
    type kind;
    char *name, *value;
    struct node **children;
    size_t count, capacity;
} node;

static node *make(type kind, const char *name, const char *value) {
    node *result = calloc(1, sizeof *result);
    if (!result) return NULL;
    result->kind = kind;
    result->name = name ? strdup(name) : NULL;
    result->value = value ? strdup(value) : NULL;
    if ((name && !result->name) || (value && !result->value)) {
        free(result->name); free(result->value); free(result);
        return NULL;
    }
    return result;
}

static void destroy(node *item) {
    if (!item) return;
    for (size_t i = 0; i < item->count; i++) destroy(item->children[i]);
    free(item->name); free(item->value); free(item->children); free(item);
}

static node *get(const node *item, const char *name) {
    if (!item || item->kind != OBJECT) return NULL;
    for (size_t i = 0; i < item->count; i++)
        if (!strcmp(item->children[i]->name, name)) return item->children[i];
    return NULL;
}

static int append(node *parent, node *child) {
    if (!parent || !child || (parent->kind != ARRAY && parent->kind != OBJECT) ||
        (parent->kind == OBJECT && get(parent, child->name))) return 0;
    if (parent->count == parent->capacity) {
        size_t n = parent->capacity ? parent->capacity * 2 : 16;
        node **items = realloc(parent->children, n * sizeof *items);
        if (!items) return 0;
        parent->children = items;
        parent->capacity = n;
    }
    parent->children[parent->count++] = child;
    return 1;
}

static node *child(node *parent, const char *name, type kind) {
    node *found = get(parent, name);
    if (!found) {
        found = make(kind, name, NULL);
        if (!append(parent, found)) { destroy(found); return NULL; }
    }
    return found && found->kind == kind ? found : NULL;
}

static char *trim(char *text) {
    while (isspace((unsigned char)*text)) text++;
    char *end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) *--end = 0;
    return text;
}

static char *uncomment(char *text) {
    char quote = 0;
    int escaped = 0;
    for (char *p = text; *p; p++) {
        if (quote) {
            if (quote == '"' && *p == '\\' && !escaped) { escaped = 1; continue; }
            if (*p == quote && !escaped) quote = 0;
            escaped = 0;
        } else if (*p == '"' || *p == '\'') quote = *p;
        else if (*p == '#') { *p = 0; break; }
    }
    return quote ? NULL : trim(text);
}

static char *separator(char *text, char delimiter) {
    char quote = 0;
    int escaped = 0, depth = 0;
    for (char *p = text; *p; p++) {
        if (quote) {
            if (quote == '"' && *p == '\\' && !escaped) { escaped = 1; continue; }
            if (*p == quote && !escaped) quote = 0;
            escaped = 0;
        } else if (*p == '"' || *p == '\'') quote = *p;
        else if (*p == '[' || *p == '{') depth++;
        else if (*p == ']' || *p == '}') depth--;
        else if (*p == delimiter && !depth) return p;
        if (depth < 0) return NULL;
    }
    return NULL;
}

static int utf8(char *out, size_t *length, unsigned value) {
    if (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return 0;
    if (value < 0x80) out[(*length)++] = (char)value;
    else if (value < 0x800) {
        out[(*length)++] = (char)(0xc0 | (value >> 6));
        out[(*length)++] = (char)(0x80 | (value & 0x3f));
    } else if (value < 0x10000) {
        out[(*length)++] = (char)(0xe0 | (value >> 12));
        out[(*length)++] = (char)(0x80 | ((value >> 6) & 0x3f));
        out[(*length)++] = (char)(0x80 | (value & 0x3f));
    } else {
        out[(*length)++] = (char)(0xf0 | (value >> 18));
        out[(*length)++] = (char)(0x80 | ((value >> 12) & 0x3f));
        out[(*length)++] = (char)(0x80 | ((value >> 6) & 0x3f));
        out[(*length)++] = (char)(0x80 | (value & 0x3f));
    }
    return 1;
}

static node *parse_string(const char *name, char *source, size_t length, int literal) {
    source[length - 1] = 0;
    char *decoded = malloc(length);
    if (!decoded) return NULL;
    size_t used = 0;
    int ok = 1;
    for (const char *p = source + 1; ok && *p; p++) {
        if (*p == (literal ? '\'' : '"') || (unsigned char)*p < 32) { ok = 0; break; }
        if (*p != '\\' || literal) { decoded[used++] = *p; continue; }
        p++;
        if (!*p) { ok = 0; break; }
        if (*p == 'u' || *p == 'U') {
            int digits = *p == 'u' ? 4 : 8;
            unsigned value = 0;
            for (int i = 0; i < digits; i++) {
                char c = *++p;
                if (!isxdigit((unsigned char)c)) { ok = 0; break; }
                value = value * 16 + (unsigned)(isdigit((unsigned char)c) ?
                    c - '0' : tolower((unsigned char)c) - 'a' + 10);
            }
            if (ok) ok = utf8(decoded, &used, value);
            continue;
        }
        switch (*p) {
            case 'b': decoded[used++] = '\b'; break;
            case 't': decoded[used++] = '\t'; break;
            case 'n': decoded[used++] = '\n'; break;
            case 'f': decoded[used++] = '\f'; break;
            case 'r': decoded[used++] = '\r'; break;
            case '\\': decoded[used++] = '\\'; break;
            case '"': decoded[used++] = '"'; break;
            default: ok = 0;
        }
    }
    decoded[used] = 0;
    node *result = ok && used == strlen(decoded) ? make(STRING, name, decoded) : NULL;
    free(decoded);
    return result;
}

static node *parse_value(const char *name, char *source, int depth) {
    char *s = trim(source);
    size_t len = strlen(s);
    if (depth > 16 || !len) return NULL;
    if ((s[0] == '"' || s[0] == '\'') && s[len - 1] == s[0] && len >= 2)
        return parse_string(name, s, len, s[0] == '\'');
    if (!strcmp(s, "true") || !strcmp(s, "false")) return make(BOOLEAN, name, s);
    if ((s[0] == '[' && s[len - 1] == ']') || (s[0] == '{' && s[len - 1] == '}')) {
        int object = s[0] == '{';
        s[len - 1] = 0;
        node *result = make(object ? OBJECT : ARRAY, name, NULL);
        if (!result) return NULL;
        char *start = s + 1;
        while (*trim(start)) {
            char *comma = separator(start, ',');
            if (comma) *comma = 0;
            char *entry = trim(start);
            char *key = NULL;
            if (object) {
                char *eq = separator(entry, '=');
                if (!eq) { destroy(result); return NULL; }
                *eq++ = 0;
                key = trim(entry);
                entry = trim(eq);
                if (!*key || !isalpha((unsigned char)*key)) { destroy(result); return NULL; }
            }
            node *value = parse_value(key, entry, depth + 1);
            if (!value || !append(result, value)) { destroy(value); destroy(result); return NULL; }
            if (!comma) break;
            start = comma + 1;
        }
        return result;
    }
    char *end;
    errno = 0;
    char *number = s + (*s == '-' || *s == '+');
    if (!isdigit((unsigned char)*number) ||
        (number[0] == '0' && (number[1] == 'x' || number[1] == 'X'))) return NULL;
    double value = strtod(s, &end);
    if (errno || end == s || *end || !isfinite(value)) return NULL;
    return make(NUMBER, name, s);
}

static int parse_file(node *root, const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    char line[16384];
    size_t count = 0;
    node *table = root;
    int ok = 1;
    while (ok && fgets(line, sizeof line, file)) {
        ++count;
        if (!strchr(line, '\n') && !feof(file)) { ok = 0; break; }
        char *text = uncomment(line);
        if (!text) { ok = 0; break; }
        if (!*text) continue;
        if (*text == '[') {
            int array = text[1] == '[';
            size_t length = strlen(text);
            if (length < (array ? 5u : 3u) ||
                text[length - 1] != ']' || (array && text[length - 2] != ']')) {
                ok = 0; break;
            }
            text[length - (array ? 2 : 1)] = 0;
            char *pathpart = text + (array ? 2 : 1);
            table = root;
            for (char *p = pathpart; p;) {
                char *dot = strchr(p, '.');
                if (dot) *dot = 0;
                if (!*p || !isalpha((unsigned char)*p)) { ok = 0; break; }
                if (dot || !array) table = child(table, p, OBJECT);
                else {
                    node *list = child(table, p, ARRAY);
                    node *value = make(OBJECT, NULL, NULL);
                    if (!append(list, value)) { destroy(value); table = NULL; }
                    else table = value;
                }
                if (!table) { ok = 0; break; }
                p = dot ? dot + 1 : NULL;
            }
        } else {
            char *eq = separator(text, '=');
            if (!eq) { ok = 0; break; }
            *eq++ = 0;
            char *key = trim(text);
            if (!isalpha((unsigned char)*key)) { ok = 0; break; }
            node *value = parse_value(key, eq, 0);
            if (!value || !append(table, value)) { destroy(value); ok = 0; }
        }
    }
    if (ferror(file)) ok = 0;
    fclose(file);
    if (!ok) fprintf(stderr, "%s:%zu: invalid or unsupported TOML.\n", path, count);
    return ok;
}

static node *clone(const node *item, const char *name) {
    if (!item) return NULL;
    node *result = make(item->kind, name, item->value);
    if (!result) return NULL;
    for (size_t i = 0; i < item->count; i++) {
        node *copy = clone(item->children[i], item->children[i]->name);
        if (!copy || !append(result, copy)) { destroy(copy); destroy(result); return NULL; }
    }
    return result;
}

static int set(node *parent, node *value) {
    if (!parent || !value) return 0;
    for (size_t i = 0; i < parent->count; i++) {
        if (!strcmp(parent->children[i]->name, value->name)) {
            destroy(parent->children[i]);
            parent->children[i] = value;
            return 1;
        }
    }
    return append(parent, value);
}

static int set_literal(node *parent, const char *key, type kind, const char *literal) {
    node *value = make(kind, key, literal);
    if (!value || !set(parent, value)) { destroy(value); return 0; }
    return 1;
}

static node *manifest(node *raw) {
    static const struct { const char *handler, *key, *value; type kind; } defaults[] = {
        {"texture", "scale", "1", NUMBER}, {"texture", "max_size", "256", NUMBER},
        {"texture", "min_size", "8", NUMBER}, {"texture", "format", "auto", STRING},
        {"texture", "auto_colors", "16", NUMBER}, {"texture", "alpha_threshold", "24", NUMBER},
        {"texture", "opaque", "false", BOOLEAN}, {"texture", "additive", "false", BOOLEAN},
        {"model", "ratio", "1", NUMBER}, {"model", "min_tris", "64", NUMBER},
        {"model", "max_tris", "0", NUMBER}, {"model", "decimate", "cluster", STRING},
        {"model", "min_area", "0", NUMBER}, {"model", "max_shift", "0", NUMBER},
        {"model", "ground_qem", "false", BOOLEAN}, {"model", "uvs", "true", BOOLEAN},
        {"model", "normals", "false", BOOLEAN}, {"model", "vertex_colors", "true", BOOLEAN},
        {"model", "skin", "true", BOOLEAN}, {"model", "drop_damage", "false", BOOLEAN},
        {"model", "drop_vlo", "true", BOOLEAN}, {"model", "rigid_skin", "false", BOOLEAN},
        {"collision", "mode", "full", STRING}, {"collision", "face_ratio", "1", NUMBER},
        {"collision", "min_faces", "16", NUMBER},
        {"anim", "keep_every", "1", NUMBER}, {"anim", "max_frames", "0", NUMBER},
        {"anim", "drop_translation", "false", BOOLEAN},
        {"audio", "sample_rate", "11025", NUMBER}, {"audio", "format", "adpcm", STRING},
        {"audio", "max_seconds", "0", NUMBER}, {"audio", "volume", "1", NUMBER}
    };
    node *result = make(OBJECT, NULL, NULL);
    node *global = make(OBJECT, "global", NULL);
    node *base = make(OBJECT, "defaults", NULL);
    node *sections = make(OBJECT, "sections", NULL);
    if (!result || !global || !base || !sections) goto fail;
    node *source_global = get(raw, "global");
    const char *keys[] = {"texture_scale", "model_ratio", "audio_rate_scale"};
    for (int i = 0; i < 3; i++) {
        node *source = get(source_global, keys[i]);
        if (source) {
            if (!append(global, clone(source, keys[i]))) goto fail;
        } else if (!set_literal(global, keys[i], NUMBER, "1")) goto fail;
    }
    for (size_t i = 0; i < sizeof defaults / sizeof defaults[0]; i++) {
        node *handler = child(base, defaults[i].handler, OBJECT);
        if (!handler || !set_literal(handler, defaults[i].key,
                                     defaults[i].kind, defaults[i].value)) goto fail;
    }
    const char *handlers[] = {"texture", "model", "collision", "anim", "audio"};
    for (int i = 0; i < 5; i++) {
        node *dst = get(base, handlers[i]);
        node *src = get(get(raw, "defaults"), handlers[i]);
        for (size_t j = 0; src && j < src->count; j++)
            if (!set(dst, clone(src->children[j], src->children[j]->name))) goto fail;
    }
    node *anim = get(base, "anim"), *model = get(base, "model");
    const char *empty[] = {"remove", "rigid_clips"};
    for (int i = 0; i < 2; i++)
        if (!get(anim, empty[i]) && !append(anim, make(ARRAY, empty[i], NULL))) goto fail;
    if (!get(model, "drop_frames") &&
        !append(model, make(ARRAY, "drop_frames", NULL))) goto fail;
    for (size_t i = 0; i < raw->count; i++) {
        node *source = raw->children[i];
        if (source->kind == OBJECT && get(source, "kind") &&
            !append(sections, clone(source, source->name))) goto fail;
    }
    if (!append(result, global)) goto fail;
    global = NULL;
    if (!append(result, base)) goto fail;
    base = NULL;
    if (!append(result, sections)) goto fail;
    sections = NULL;
    if (!set_literal(result, "version", NUMBER, "1")) goto fail;
    return result;
fail:
    destroy(result); destroy(global); destroy(base); destroy(sections);
    return NULL;
}

static int order(const void *a, const void *b) {
    return strcmp((*(const node *const *)a)->name, (*(const node *const *)b)->name);
}

static void indent(FILE *file, int depth) {
    for (int i = 0; i < depth; i++) fputs("  ", file);
}

static int emit(FILE *file, node *item, int depth) {
    if (item->kind == ARRAY || item->kind == OBJECT) {
        if (item->kind == OBJECT) qsort(item->children, item->count,
                                        sizeof *item->children, order);
        fputc(item->kind == OBJECT ? '{' : '[', file);
        for (size_t i = 0; i < item->count; i++) {
            if (i) fputc(',', file);
            fputc('\n', file);
            indent(file, depth + 1);
            if (item->kind == OBJECT) fprintf(file, "\"%s\": ", item->children[i]->name);
            if (!emit(file, item->children[i], depth + 1)) return 0;
        }
        if (item->count) { fputc('\n', file); indent(file, depth); }
        fputc(item->kind == OBJECT ? '}' : ']', file);
    } else if (item->kind == STRING) {
        fputc('"', file);
        for (const unsigned char *p = (const unsigned char *)item->value; *p; p++) {
            if (*p == '"' || *p == '\\') { fputc('\\', file); fputc(*p, file); }
            else if (*p == '\n') fputs("\\n", file);
            else if (*p == '\r') fputs("\\r", file);
            else if (*p == '\t') fputs("\\t", file);
            else if (*p < 32) fprintf(file, "\\u%04x", *p);
            else fputc(*p, file);
        }
        fputc('"', file);
    } else if (item->kind == BOOLEAN) fputs(item->value, file);
    else {
        char *end;
        double value = strtod(item->value, &end);
        if (*end) return 0;
        fprintf(file, "%.15g", value);
        const char *float_keys[] = {"volume", "max_shift", "min_area",
            "audio_rate_scale", "model_ratio", "texture_scale", "scale"};
        for (size_t i = 0; item->name && i < sizeof float_keys / sizeof float_keys[0]; i++)
            if (!strcmp(item->name, float_keys[i]) && value >= LLONG_MIN &&
                value <= LLONG_MAX && value == (double)(long long)value)
                fputs(".0", file);
    }
    return !ferror(file);
}

int main(int argc, char **argv) {
    const char *input = "resources.toml", *output = "web/resources.json";
    for (int i = 1; i < argc; i++) {
        if (i + 1 == argc) return 2;
        if (!strcmp(argv[i], "--config")) input = argv[++i];
        else if (!strcmp(argv[i], "--output")) output = argv[++i];
        else return 2;
    }
    node *raw = make(OBJECT, NULL, NULL);
    if (!raw) return 1;
    int ok = parse_file(raw, input);
    node *result = ok ? manifest(raw) : NULL;
    if (!result) ok = 0;
    if (ok) {
        FILE *file = fopen(output, "wb");
        if (!file) ok = 0;
        else {
            ok = emit(file, result, 0) && fputc('\n', file) != EOF;
            if (fclose(file)) ok = 0;
        }
    }
    if (!ok) fprintf(stderr, "Could not export asset manifest.\n");
    destroy(result); destroy(raw);
    return ok ? 0 : 1;
}
