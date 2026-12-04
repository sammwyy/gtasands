#define _POSIX_C_SOURCE 200809L

#include "asset_json.h"
#include "audio_pack.h"
#include "audio_stream.h"
#include "audio_tables.h"
#include "col.h"
#include "dmdl.h"
#include "dspk.h"
#include "dsnd.h"
#include "enexbuild.h"
#include "gamefiles.h"
#include "ifp.h"
#include "img.h"
#include "mpeg_movie.h"
#include "pedbuild.h"
#include "points.h"
#include "radar.h"
#include "texture.h"
#include "vehbuild.h"
#include "worldbuild.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <utime.h>

typedef struct {
    char name[PATH_MAX];
    char actual[PATH_MAX];
    long long size;
} source_file;

typedef struct {
    source_file *items;
    size_t count, capacity;
} sources;

typedef struct {
    char *name;
    uint8_t *bytes;
    size_t length;
} memory_file;

typedef struct {
    memory_file *items;
    size_t count, capacity;
} memory_files;

typedef struct {
    char pattern[128];
    char **names;
    size_t count, capacity;
} ide_cache;

typedef struct {
    asset_json json;
    sources files;
    gamefiles game;
    ide_cache ides[8];
    size_t ide_count;
    const char *output;
    int sections, global, defaults;
    char **generated;
    size_t generated_count, generated_capacity;
    uint64_t total_bytes;
    int force;
    const char *binary;
} context;

static int safe_output_name(const char *name);

static int lower(int c) { return tolower((unsigned char)c); }
static void lowercase(char *s) {
    for (; *s; s++) *s = (char)lower(*s);
}

static int glob(const char *pattern, const char *name, int path) {
    if (!*pattern) return !*name;
    if (*pattern == '*') {
        if (path && pattern[1] == '*' && pattern[2] == '/') {
            if (glob(pattern + 3, name, path)) return 1;
            for (; *name; name++) if (*name == '/' && glob(pattern + 3, name + 1, path)) return 1;
            return 0;
        }
        while (*pattern == '*') pattern++;
        do {
            if (glob(pattern, name, path)) return 1;
        } while (*name && (!path || *name != '/') && *name++);
        return 0;
    }
    if (!*name || (path && *name == '/')) return *pattern == '/' && *name == '/' &&
        glob(pattern + 1, name + 1, path);
    if (*pattern == '?') return glob(pattern + 1, name + 1, path);
    if (*pattern == '[') {
        const char *end = strchr(pattern + 1, ']');
        if (!end) return lower(*pattern) == lower(*name) && glob(pattern + 1, name + 1, path);
        int accepted = 0;
        for (const char *p = pattern + 1; p < end; p++) {
            if (p + 2 < end && p[1] == '-') {
                accepted |= lower(*name) >= lower(*p) && lower(*name) <= lower(p[2]);
                p += 2;
            } else accepted |= lower(*p) == lower(*name);
        }
        return accepted && glob(end + 1, name + 1, path);
    }
    return lower(*pattern) == lower(*name) && glob(pattern + 1, name + 1, path);
}

static int matches(const asset_json *json, int patterns, const char *value, int path) {
    char pattern[PATH_MAX];
    if (patterns < 0) return 0;
    if (json->text[json->tokens[patterns].start] != '[')
        return asset_json_string(json, patterns, pattern, sizeof pattern) &&
               glob(pattern, value, path);
    for (int i = 0; i < json->tokens[patterns].count; i++)
        if (asset_json_string(json, asset_json_at(json, patterns, i), pattern, sizeof pattern) &&
            glob(pattern, value, path)) return 1;
    return 0;
}

static int add_source(sources *list, const char *name, const char *actual, long long size) {
    if (list->count == list->capacity) {
        size_t n = list->capacity ? list->capacity * 2 : 512;
        source_file *items = realloc(list->items, n * sizeof *items);
        if (!items) return 0;
        list->items = items; list->capacity = n;
    }
    source_file *file = &list->items[list->count++];
    if (snprintf(file->name, sizeof file->name, "%s", name) >= (int)sizeof file->name ||
        snprintf(file->actual, sizeof file->actual, "%s", actual) >= (int)sizeof file->actual)
        return 0;
    lowercase(file->name);
    file->size = size;
    return 1;
}

static int file_order(const void *a, const void *b) {
    return strcmp(((const source_file *)a)->name, ((const source_file *)b)->name);
}

