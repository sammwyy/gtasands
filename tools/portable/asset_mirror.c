#define _POSIX_C_SOURCE 200809L

#include "asset_json.h"
#include "sha256.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

enum { MAX_ROM_SIZE = 16 * 1024 * 1024 };
static const char *release_api =
    "https://api.github.com/repos/sammwyy/gtasands/releases/latest";

static int mkdirs(const char *path) {
    char name[PATH_MAX];
    if (snprintf(name, sizeof name, "%s", path) >= (int)sizeof name) return 0;
    for (char *p = name + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(name, 0777) && errno != EEXIST) return 0;
        *p = '/';
    }
    return !mkdir(name, 0777) || errno == EEXIST;
}

static int temp_file(char *path, size_t capacity) {
    if (!mkdirs("build") || snprintf(path, capacity, "build/mirror-XXXXXX") >=
                            (int)capacity) return 0;
    int fd = mkstemp(path);
    if (fd < 0) return 0;
    return !close(fd);
}

static int curl_file(const char *url, const char *file, int api) {
    int pipes[2];
    if (pipe(pipes)) return -1;
    pid_t child = fork();
    if (child == 0) {
        dup2(pipes[1], STDOUT_FILENO);
        close(pipes[0]); close(pipes[1]);
        const char *args[] = {"curl", "-sS", "-L", "--proto", "=https",
            "--proto-redir", "=https", "--max-time", api ? "30" : "120",
            "--retry", "2", "--max-filesize", api ? "1048576" : "16777216",
            "-H", "Accept: application/vnd.github+json", "-o", file,
            "-w", "%{http_code}", url, NULL};
        execvp(args[0], (char *const *)args);
        perror("curl");
        _exit(127);
    }
    close(pipes[1]);
    char status[16] = {0};
    size_t used = 0;
    ssize_t n;
    while (used < sizeof status - 1 &&
           (n = read(pipes[0], status + used, sizeof status - 1 - used)) > 0)
        used += (size_t)n;
    close(pipes[0]);
    int result = 1;
    while (waitpid(child, &result, 0) < 0 && errno == EINTR) {}
    if (child < 0 || !WIFEXITED(result) || WEXITSTATUS(result)) return -1;
    if (used != 3 || !isdigit((unsigned char)status[0]) ||
        !isdigit((unsigned char)status[1]) || !isdigit((unsigned char)status[2]))
        return -1;
    return atoi(status);
}

static int hash_file(const char *path, char hex[65], size_t *length) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    sha256_state state;
    sha256_init(&state);
    size_t total = 0, n;
    unsigned char buffer[65536];
    while ((n = fread(buffer, 1, sizeof buffer, file)) != 0) {
        if (SIZE_MAX - total < n) { fclose(file); return 0; }
        total += n;
        sha256_update(&state, buffer, n);
    }
    int ok = !ferror(file);
    if (fclose(file)) ok = 0;
    if (!ok) return 0;
    unsigned char digest[32];
    sha256_final(&state, digest);
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    hex[64] = 0;
    if (length) *length = total;
    return 1;
}

static int field(asset_json *doc, int object, const char *key,
                 char *buffer, size_t capacity) {
    return asset_json_string(doc, asset_json_get(doc, object, key), buffer, capacity);
}

static int valid_release_url(const char *url) {
    const char *prefix = "https://github.com/sammwyy/gtasands/releases/download/";
    if (strncmp(url, prefix, strlen(prefix))) return 0;
    for (const char *p = url + strlen(prefix); *p; p++)
        if (*p < '!' || *p == '"' || *p == '\'' || *p == '\\' ||
            *p == '?' || *p == '#') return 0;
    return 1;
}

static int mirror(const char *metadata, const char *output) {
    asset_json doc;
    if (!asset_json_open(&doc, metadata)) return 0;
    int list = asset_json_get(&doc, 0, "assets");
    int ok = list >= 0, matched = 0;
    for (int i = 0; ok && i < doc.tokens[list].count; i++) {
        int item = asset_json_at(&doc, list, i);
        char name[32], digest[80], url[2048];
        if (!field(&doc, item, "name", name, sizeof name) ||
            (strcmp(name, "gtasads.nds") && strcmp(name, "gtasads.dsi")) ||
            !field(&doc, item, "digest", digest, sizeof digest) ||
            !field(&doc, item, "browser_download_url", url, sizeof url) ||
            !valid_release_url(url) || strncmp(digest, "sha256:", 7) ||
            strlen(digest) != 71) continue;
        int valid_hash = 1;
        for (int j = 7; j < 71; j++)
            if (!strchr("0123456789abcdef", digest[j])) valid_hash = 0;
        if (!valid_hash) continue;
        double id = asset_json_number(&doc, asset_json_get(&doc, item, "id"), 0);
        double size = asset_json_number(&doc, asset_json_get(&doc, item, "size"), 0);
        if (!isfinite(id) || !isfinite(size) ||
            id < 1 || id >= 9007199254740992.0 || id != (double)(unsigned long long)id ||
            size < 1 || size > MAX_ROM_SIZE || size != (double)(size_t)size) continue;
        char folder[PATH_MAX], path[PATH_MAX];
        if (snprintf(folder, sizeof folder, "%s/%.0f", output, id) >= (int)sizeof folder ||
            snprintf(path, sizeof path, "%s/%s", folder, name) >= (int)sizeof path ||
            !mkdirs(folder)) { ok = 0; break; }
        char actual_hash[65];
        size_t actual_size = 0;
        struct stat info;
        if (!lstat(path, &info)) {
            ok = S_ISREG(info.st_mode) && hash_file(path, actual_hash, &actual_size) &&
                 actual_size == (size_t)size && !strcmp(actual_hash, digest + 7);
        } else {
            char temporary[PATH_MAX];
            ok = temp_file(temporary, sizeof temporary);
            if (!ok) break;
            int status = curl_file(url, temporary, 0);
            ok = status == 200 && hash_file(temporary, actual_hash, &actual_size) &&
                 actual_size == (size_t)size && !strcmp(actual_hash, digest + 7) &&
                 !link(temporary, path);
            remove(temporary);
        }
        if (ok) { matched++; printf("Verified release ROM: %s\n", path); }
    }
    asset_json_close(&doc);
    return ok && matched > 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--hash")) {
        char hex[65];
        if (!hash_file(argv[2], hex, NULL)) return 1;
        puts(hex);
        return 0;
    }
    const char *metadata = NULL, *output = "web/roms";
    for (int i = 1; i < argc; i++) {
        if (i + 1 == argc) return 2;
        if (!strcmp(argv[i], "--metadata")) metadata = argv[++i];
        else if (!strcmp(argv[i], "--output")) output = argv[++i];
        else return 2;
    }
    char temp[PATH_MAX];
    if (!metadata) {
        if (!temp_file(temp, sizeof temp)) return 1;
        int response = curl_file(release_api, temp, 1);
        if (response == 404) {
            puts("No release yet; users can select a local code-only SD ROM.");
            remove(temp);
            return 0;
        }
        if (response != 200) {
            fprintf(stderr, "Could not check the latest release (%d).\n", response);
            remove(temp);
            return 1;
        }
        metadata = temp;
    }
    int ok = mirror(metadata, output);
    if (metadata == temp) remove(temp);
    if (!ok) fprintf(stderr, "No verified code-only ROMs found in release.\n");
    return ok ? 0 : 1;
}