static int scan(sources *list, const char *root, const char *relative, unsigned depth) {
    char directory[PATH_MAX];
    if (depth > 32 || snprintf(directory, sizeof directory, "%s/%s", root, relative) >=
        (int)sizeof directory) return 0;
    DIR *dir = opendir(directory);
    if (!dir) return 0;
    struct dirent *entry;
    int ok = 1;
    while (ok && (entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char path[PATH_MAX], actual[PATH_MAX];
        if (snprintf(path, sizeof path, "%s%s%s", relative, *relative ? "/" : "", entry->d_name) >=
            (int)sizeof path ||
            snprintf(actual, sizeof actual, "%s/%s", root, path) >= (int)sizeof actual) {
            ok = 0; break;
        }
        struct stat info;
#ifdef _WIN32
        if (stat(actual, &info)) { ok = 0; break; }
#else
        if (lstat(actual, &info)) { ok = 0; break; }
        if (S_ISLNK(info.st_mode) && (stat(actual, &info) || !S_ISREG(info.st_mode)))
            continue;
#endif
        if (S_ISDIR(info.st_mode)) ok = scan(list, root, path, depth + 1);
        else if (S_ISREG(info.st_mode)) ok = add_source(list, path, actual, info.st_size);
    }
    closedir(dir);
    return ok;
}

static source_file *find_source(const context *ctx, const char *name) {
    source_file key = {0};
    if (snprintf(key.name, sizeof key.name, "%s", name) >= (int)sizeof key.name) return NULL;
    lowercase(key.name);
    return bsearch(&key, ctx->files.items, ctx->files.count,
                   sizeof *ctx->files.items, file_order);
}

static uint8_t *read_file(const char *name, size_t *size) {
    FILE *in = fopen(name, "rb");
    if (!in || fseek(in, 0, SEEK_END)) { if (in) fclose(in); return NULL; }
    long length = ftell(in);
    if (length < 0 || fseek(in, 0, SEEK_SET)) { fclose(in); return NULL; }
    uint8_t *bytes = malloc(length ? (size_t)length : 1);
    int ok = bytes && fread(bytes, 1, (size_t)length, in) == (size_t)length;
    fclose(in);
    if (!ok) { free(bytes); return NULL; }
    *size = (size_t)length;
    return bytes;
}

static uint8_t *read_range(const char *name, uint64_t offset, size_t size) {
    FILE *in = fopen(name, "rb");
    if (!in || offset > LONG_MAX || fseek(in, (long)offset, SEEK_SET)) {
        if (in) fclose(in);
        return NULL;
    }
    uint8_t *bytes = malloc(size ? size : 1);
    int ok = bytes && fread(bytes, 1, size, in) == size;
    fclose(in);
    if (!ok) { free(bytes); return NULL; }
    return bytes;
}

static int create_dir(const char *path) {
#ifdef _WIN32
    return mkdir(path);
#else
    return mkdir(path, 0777);
#endif
}

static int same_directory(const char *a, const char *b) {
#ifdef _WIN32
    char first[PATH_MAX], second[PATH_MAX];
    return !_fullpath(first, a, sizeof first) || !_fullpath(second, b, sizeof second) ||
           !_stricmp(first, second);
#else
    struct stat first, second;
    return stat(a, &first) || stat(b, &second) ||
           (first.st_dev == second.st_dev && first.st_ino == second.st_ino);
#endif
}

static int ensure_dir(const char *path) {
    char name[PATH_MAX];
    if (snprintf(name, sizeof name, "%s", path) >= (int)sizeof name) return 0;
    for (char *p = name + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (create_dir(name) && errno != EEXIST) return 0;
        *p = '/';
    }
    return !create_dir(name) || errno == EEXIST;
}

static int record_asset(context *ctx, const char *path) {
    if (ctx->generated_count == ctx->generated_capacity) {
        size_t next = ctx->generated_capacity ? ctx->generated_capacity * 2 : 32;
        char **names = realloc(ctx->generated, next * sizeof *names);
        if (!names) return 0;
        ctx->generated = names;
        ctx->generated_capacity = next;
    }
    char *name = strdup(path);
    if (!name) return 0;
    ctx->generated[ctx->generated_count++] = name;
    return 1;
}

static int write_asset(context *ctx, const char *path, const uint8_t *bytes, size_t length) {
    if (!*path || *path == '/' || strstr(path, "..") ||
        strpbrk(path, "\\:\n\r\t")) return 0;
    char full[PATH_MAX], parent[PATH_MAX];
    if (snprintf(full, sizeof full, "%s/%s", ctx->output, path) >= (int)sizeof full ||
        snprintf(parent, sizeof parent, "%s", full) >= (int)sizeof parent) return 0;
    char *slash = strrchr(parent, '/');
    if (!slash) return 0;
    *slash = '\0';
    if (!ensure_dir(parent)) return 0;
    FILE *out = fopen(full, "wb");
    if (!out) return 0;
    int ok = fwrite(bytes, 1, length, out) == length;
    if (fclose(out)) ok = 0;
    if (!ok) remove(full);
    else {
        printf("%s: %zu bytes\n", path, length);
        ok = record_asset(ctx, path);
    }
    return ok;
}

static int copy_asset(context *ctx, const source_file *source, const char *out) {
    if (!safe_output_name(out)) return 0;
    FILE *input = fopen(source->actual, "rb");
    char target[PATH_MAX], parent[PATH_MAX];
    if (!input || snprintf(target, sizeof target, "%s/%s", ctx->output, out) >=
        (int)sizeof target || snprintf(parent, sizeof parent, "%s", target) >=
        (int)sizeof parent) { if (input) fclose(input); return 0; }
    char *slash = strrchr(parent, '/');
    if (!slash) { fclose(input); return 0; }
    *slash = '\0';
    if (!ensure_dir(parent)) { fclose(input); return 0; }
    struct stat src_info, dst_info;
    if (stat(source->actual, &src_info)) { fclose(input); return 0; }
    if (!stat(target, &dst_info) && dst_info.st_size == src_info.st_size &&
        dst_info.st_mtime >= src_info.st_mtime) {
        fclose(input);
        return record_asset(ctx, out);
    }
    FILE *output = fopen(target, "wb");
    if (!output) { fclose(input); return 0; }
    uint8_t buffer[65536];
    size_t n;
    int ok = 1;
    while ((n = fread(buffer, 1, sizeof buffer, input)) != 0)
        if (fwrite(buffer, 1, n, output) != n) { ok = 0; break; }
    if (ferror(input)) ok = 0;
    if (fclose(input) || fclose(output)) ok = 0;
    if (!ok) remove(target);
    else {
        struct utimbuf times = {src_info.st_atime, src_info.st_mtime};
        if (utime(target, &times)) ok = 0;
        else printf("copy %s\n", out);
    }
    if (ok) ok = record_asset(ctx, out);
    return ok;
}

static int section(context *ctx, const char *name) {
    return asset_json_get(&ctx->json, ctx->sections, name);
}

static int field(context *ctx, int node, const char *key) {
    return asset_json_get(&ctx->json, node, key);
}

static double number(context *ctx, int node, const char *key, double fallback) {
    return asset_json_number(&ctx->json, field(ctx, node, key), fallback);
}

static int boolean(context *ctx, int node, const char *key, int fallback) {
    return asset_json_bool(&ctx->json, field(ctx, node, key), fallback);
}

static int string(context *ctx, int node, const char *key, char *out, size_t capacity) {
    return asset_json_string(&ctx->json, field(ctx, node, key), out, capacity);
}

static int ide_contains(context *ctx, int pattern_token, const char *entry) {
    char pattern[128], line[512];
    if (!asset_json_string(&ctx->json, pattern_token, pattern, sizeof pattern)) return 0;
    ide_cache *cache = NULL;
    for (size_t i = 0; i < ctx->ide_count; i++)
        if (!strcmp(ctx->ides[i].pattern, pattern)) cache = &ctx->ides[i];
    if (!cache) {
        if (ctx->ide_count == sizeof ctx->ides / sizeof ctx->ides[0]) return 0;
        cache = &ctx->ides[ctx->ide_count++];
        snprintf(cache->pattern, sizeof cache->pattern, "%s", pattern);
        for (size_t i = 0; i < ctx->files.count; i++) {
            source_file *source = &ctx->files.items[i];
            if (!glob(pattern, source->name, 1)) continue;
            FILE *file = fopen(source->actual, "rb");
            if (!file) continue;
            while (fgets(line, sizeof line, file)) {
                char *s = line;
                while (isspace((unsigned char)*s)) s++;
                if (!isdigit((unsigned char)*s)) continue;
                char *comma = strchr(s, ',');
                if (!comma) continue;
                char *first = comma + 1, *second = strchr(first, ',');
                if (!second) continue;
                *second++ = 0;
                char *third = strchr(second, ',');
                if (third) *third = 0;
                char *values[] = {first, second};
                for (int k = 0; k < 2; k++) {
                    char *value = values[k];
                    while (isspace((unsigned char)*value)) value++;
                    char *end = value + strlen(value);
                    while (end > value && isspace((unsigned char)end[-1])) *--end = 0;
                    if (!*value || strlen(value) > 95) continue;
                    if (cache->count == cache->capacity) {
                        size_t n = cache->capacity ? cache->capacity * 2 : 256;
                        char **names = realloc(cache->names, n * sizeof *names);
                        if (!names) { fclose(file); return 0; }
                        cache->names = names; cache->capacity = n;
                    }
                    char label[128];
                    snprintf(label, sizeof label, "%s.%s", value, k ? "txd" : "dff");
                    lowercase(label);
                    cache->names[cache->count] = strdup(label);
                    if (!cache->names[cache->count++]) { fclose(file); return 0; }
                }
            }
            fclose(file);
        }
    }
    const char *base = strrchr(entry, '/');
    base = base ? base + 1 : entry;
    for (size_t i = 0; i < cache->count; i++)
        if (!strcasecmp(cache->names[i], base)) return 1;
    return 0;
}

static int rule_matches(context *ctx, int rule, const char *entry) {
    int pattern = field(ctx, rule, "match");
    if (pattern >= 0 && !matches(&ctx->json, pattern, entry, 0)) return 0;
    int ide = field(ctx, rule, "match_ide");
    return ide < 0 || ide_contains(ctx, ide, entry);
}

static int removed(context *ctx, int sec, const char *entry) {
    int removal = field(ctx, sec, "remove");
    int excluded = matches(&ctx->json, removal, entry, 0);
    int keep = field(ctx, sec, "keep");
    if (keep >= 0 && !matches(&ctx->json, keep, entry, 0)) excluded = 1;
    int rules = field(ctx, sec, "rule");
    if (rules >= 0) for (int i = 0; i < ctx->json.tokens[rules].count; i++) {
        int rule = asset_json_at(&ctx->json, rules, i);
        int flag = field(ctx, rule, "remove");
        if (flag >= 0 && rule_matches(ctx, rule, entry) &&
            field(ctx, rule, "match_texture") < 0)
            excluded = asset_json_bool(&ctx->json, flag, excluded);
    }
    return excluded;
}

static int setting(context *ctx, int sec, const char *handler, const char *entry,
                   const char *key) {
    int value = field(ctx, field(ctx, ctx->defaults, handler), key);
    int override = field(ctx, field(ctx, sec, handler), key);
    if (override >= 0) value = override;
    int rules = field(ctx, sec, "rule");
    if (rules >= 0) for (int i = 0; i < ctx->json.tokens[rules].count; i++) {
        int rule = asset_json_at(&ctx->json, rules, i);
        if (field(ctx, rule, "match_texture") >= 0 ||
            !rule_matches(ctx, rule, entry)) continue;
        override = field(ctx, field(ctx, rule, handler), key);
        if (override >= 0) value = override;
    }
    return value;
}

static double setting_number(context *ctx, int sec, const char *handler,
                             const char *entry, const char *key, double fallback) {
    return asset_json_number(&ctx->json, setting(ctx, sec, handler, entry, key), fallback);
}

static int setting_bool(context *ctx, int sec, const char *handler,
                         const char *entry, const char *key, int fallback) {
    return asset_json_bool(&ctx->json, setting(ctx, sec, handler, entry, key), fallback);
}

static int setting_string(context *ctx, int sec, const char *handler,
                          const char *entry, const char *key, char *out, size_t cap) {
    return asset_json_string(&ctx->json, setting(ctx, sec, handler, entry, key), out, cap);
}

static int strings(context *ctx, int token, const char ***result, size_t *count) {
    if (token < 0 || ctx->json.text[ctx->json.tokens[token].start] != '[') {
        *result = NULL; *count = 0;
        return 1;
    }
    *count = (size_t)ctx->json.tokens[token].count;
    const char **items = calloc(*count ? *count : 1, sizeof *items);
    if (!items) return 0;
    for (size_t i = 0; i < *count; i++) {
        char value[PATH_MAX];
        if (!asset_json_string(&ctx->json, asset_json_at(&ctx->json, token, (int)i),
                               value, sizeof value)) goto fail;
        items[i] = strdup(value);
        if (!items[i]) goto fail;
    }
    *result = items;
    return 1;
fail:
    for (size_t i = 0; i < *count; i++) free((void *)items[i]);
    free((void *)items);
    return 0;
}

static void free_strings(const char *const *items, size_t count) {
    for (size_t i = 0; i < count; i++) free((void *)items[i]);
    free((void *)items);
}

static uint16_t dimension(uint16_t source, double scale, unsigned min, unsigned max) {
    unsigned scaled = (unsigned)(source * scale), power = 1;
    while (power <= scaled / 2 && power < 1024) power *= 2;
    if (power > max) power = max;
    if (power < min) power = min;
    return (uint16_t)power;
}

static int convert(context *ctx, int sec, const char *entry, const uint8_t *raw,
                   size_t size, uint8_t **out, size_t *length) {
    const char *ext = strrchr(entry, '.');
    if (!ext || (strcasecmp(ext, ".txd") && strcasecmp(ext, ".dff") &&
                 strcasecmp(ext, ".col") && strcasecmp(ext, ".ifp"))) {
        *out = malloc(size ? size : 1);
        if (!*out) return 0;
        memcpy(*out, raw, size);
        *length = size;
        return 1;
    }
    if (!strcasecmp(ext, ".dff")) {
        dmdl_options opts = {0};
        opts.ratio = setting_number(ctx, sec, "model", entry, "ratio", 1) *
                     number(ctx, ctx->global, "model_ratio", 1);
        if (opts.ratio > 1) opts.ratio = 1;
        opts.min_area = setting_number(ctx, sec, "model", entry, "min_area", 0);
        opts.max_shift = setting_number(ctx, sec, "model", entry, "max_shift", 0);
        opts.min_tris = (uint32_t)setting_number(ctx, sec, "model", entry, "min_tris", 64);
        opts.max_tris = (uint32_t)setting_number(ctx, sec, "model", entry, "max_tris", 0);
        opts.uvs = setting_bool(ctx, sec, "model", entry, "uvs", 1);
        opts.normals = setting_bool(ctx, sec, "model", entry, "normals", 0);
        opts.colors = setting_bool(ctx, sec, "model", entry, "vertex_colors", 1);
        opts.skin = setting_bool(ctx, sec, "model", entry, "skin", 1);
        opts.drop_damage = setting_bool(ctx, sec, "model", entry, "drop_damage", 1);
        opts.drop_vlo = setting_bool(ctx, sec, "model", entry, "drop_vlo", 1);
        opts.ground_qem = setting_bool(ctx, sec, "model", entry, "ground_qem", 0);
        opts.rigid_skin = setting_bool(ctx, sec, "model", entry, "rigid_skin", 0);
        char method[32];
        if (setting_string(ctx, sec, "model", entry, "decimate", method, sizeof method))
            opts.decimate = !strcmp(method, "qem") ? 1 : !strcmp(method, "wedge") ? 2 : 0;
        const char **drops = NULL;
        if (!strings(ctx, setting(ctx, sec, "model", entry, "drop_frames"),
                     &drops, &opts.drop_count)) return 0;
        opts.drop_frames = drops;
        uint32_t in, after;
        int ok = dmdl_convert(raw, size, &opts, out, length, &in, &after);
        free_strings(opts.drop_frames, opts.drop_count);
        return ok;
    }
    if (!strcasecmp(ext, ".col")) {
        char mode[32] = {0};
        setting_string(ctx, sec, "collision", entry, "mode", mode, sizeof mode);
        double ratio = setting_number(ctx, sec, "collision", entry, "face_ratio", 1) *
                       number(ctx, ctx->global, "model_ratio", 1);
        uint32_t before, after;
        return col_convert(raw, size, !strcmp(mode, "bounds") ? 1 :
                           !strcmp(mode, "simple") ? 2 : 0, ratio,
                           (uint32_t)setting_number(ctx, sec, "collision", entry, "min_faces", 16),
                           out, length, &before, &after);
    }
    if (!strcasecmp(ext, ".ifp")) {
        ifp_options opts = {0};
        opts.keep_every = (uint32_t)setting_number(ctx, sec, "anim", entry, "keep_every", 1);
        opts.max_frames = (uint32_t)setting_number(ctx, sec, "anim", entry, "max_frames", 0);
        opts.drop_translation = setting_bool(ctx, sec, "anim", entry, "drop_translation", 0);
        const char **remove = NULL, **rigid = NULL;
        if (!strings(ctx, setting(ctx, sec, "anim", entry, "remove"), &remove,
                     &opts.remove_count)) return 0;
        opts.remove = remove;
        if (!strings(ctx, setting(ctx, sec, "anim", entry, "rigid_clips"), &rigid,
                     &opts.rigid_count)) { free_strings(opts.remove, opts.remove_count); return 0; }
        opts.rigid_clips = rigid;
        uint32_t before, after;
        int ok = ifp_convert(raw, size, &opts, out, length, &before, &after);
        free_strings(opts.remove, opts.remove_count);
        free_strings(opts.rigid_clips, opts.rigid_count);
        return ok;
    }
    texture_info *info = NULL;
    size_t count = 0;
    if (!texture_inspect(raw, size, &info, &count)) return 0;
    texture_target *targets = calloc(count ? count : 1, sizeof *targets);
    if (!targets) { free(info); return 0; }
    double scale = setting_number(ctx, sec, "texture", entry, "scale", 1) *
                   number(ctx, ctx->global, "texture_scale", 1);
    unsigned min = (unsigned)setting_number(ctx, sec, "texture", entry, "min_size", 8);
    unsigned max = (unsigned)setting_number(ctx, sec, "texture", entry, "max_size", 256);
    int colors = (int)setting_number(ctx, sec, "texture", entry, "auto_colors", 16);
    int threshold = (int)setting_number(ctx, sec, "texture", entry, "alpha_threshold", 24);
    int opaque = setting_bool(ctx, sec, "texture", entry, "opaque", 0);
    int additive = setting_bool(ctx, sec, "texture", entry, "additive", 0);
    char format[32] = "auto";
    setting_string(ctx, sec, "texture", entry, "format", format, sizeof format);
    for (size_t i = 0; i < count; i++) {
        double tex_scale = scale;
        unsigned tex_max = max, tex_min = min;
        int tex_colors = colors, tex_threshold = threshold;
        int tex_opaque = opaque, tex_additive = additive;
        char tex_format[32];
        snprintf(tex_format, sizeof tex_format, "%s", format);
        int rules = field(ctx, sec, "rule");
        if (rules >= 0) for (int j = 0; j < ctx->json.tokens[rules].count; j++) {
            int rule = asset_json_at(&ctx->json, rules, j);
            int match = field(ctx, rule, "match_texture");
            if (match < 0 || !rule_matches(ctx, rule, entry) ||
                !matches(&ctx->json, match, info[i].name, 0)) continue;
            int config = field(ctx, rule, "texture");
            tex_scale = number(ctx, config, "scale", tex_scale);
            tex_max = (unsigned)number(ctx, config, "max_size", tex_max);
            tex_min = (unsigned)number(ctx, config, "min_size", tex_min);
            tex_colors = (int)number(ctx, config, "auto_colors", tex_colors);
            tex_threshold = (int)number(ctx, config, "alpha_threshold", tex_threshold);
            tex_opaque = boolean(ctx, config, "opaque", tex_opaque);
            tex_additive = boolean(ctx, config, "additive", tex_additive);
            string(ctx, config, "format", tex_format, sizeof tex_format);
        }
        int fmt = !strcmp(tex_format, "a3i5") ? 1 : !strcmp(tex_format, "pal4") ? 2 :
                  !strcmp(tex_format, "pal16") ? 3 : !strcmp(tex_format, "pal256") ? 4 :
                  !strcmp(tex_format, "a5i3") ? 6 : !strcmp(tex_format, "direct") ? 7 : 0;
        targets[i] = (texture_target){dimension(info[i].width, tex_scale, tex_min, tex_max),
            dimension(info[i].height, tex_scale, tex_min, tex_max),
            {fmt, (uint8_t)tex_threshold, (uint16_t)tex_colors,
             (uint8_t)tex_opaque, (uint8_t)tex_additive}};
    }
    int ok = texture_convert_txd(raw, size, targets, count, out, length);
    free(info); free(targets);
    return ok;
}

static int add_memory(memory_files *files, const char *name, uint8_t *data, size_t length) {
    if (files->count == files->capacity) {
        size_t n = files->capacity ? files->capacity * 2 : 256;
        memory_file *items = realloc(files->items, n * sizeof *items);
        if (!items) return 0;
        files->items = items; files->capacity = n;
    }
    char *label = strdup(name);
    if (!label) return 0;
    files->items[files->count++] = (memory_file){label, data, length};
    return 1;
}

static void free_memory(memory_files *files) {
    for (size_t i = 0; i < files->count; i++) {
        free(files->items[i].name);
        free(files->items[i].bytes);
    }
    free(files->items);
    *files = (memory_files){0};
}

static int read_memory(void *ctx, void *source, uint32_t offset, void *buffer, size_t length) {
    (void)ctx;
    memory_file *file = source;
    if (offset > file->length || length > file->length - offset) return 0;
    memcpy(buffer, file->bytes + offset, length);
    return 1;
}

static int write_memory(void *ctx, const void *data, size_t length) {
    return fwrite(data, 1, length, ctx) == length;
}

static int pack_memory(context *ctx, const char *output, memory_files *files) {
    dspk_entry *entries = calloc(files->count ? files->count : 1, sizeof *entries);
    if (!entries) return 0;
    for (size_t i = 0; i < files->count; i++) {
        if (files->items[i].length > UINT32_MAX) { free(entries); return 0; }
        entries[i] = (dspk_entry){files->items[i].name,
            (uint32_t)files->items[i].length, &files->items[i]};
    }
    char dest[PATH_MAX], parent[PATH_MAX];
    int ok = snprintf(dest, sizeof dest, "%s/%s", ctx->output, output) < (int)sizeof dest &&
             snprintf(parent, sizeof parent, "%s", dest) < (int)sizeof parent;
    if (ok) {
        char *slash = strrchr(parent, '/');
        if (!slash) ok = 0;
        else { *slash = 0; ok = ensure_dir(parent); }
    }
    FILE *file = ok ? fopen(dest, "wb") : NULL;
    ok = file && dspk_write(entries, files->count, read_memory, write_memory, file);
    if (file && fclose(file)) ok = 0;
    if (!ok) remove(dest);
    if (ok) {
        printf("%s: %zu entries\n", output, files->count);
        ok = record_asset(ctx, output);
    }
    free(entries);
    return ok;
}

typedef struct {
    img_entry *items;
    size_t count;
} img_index;

static int open_img(const char *path, img_index *index) {
    uint8_t *head = read_range(path, 0, 8);
    size_t need = 0;
    int ok = head && img_index_size(head, 8, &need);
    free(head);
    if (!ok || need > 16 * 1024 * 1024) return 0;
    uint8_t *bytes = read_range(path, 0, need);
    ok = bytes && img_parse_index(bytes, need, &index->items, &index->count);
    free(bytes);
    return ok;
}

static int convert_img(context *ctx, int sec, const char *section_name) {
    char src[PATH_MAX], out[PATH_MAX];
    if (!string(ctx, sec, "src", src, sizeof src) ||
        !string(ctx, sec, "out", out, sizeof out)) return 0;
    source_file *archive = find_source(ctx, src);
    if (!archive) { fprintf(stderr, "Missing IMG: %s\n", src); return 0; }
    img_index index = {0};
    if (!open_img(archive->actual, &index)) return 0;
    memory_files converted = {0};
    int ok = 1;
    for (size_t i = 0; ok && i < index.count; i++) {
        img_entry *entry = &index.items[i];
        if (removed(ctx, sec, entry->name)) continue;
        uint8_t *raw = read_range(archive->actual, entry->offset, entry->size);
        uint8_t *result = NULL;
        size_t size = 0;
        ok = raw && convert(ctx, sec, entry->name, raw, entry->size, &result, &size);
        free(raw);
        if (ok) {
            ok = add_memory(&converted, entry->name, result, size);
            if (!ok) free(result);
        } else fprintf(stderr, "%s: failed converting %s\n", section_name, entry->name);
        if (i % 1000 == 0) printf("%s: %zu/%zu entries\n", section_name, i + 1, index.count);
    }
    if (ok) ok = pack_memory(ctx, out, &converted);
    img_free(index.items);
    free_memory(&converted);
    return ok;
}

static int convert_data(context *ctx, const char *name, int sec) {
    uint8_t *bytes = NULL;
    size_t size = 0;
    int ok = 0;
    char out[128];
    if (!string(ctx, sec, "out", out, sizeof out)) return 0;
    if (!strcmp(name, "world")) {
        if (!gamefiles_init_archives(&ctx->game)) return 0;
        worldbuild_options opts = {
            .context = &ctx->game, .file = gamefiles_read_file,
            .range = gamefiles_read_range,
            .sector = (uint16_t)number(ctx, sec, "sector", 50),
            .keep_lods = boolean(ctx, sec, "lods", 1)
        };
        int bounds = field(ctx, sec, "bounds");
        if (bounds >= 0 && ctx->json.tokens[bounds].count == 4) {
            opts.use_bounds = 1;
            for (int i = 0; i < 4; i++)
                opts.bounds[i] = asset_json_number(&ctx->json,
                    asset_json_at(&ctx->json, bounds, i), 0);
        }
        worldbuild_stats stats = {0};
        ok = worldbuild_convert(&opts, &bytes, &size, &stats);
    } else if (!strcmp(name, "peds")) {
        pedbuild_options opts = {.context = &ctx->game, .file = gamefiles_read_file,
                                .bounds = {-3000, -3000, 3000, 3000}};
        int bounds = field(ctx, sec, "bounds");
        if (bounds < 0) bounds = field(ctx, section(ctx, "world"), "bounds");
        if (bounds >= 0 && ctx->json.tokens[bounds].count == 4)
            for (int i = 0; i < 4; i++)
                opts.bounds[i] = asset_json_number(&ctx->json,
                    asset_json_at(&ctx->json, bounds, i), opts.bounds[i]);
        pedbuild_stats stats = {0};
        ok = pedbuild_convert(&opts, &bytes, &size, &stats);
    } else if (!strcmp(name, "vehicles")) {
        vehbuild_options opts = {&ctx->game, gamefiles_read_file};
        vehbuild_stats stats = {0};
        ok = vehbuild_convert(&opts, &bytes, &size, &stats);
    } else if (!strcmp(name, "entry_exits") || !strcmp(name, "map_points")) {
        enexbuild_options opts = {&ctx->game, gamefiles_read_file};
        enexbuild_stats stats = {0};
        uint8_t *entrances = NULL;
        size_t entrance_size = 0;
        ok = enexbuild_convert(&opts, &entrances, &entrance_size, &stats);
        if (ok && !strcmp(name, "map_points")) {
            ok = points_from_denx(entrances, entrance_size, &bytes, &size);
            free(entrances);
        } else { bytes = entrances; size = entrance_size; }
    }
    if (ok) ok = write_asset(ctx, out, bytes, size);
    free(bytes);
    return ok;
}

static int convert_radar(context *ctx, int sec) {
    char src[PATH_MAX], out[PATH_MAX];
    if (!string(ctx, sec, "src", src, sizeof src) ||
        !string(ctx, sec, "out", out, sizeof out)) return 0;
    source_file *file = find_source(ctx, src);
    if (!file) return 0;
    img_index index = {0};
    if (!open_img(file->actual, &index)) return 0;
    unsigned grid = (unsigned)number(ctx, sec, "grid", 12);
    if (!grid || grid > 256) { img_free(index.items); return 0; }
    size_t count = (size_t)grid * grid;
    size_t header = 24 + ((count + 3) & ~3u), mip = header + count * 8192;
    size_t length = mip + count * 2048;
    uint8_t *result = calloc(length, 1);
    int ok = result != NULL;
    if (ok) {
        memcpy(result, "DSRT", 4);
        unsigned values[] = {1, (unsigned)count, grid, 64, 32, 0};
        for (int i = 0; i < 6; i++) {
            result[4 + i * 2] = (uint8_t)values[i];
            result[5 + i * 2] = (uint8_t)(values[i] >> 8);
        }
        for (int i = 0; i < 4; i++) {
            result[16 + i] = (uint8_t)(header >> (i * 8));
            result[20 + i] = (uint8_t)(mip >> (i * 8));
        }
        for (size_t i = 0; i < index.count; i++) {
            const img_entry *entry = &index.items[i];
            unsigned tile;
            char tail;
            if (sscanf(entry->name, "radar%u.txd%c", &tile, &tail) != 1 || tile >= count)
                continue;
            uint8_t *raw = read_range(file->actual, entry->offset, entry->size);
            uint8_t *data = NULL; size_t n = 0;
            if (!raw || !radar_convert(raw, entry->size, &data, &n) || n != 10240) {
                fprintf(stderr, "Failed converting radar tile %u from %s\n", tile, src);
                ok = 0;
            } else {
                result[24 + tile] = 1;
                memcpy(result + header + tile * 8192, data, 8192);
                memcpy(result + mip + tile * 2048, data + 8192, 2048);
            }
            free(raw); free(data);
            if (!ok) break;
        }
        if (ok) ok = write_asset(ctx, out, result, length);
    }
    free(result); img_free(index.items);
    return ok;
}

static int convert_movies(context *ctx, int sec) {
    int sources = field(ctx, sec, "src");
    if (sources < 0) return 0;
    for (int i = 0; i < ctx->json.tokens[sources].count; i++) {
        char name[PATH_MAX], dest[PATH_MAX];
        if (!asset_json_string(&ctx->json, asset_json_at(&ctx->json, sources, i),
                               name, sizeof name)) return 0;
        source_file *file = find_source(ctx, name);
        if (!file) return 0;
        snprintf(dest, sizeof dest, "%s", file->name);
        char *dot = strrchr(dest, '.');
        if (!dot || (size_t)(dot - dest) + 6 > sizeof dest) return 0;
        strcpy(dot, ".dvid");
        size_t n = 0, output_size = 0;
        uint8_t *raw = read_file(file->actual, &n), *out = NULL;
        uint32_t frames = 0;
        int ok = raw && mpeg_movie_convert(raw, n,
            (uint16_t)number(ctx, sec, "fps", 10),
            (uint32_t)number(ctx, sec, "audio_rate", 22050),
            &out, &output_size, &frames);
        free(raw);
        if (ok) ok = write_asset(ctx, dest, out, output_size);
        free(out);
        if (!ok) return 0;
    }
    return 1;
}

static int loose_entry(context *ctx, int sec, const char *path, const uint8_t *raw,
                       size_t length, memory_files *pack, int copied,
                       const source_file *source) {
    int src = field(ctx, sec, "src");
    if (!matches(&ctx->json, src, path, 1)) return 1;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (removed(ctx, sec, path) || matches(&ctx->json, field(ctx, sec, "remove"), base, 0))
        return 1;
    char output[PATH_MAX], prefix[PATH_MAX] = "";
    int keep = boolean(ctx, sec, "keep_paths", 1);
    string(ctx, sec, "out", prefix, sizeof prefix);
    const char *suffix = keep ? path : base;
    if (snprintf(output, sizeof output, "%s%s%s", prefix, *prefix ? "/" : "", suffix) >=
        (int)sizeof output) return 0;
    if (copied) {
        if (source) return copy_asset(ctx, source, output);
        return write_asset(ctx, output, raw, length);
    }
    uint8_t *result = NULL;
    size_t size = 0;
    if (!convert(ctx, sec, path, raw, length, &result, &size)) {
        fprintf(stderr, "Failed converting %s\n", path);
        return 0;
    }
    if (pack) {
        int ok = add_memory(pack, base, result, size);
        if (!ok) free(result);
        return ok;
    }
    int ok = write_asset(ctx, output, result, size);
    free(result);
    return ok;
}

static int convert_loose(context *ctx, int sec) {
    char packname[PATH_MAX];
    int pack = string(ctx, sec, "pack", packname, sizeof packname);
    int copied = asset_json_equal(&ctx->json, field(ctx, sec, "kind"), "copy");
    memory_files outputs = {0};
    int ok = 1;
    for (size_t i = 0; ok && i < ctx->files.count; i++) {
        source_file *source = &ctx->files.items[i];
        int src = field(ctx, sec, "src");
        if (!matches(&ctx->json, src, source->name, 1)) continue;
        if (copied) ok = loose_entry(ctx, sec, source->name, NULL, 0, NULL, 1, source);
        else {
            size_t size = 0;
            uint8_t *raw = read_file(source->actual, &size);
            ok = raw && loose_entry(ctx, sec, source->name, raw, size,
                                    pack ? &outputs : NULL, 0, source);
            free(raw);
        }
    }
    char archive_name[PATH_MAX], extract_to[PATH_MAX];
    if (ok && string(ctx, sec, "from_img", archive_name, sizeof archive_name) &&
        find_source(ctx, archive_name)) {
        source_file *archive = find_source(ctx, archive_name);
        img_index index = {0};
        if (ok) ok = open_img(archive->actual, &index);
        if (!string(ctx, sec, "extract_to", extract_to, sizeof extract_to))
            snprintf(extract_to, sizeof extract_to, "anim/cuts");
        int names = field(ctx, sec, "names");
        int suffixes = field(ctx, sec, "suffixes");
        for (size_t i = 0; ok && i < index.count; i++) {
            const img_entry *e = &index.items[i];
            const char *dot = strrchr(e->name, '.');
            if (!dot || strchr(e->name, '/') || strchr(e->name, '\\')) continue;
            char stem[64], path[PATH_MAX];
            size_t len = (size_t)(dot - e->name);
            if (len >= sizeof stem) continue;
            memcpy(stem, e->name, len); stem[len] = 0;
            lowercase(stem);
            if (!matches(&ctx->json, names, stem, 0) ||
                (suffixes >= 0 && !matches(&ctx->json, suffixes, dot, 0))) continue;
            if (snprintf(path, sizeof path, "%s/%s", extract_to, e->name) >=
                (int)sizeof path) { ok = 0; break; }
            lowercase(path);
            if (find_source(ctx, path)) continue;
            uint8_t *raw = read_range(archive->actual, e->offset, e->size);
            if (!raw) { ok = 0; break; }
            ok = loose_entry(ctx, sec, path, raw, e->size,
                             pack ? &outputs : NULL, copied, NULL);
            free(raw);
        }
        img_free(index.items);
    }
    if (ok && pack && !outputs.count) {
        fprintf(stderr, "No source files matched packed asset %s\n", packname);
        ok = 0;
    }
    if (ok && pack) ok = pack_memory(ctx, packname, &outputs);
    free_memory(&outputs);
    return ok;
}

static int audio_format(context *ctx, int sec, const char *name) {
    char format[32] = "adpcm";
    setting_string(ctx, sec, "audio", name, "format", format, sizeof format);
    return !strcmp(format, "pcm8") ? 0 : !strcmp(format, "pcm16") ? 1 : 2;
}

typedef struct {
    dsfx_entry *items;
    size_t count, capacity;
} bank_group;

typedef struct {
    dsst_entry *items;
    size_t count, capacity;
} stream_group;

static int add_bank(bank_group *group, uint16_t id, uint8_t *bytes, size_t length) {
    if (group->count == group->capacity) {
        size_t n = group->capacity ? group->capacity * 2 : 32;
        dsfx_entry *items = realloc(group->items, n * sizeof *items);
        if (!items) return 0;
        group->items = items; group->capacity = n;
    }
    group->items[group->count++] = (dsfx_entry){id, bytes, length};
    return 1;
}

static int add_stream(stream_group *group, uint32_t id, uint8_t *bytes, size_t length) {
    if (group->count == group->capacity) {
        size_t n = group->capacity ? group->capacity * 2 : 16;
        dsst_entry *items = realloc(group->items, n * sizeof *items);
        if (!items) return 0;
        group->items = items; group->capacity = n;
    }
    group->items[group->count++] = (dsst_entry){id, bytes, length};
    return 1;
}

static int convert_audio(context *ctx, int sec, int streams, int radio) {
    char names_path[PATH_MAX], lookup_path[PATH_MAX];
    const char *folder = radio ? "radio_config" : "config";
    snprintf(names_path, sizeof names_path, "audio/%s/%s",
             folder, streams ? "strmpaks.dat" : "pakfiles.dat");
    snprintf(lookup_path, sizeof lookup_path, "audio/%s/%s",
             folder, streams ? "traklkup.dat" : "banklkup.dat");
    source_file *source_names = find_source(ctx, names_path);
    source_file *source_lookup = find_source(ctx, lookup_path);
    if (!source_names || !source_lookup) return 0;
    size_t names_size = 0, lookup_size = 0;
    uint8_t *raw_names = read_file(source_names->actual, &names_size);
    uint8_t *raw_lookup = read_file(source_lookup->actual, &lookup_size);
    audio_table_name *names = NULL;
    audio_table_lookup *lookup = NULL;
    size_t count = 0, name_count = 0;
    int ok = raw_names && raw_lookup &&
        audio_table_names(raw_names, names_size, streams ? 16 : 52, &names, &name_count) &&
        audio_table_entries(raw_lookup, lookup_size, &lookup, &count);
    free(raw_names); free(raw_lookup);
    if (!ok) { free(names); free(lookup); return 0; }
    bank_group *banks = !streams ? calloc(name_count ? name_count : 1, sizeof *banks) : NULL;
    stream_group *tracks = streams ? calloc(name_count ? name_count : 1, sizeof *tracks) : NULL;
    dsbl_entry *bank_lookup = !streams ? calloc(count ? count : 1, sizeof *bank_lookup) : NULL;
    if ((streams && !tracks) || (!streams && (!banks || !bank_lookup))) ok = 0;
    if (bank_lookup)
        for (size_t i = 0; i < count; i++) bank_lookup[i].pack = 255;
    for (size_t i = 0; ok && i < count; i++) {
        audio_table_lookup *entry = &lookup[i];
        if (entry->pack >= name_count || !*names[entry->pack].name) continue;
        char packname[64], path[PATH_MAX];
        snprintf(packname, sizeof packname, "%s", names[entry->pack].name);
        lowercase(packname);
        if (removed(ctx, sec, packname)) continue;
        snprintf(path, sizeof path, "audio/%s/%s", streams ? "streams" : "sfx", packname);
        int ids = setting(ctx, sec, "audio", packname, "track_ids");
        if (ids >= 0) {
            int found = 0;
            for (int j = 0; j < ctx->json.tokens[ids].count; j++)
                if (asset_json_number(&ctx->json, asset_json_at(&ctx->json, ids, j),
                                      -1) == (double)i) found = 1;
            if (!found) continue;
        }
        source_file *source = find_source(ctx, path);
        if (!source) {
            if (ids >= 0) {
                fprintf(stderr, "Missing selected audio pack: %s\n", path);
                ok = 0; break;
            }
            continue;
        }
        int limit = (int)setting_number(ctx, sec, "audio", packname, "max_tracks", 0);
        if (limit && streams && tracks[entry->pack].count >= (size_t)limit) continue;
        uint64_t offset = entry->offset;
        if (streams && !strcmp(packname, "cutscene")) {
            uint64_t start = offset > 32768 ? offset - 32768 : 0, expected = offset;
            size_t length = (size_t)(expected - start) + 32768 + 0x1f84 + 4;
            if (start + length > (uint64_t)source->size) length =
                (size_t)((uint64_t)source->size - start);
            uint8_t *window = read_range(source->actual, start, length);
            if (!window || !audio_aligned_offset(window, length, start, expected, &offset)) {
                fprintf(stderr, "Could not align CUTSCENE track %zu at %llu.\n",
                        i, (unsigned long long)expected);
                free(window); ok = 0; break;
            }
            free(window);
        }
        if (offset >= (uint64_t)source->size) {
            if (ids >= 0) {
                fprintf(stderr, "Selected audio offset is beyond %s: %zu\n", path, i);
                ok = 0; break;
            }
            continue;
        }
        size_t bytes = (size_t)entry->size + (streams ? 0x1f84 : 0x12c4);
        if ((uint64_t)bytes > (uint64_t)source->size - offset)
            bytes = (size_t)((uint64_t)source->size - offset);
        uint8_t *raw = read_range(source->actual, offset, bytes), *result = NULL;
        size_t result_size = 0;
        if (!raw) { ok = 0; break; }
        uint32_t rate = (uint32_t)(setting_number(ctx, sec, "audio", packname,
                "sample_rate", 11025) *
                number(ctx, ctx->global, "audio_rate_scale", 1));
        double volume = setting_number(ctx, sec, "audio", packname, "volume", 1);
        double maximum = setting_number(ctx, sec, "audio", packname, "max_seconds", 0);
        if (streams) {
            ok = audio_stream_convert(raw, bytes, (uint32_t)offset, (uint32_t)(offset >> 32),
                    rate, (uint8_t)audio_format(ctx, sec, packname),
                    boolean(ctx, field(ctx, sec, "audio"), "seekable", 0),
                    volume, maximum, &result, &result_size);
        } else {
            dsnd_options opts = {.sample_rate = rate,
                .format = (uint8_t)audio_format(ctx, sec, packname),
                .volume = volume, .max_seconds = maximum, .loop = -1};
            uint16_t sounds = 0;
            ok = dsbk_convert(raw, bytes, &opts, &result, &result_size, &sounds);
        }
        free(raw);
        if (!ok) {
            fprintf(stderr, "Failed audio entry %s/%zu\n", packname, i);
            break;
        }
        if (streams)
            ok = add_stream(&tracks[entry->pack], (uint32_t)i, result, result_size);
        else {
            bank_lookup[i] = (dsbl_entry){(uint8_t)entry->pack,
                                          (uint16_t)banks[entry->pack].count};
            ok = add_bank(&banks[entry->pack], (uint16_t)i, result, result_size);
        }
        if (!ok) free(result);
    }
    for (size_t i = 0; ok && i < name_count; i++) {
        size_t n = streams ? tracks[i].count : banks[i].count;
        if (!n) continue;
        uint8_t *out = NULL;
        size_t length = 0;
        ok = streams ? dsst_pack(tracks[i].items, n, radio, &out, &length) :
                       dsfx_pack(banks[i].items, n, &out, &length);
        char path[PATH_MAX];
        snprintf(path, sizeof path, "audio/%s/%s.%s", streams ? "streams" : "sfx",
                 names[i].name, streams ? "dsst" : "dsfx");
        lowercase(path);
        if (ok) ok = write_asset(ctx, path, out, length);
        free(out);
    }
    if (ok && !streams) {
        const char **labels = calloc(name_count ? name_count : 1, sizeof *labels);
        if (!labels) ok = 0;
        else {
            for (size_t i = 0; i < name_count; i++) labels[i] = names[i].name;
            uint8_t *out = NULL; size_t length = 0;
            ok = dsbl_pack(labels, name_count, bank_lookup, count, &out, &length);
            if (ok) ok = write_asset(ctx, "audio/sfx/banks.dsbl", out, length);
            free(out); free(labels);
        }
    }
    for (size_t i = 0; i < name_count; i++) {
        if (banks) {
            for (size_t j = 0; j < banks[i].count; j++) free((void *)banks[i].items[j].data);
            free(banks[i].items);
        }
        if (tracks) {
            for (size_t j = 0; j < tracks[i].count; j++) free((void *)tracks[i].items[j].data);
            free(tracks[i].items);
        }
    }
    free(banks); free(tracks); free(bank_lookup); free(names); free(lookup);
    return ok;
}

static uint64_t hash_bytes(uint64_t hash, const void *data, size_t size) {
    const uint8_t *bytes = data;
    for (size_t i = 0; i < size; i++) hash = (hash ^ bytes[i]) * UINT64_C(0x100000001b3);
    return hash;
}

static uint64_t hash_string(uint64_t hash, const char *text) {
    return hash_bytes(hash, text, strlen(text) + 1);
}

static uint64_t fingerprint(context *ctx, const char *name, const char *binary) {
    uint64_t hash = hash_bytes(UINT64_C(0xcbf29ce484222325),
                               ctx->json.text, strlen(ctx->json.text));
    hash = hash_string(hash, name);
    hash = hash_string(hash, ctx->game.root);
    struct stat info;
    if (!stat(binary, &info)) {
        hash = hash_bytes(hash, &info.st_size, sizeof info.st_size);
        hash = hash_bytes(hash, &info.st_mtime, sizeof info.st_mtime);
#ifndef _WIN32
        hash = hash_bytes(hash, &info.st_mtim.tv_nsec, sizeof info.st_mtim.tv_nsec);
#endif
    }
    for (size_t i = 0; i < ctx->files.count; i++) {
        source_file *file = &ctx->files.items[i];
        if (stat(file->actual, &info)) return 0;
        hash = hash_string(hash, file->name);
        hash = hash_bytes(hash, &info.st_size, sizeof info.st_size);
        hash = hash_bytes(hash, &info.st_mtime, sizeof info.st_mtime);
#ifndef _WIN32
        hash = hash_bytes(hash, &info.st_mtim.tv_nsec, sizeof info.st_mtim.tv_nsec);
#endif
    }
    return hash;
}

static int cache_filename(const context *ctx, const char *name, char *path,
                          size_t length) {
    uint64_t hash = hash_string(UINT64_C(0xcbf29ce484222325), ctx->output);
    for (const char *p = name; *p; p++)
        if (!islower((unsigned char)*p) && !isdigit((unsigned char)*p) &&
            *p != '_') return 0;
    return snprintf(path, length, "build/assets_cache_native/%016llx/%s.txt",
                    (unsigned long long)hash, name) < (int)length;
}

static int safe_output_name(const char *name) {
    if (!*name || *name == '/' || strpbrk(name, "\\:\n\r\t")) return 0;
    const char *part = name;
    for (const char *p = name;; p++) {
        if (*p && *p != '/') continue;
        if (p == part || (p - part == 1 && part[0] == '.') ||
            (p - part == 2 && part[0] == '.' && part[1] == '.')) return 0;
        if (!*p) break;
        part = p + 1;
    }
    return 1;
}

static int output_size(context *ctx, const char *name, uint64_t *size) {
    char path[PATH_MAX];
    struct stat info;
    if (!safe_output_name(name) ||
        snprintf(path, sizeof path, "%s/%s", ctx->output, name) >= (int)sizeof path ||
        stat(path, &info) || !S_ISREG(info.st_mode)) return 0;
    *size = (uint64_t)info.st_size;
    return 1;
}

static int cache_hit(context *ctx, const char *name, uint64_t signature) {
    char path[PATH_MAX];
    if (!cache_filename(ctx, name, path, sizeof path)) return 0;
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    unsigned long long stored = 0;
    int ok = fscanf(file, "%llx\n", &stored) == 1 && stored == signature;
    uint64_t bytes = 0;
    char line[PATH_MAX + 48];
    int count = 0;
    while (ok && fgets(line, sizeof line, file)) {
        char *tab = strchr(line, '\t');
        char *end = strchr(line, '\n');
        if (!tab || !end || end[1]) { ok = 0; break; }
        *tab++ = '\0';
        *end = '\0';
        errno = 0;
        char *tail;
        unsigned long long expected = strtoull(line, &tail, 10);
        uint64_t actual;
        if (errno || *tail || !output_size(ctx, tab, &actual) ||
            actual != expected || UINT64_MAX - bytes < actual) { ok = 0; break; }
        bytes += actual;
        count++;
    }
    if (ferror(file)) ok = 0;
    fclose(file);
    if (ok && count) {
        ctx->total_bytes += bytes;
        printf("%s: cached (%d files)\n", name, count);
    }
    return ok && count;
}

static int cache_save(context *ctx, const char *name, uint64_t signature) {
    char path[PATH_MAX], parent[PATH_MAX], temporary[PATH_MAX];
    if (!cache_filename(ctx, name, path, sizeof path) ||
        snprintf(parent, sizeof parent, "%s", path) >= (int)sizeof parent ||
        snprintf(temporary, sizeof temporary, "%s.tmp", path) >= (int)sizeof temporary)
        return 0;
    char *slash = strrchr(parent, '/');
    if (!slash) return 0;
    *slash = '\0';
    if (!ensure_dir(parent)) return 0;
    FILE *file = fopen(temporary, "w");
    if (!file) return 0;
    int ok = fprintf(file, "%016llx\n", (unsigned long long)signature) > 0;
    for (size_t i = 0; ok && i < ctx->generated_count; i++) {
        uint64_t size;
        ok = output_size(ctx, ctx->generated[i], &size) &&
             fprintf(file, "%llu\t%s\n", (unsigned long long)size,
                     ctx->generated[i]) > 0;
        if (ok) ctx->total_bytes += size;
    }
    if (fclose(file)) ok = 0;
    if (ok) ok = !rename(temporary, path);
    if (!ok) remove(temporary);
    return ok;
}

static int dispatch(context *ctx, const char *name) {
    int sec = section(ctx, name);
    char kind[32] = {0};
    if (sec < 0 || !string(ctx, sec, "kind", kind, sizeof kind) ||
        !boolean(ctx, sec, "enabled", 1)) {
        fprintf(stderr, "Unknown or disabled asset section: %s\n", name);
        return 0;
    }
    uint64_t signature = fingerprint(ctx, name, ctx->binary);
    if (signature && !ctx->force && cache_hit(ctx, name, signature)) return 1;
    for (size_t i = 0; i < ctx->generated_count; i++) free(ctx->generated[i]);
    ctx->generated_count = 0;
    printf("Converting %s\n", name);
    int ok = 0;
    if (!strcmp(kind, "img")) ok = convert_img(ctx, sec, name);
    else if (!strcmp(kind, "world") || !strcmp(kind, "vehicles") ||
        !strcmp(kind, "peds") || !strcmp(kind, "entry_exits") ||
        !strcmp(kind, "points")) ok = convert_data(ctx, name, sec);
    else if (!strcmp(kind, "radar")) ok = convert_radar(ctx, sec);
    else if (!strcmp(kind, "files") || !strcmp(kind, "copy"))
        ok = convert_loose(ctx, sec);
    else if (!strcmp(kind, "sfx")) ok = convert_audio(ctx, sec, 0, 0);
    else if (!strcmp(kind, "streams"))
        ok = convert_audio(ctx, sec, 1, !strcmp(name, "radio_streams"));
    else if (!strcmp(kind, "intro")) ok = convert_movies(ctx, sec);
    else fprintf(stderr, "Unknown asset kind: %s\n", kind);
    if (ok && !ctx->generated_count) {
        fprintf(stderr, "No assets produced by section: %s\n", name);
        ok = 0;
    }
    return ok && signature && cache_save(ctx, name, signature);
}

static double budget_mb(void) {
    FILE *file = fopen("resources.toml", "r");
    if (!file) return 0;
    char line[512];
    int global = 0;
    double budget = 0;
    while (fgets(line, sizeof line, file)) {
        char *text = line;
        while (isspace((unsigned char)*text)) text++;
        if (*text == '[') global = !strncmp(text, "[global]", 8);
        else if (global && !strncmp(text, "budget_mb", 9) &&
                 (isspace((unsigned char)text[9]) || text[9] == '=')) {
            char *eq = strchr(text, '=');
            if (eq) {
                char *end;
                budget = strtod(eq + 1, &end);
                if (end == eq + 1 || budget <= 0 || budget > 1024) budget = 0;
            }
            break;
        }
    }
    fclose(file);
    return budget;
}

static int section_name(context *ctx, int index, char *name, size_t length) {
    if (index < 0 || index >= ctx->json.tokens[ctx->sections].count) return 0;
    int cursor = ctx->sections + 1;
    while (index--) cursor = ctx->json.tokens[cursor + 1].next;
    return asset_json_string(&ctx->json, cursor, name, length);
}

static int stage(context *ctx, const char *selected) {
    unsigned char *wanted = calloc(ctx->files.count ? ctx->files.count : 1, 1);
    if (!wanted) return 0;
    int total = ctx->json.tokens[ctx->sections].count;
    int ok = 1, matched = !selected;
    for (int i = 0; ok && i < total; i++) {
        char name[128];
        if (!section_name(ctx, i, name, sizeof name)) { ok = 0; break; }
        int sec = section(ctx, name);
        if (selected ? strcmp(name, selected) :
            !boolean(ctx, sec, "enabled", 1) || boolean(ctx, sec, "sd_only", 0))
            continue;
        matched = 1;
        char kind[32] = {0}, src[PATH_MAX] = {0}, from_img[PATH_MAX] = {0};
        if (sec < 0 || !string(ctx, sec, "kind", kind, sizeof kind)) { ok = 0; break; }
        string(ctx, sec, "src", src, sizeof src);
        string(ctx, sec, "from_img", from_img, sizeof from_img);
        for (size_t j = 0; j < ctx->files.count; j++) {
            source_file *file = &ctx->files.items[j];
            const char *path = file->name;
            int relevant = *src && !strcasecmp(path, src);
            if (*from_img && !strcasecmp(path, from_img)) relevant = 1;
            if (!strcmp(kind, "world") || !strcmp(kind, "peds") ||
                !strcmp(kind, "vehicles") || !strcmp(kind, "entry_exits") ||
                !strcmp(kind, "points")) {
                const char *ext = strrchr(path, '.');
                relevant |= !strncmp(path, "data/", 5) && ext &&
                    (!strcmp(ext, ".dat") || !strcmp(ext, ".ide") ||
                     !strcmp(ext, ".ipl") || !strcmp(ext, ".zon") ||
                     !strcmp(ext, ".scm") || !strcmp(ext, ".cfg"));
                if (!strcmp(kind, "world"))
                    relevant |= !strcmp(path, "models/gta3.img") ||
                                !strcmp(path, "models/gta_int.img");
            }
            if (!strcmp(kind, "copy") || !strcmp(kind, "files") ||
                !strcmp(kind, "intro"))
                relevant |= matches(&ctx->json, field(ctx, sec, "src"), path, 1) &&
                    !matches(&ctx->json, field(ctx, sec, "remove"), path, 1);
            if (!strcmp(kind, "sfx") || !strcmp(kind, "streams")) {
                relevant |= !strncmp(path, "audio/config/", 13) &&
                    strlen(path) >= 4 && !strcmp(path + strlen(path) - 4, ".dat");
                char config[PATH_MAX];
                if (string(ctx, sec, "lookup_dir", config, sizeof config))
                    relevant |= !strncmp(path, "audio/", 6) &&
                        !strncmp(path + 6, config, strlen(config)) &&
                        strlen(path) >= 4 &&
                        !strcmp(path + strlen(path) - 4, ".dat");
                const char *prefix = !strcmp(kind, "sfx") ? "audio/sfx/" : "audio/streams/";
                if (!strncmp(path, prefix, strlen(prefix)))
                    relevant |= !removed(ctx, sec, path + strlen(prefix));
            }
            wanted[j] |= relevant;
        }
    }
    for (size_t j = 0; ok && j < ctx->files.count; j++)
        if (wanted[j]) ok = copy_asset(ctx, &ctx->files.items[j],
                                      ctx->files.items[j].name);
    if (ok && selected && !strcmp(selected, "radio_streams")) {
        const char *names[] = {"strmpaks.dat", "traklkup.dat"};
        for (size_t j = 0; j < sizeof names / sizeof names[0]; j++) {
            char original[128], alternate[128];
            snprintf(original, sizeof original, "audio/config/%s", names[j]);
            snprintf(alternate, sizeof alternate, "audio/radio_config/%s", names[j]);
            if (find_source(ctx, alternate)) continue;
            source_file *source = find_source(ctx, original);
            if (!source || !copy_asset(ctx, source, alternate)) { ok = 0; break; }
        }
    }
    for (int i = 0; ok && i < total; i++) {
        char name[128];
        if (!section_name(ctx, i, name, sizeof name)) { ok = 0; break; }
        int sec = section(ctx, name);
        if (selected ? strcmp(name, selected) :
            !boolean(ctx, sec, "enabled", 1) || boolean(ctx, sec, "sd_only", 0))
            continue;
        char from_img[PATH_MAX], extract_to[PATH_MAX];
        if (!string(ctx, sec, "from_img", from_img, sizeof from_img)) continue;
        source_file *archive = find_source(ctx, from_img);
        if (!archive) continue;
        img_index index = {0};
        if (!open_img(archive->actual, &index)) { ok = 0; break; }
        if (!string(ctx, sec, "extract_to", extract_to, sizeof extract_to))
            snprintf(extract_to, sizeof extract_to, "anim/cuts");
        int names = field(ctx, sec, "names"), suffixes = field(ctx, sec, "suffixes");
        for (size_t j = 0; ok && j < index.count; j++) {
            img_entry *entry = &index.items[j];
            const char *dot = strrchr(entry->name, '.');
            if (!dot || strchr(entry->name, '/') || strchr(entry->name, '\\')) continue;
            char stem[32], path[PATH_MAX];
            size_t n = (size_t)(dot - entry->name);
            if (n >= sizeof stem) continue;
            memcpy(stem, entry->name, n); stem[n] = 0;
            lowercase(stem);
            if (!matches(&ctx->json, names, stem, 0) ||
                (suffixes >= 0 && !matches(&ctx->json, suffixes, dot, 0))) continue;
            if (snprintf(path, sizeof path, "%s/%s", extract_to, entry->name) >=
                (int)sizeof path) { ok = 0; break; }
            lowercase(path);
            source_file *loose = find_source(ctx, path);
            struct stat archive_info, loose_info;
            if (loose && !stat(loose->actual, &loose_info) &&
                !stat(archive->actual, &archive_info) &&
                loose_info.st_mtime >= archive_info.st_mtime) continue;
            char target[PATH_MAX];
            if (snprintf(target, sizeof target, "%s/%s", ctx->output, path) >=
                (int)sizeof target) { ok = 0; break; }
            struct stat target_info;
            if (!stat(target, &target_info) && !stat(archive->actual, &archive_info) &&
                target_info.st_mtime >= archive_info.st_mtime) continue;
            uint8_t *raw = read_range(archive->actual, entry->offset, entry->size);
            ok = raw && write_asset(ctx, path, raw, entry->size);
            free(raw);
        }
        img_free(index.items);
    }
    free(wanted);
    if (!matched) fprintf(stderr, "Unknown section: %s\n", selected);
    return ok && matched;
}

int main(int argc, char **argv) {
    const char *source = "game", *output = "nitrofs", *selected = NULL;
    int sync = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "sync") && i == 1) { sync = 1; continue; }
        if (!strcmp(argv[i], "--force")) { continue; }
        if (i + 1 == argc) {
            fprintf(stderr, "Usage: asset_build [sync] --source GTA --output DIR [--section NAME]\n");
            return 2;
        }
        if (!strcmp(argv[i], "--source")) source = argv[++i];
        else if (!strcmp(argv[i], "--output")) output = argv[++i];
        else if (!strcmp(argv[i], "--section") && !selected) selected = argv[++i];
        else { fprintf(stderr, "Unknown option: %s\n", argv[i]); return 2; }
    }
    context *ctx = calloc(1, sizeof *ctx);
    if (!ctx) return 1;
    ctx->binary = argv[0];
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--force")) ctx->force = 1;
    ctx->output = output;
    int ok = asset_json_open(&ctx->json, "web/resources.json") &&
             gamefiles_init(&ctx->game, source) &&
             scan(&ctx->files, source, "", 0) &&
             ensure_dir(output);
    if (ok && same_directory(source, output)) {
        fprintf(stderr, "Source and output directories must differ.\n");
        ok = 0;
    }
    if (ok) {
        qsort(ctx->files.items, ctx->files.count, sizeof *ctx->files.items, file_order);
        for (size_t i = 1; i < ctx->files.count; i++)
            if (!strcmp(ctx->files.items[i - 1].name, ctx->files.items[i].name))
                ok = 0;
    }
    if (!ok) fprintf(stderr, "Cannot open manifest, original game files or output directory.\n");
    if (ok) {
        ctx->sections = asset_json_get(&ctx->json, 0, "sections");
        ctx->defaults = asset_json_get(&ctx->json, 0, "defaults");
        ctx->global = asset_json_get(&ctx->json, 0, "global");
        ok = ctx->sections >= 0 && ctx->defaults >= 0 && ctx->global >= 0;
    }
    if (ok && sync) ok = stage(ctx, selected);
    else if (ok && selected) ok = dispatch(ctx, selected);
    else if (ok) {
        for (int i = 0; ok && i < ctx->json.tokens[ctx->sections].count; i++) {
            char name[128];
            if (!section_name(ctx, i, name, sizeof name)) { ok = 0; break; }
            int sec = section(ctx, name);
            if (boolean(ctx, sec, "enabled", 1) &&
                !boolean(ctx, sec, "sd_only", 0))
                ok = dispatch(ctx, name);
        }
        if (ok) {
            double budget = budget_mb();
            if (budget <= 0) ok = 0;
            else if ((double)ctx->total_bytes > budget * 1048576.0) {
                fprintf(stderr, "Assets exceed %.0f MiB budget: %.1f MiB\n",
                        budget, ctx->total_bytes / 1048576.0);
                ok = 0;
            } else printf("Total: %.1f MiB / %.0f MiB budget\n",
                          ctx->total_bytes / 1048576.0, budget);
        }
        if (ok) {
            char stamp[PATH_MAX];
            if (snprintf(stamp, sizeof stamp, "%s/.stamp", output) < (int)sizeof stamp) {
                FILE *file = fopen(stamp, "wb");
                ok = file != NULL;
                if (file && fclose(file)) ok = 0;
            } else ok = 0;
        }
    }
    if (!ok) fprintf(stderr, "Native asset conversion failed.\n");
    for (size_t i = 0; i < ctx->generated_count; i++) free(ctx->generated[i]);
    free(ctx->generated);
    for (size_t i = 0; i < ctx->ide_count; i++) {
        for (size_t j = 0; j < ctx->ides[i].count; j++) free(ctx->ides[i].names[j]);
        free(ctx->ides[i].names);
    }
    free(ctx->files.items);
    asset_json_close(&ctx->json);
    free(ctx);
    return ok ? 0 : 1;
}
