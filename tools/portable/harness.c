#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <process.h>
#ifndef S_ISREG
#define S_ISREG(mode) (((mode) & _S_IFMT) == _S_IFREG)
#endif
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

typedef struct {
    char platform[32], variant[32], artifact[32], assets[32], rules[64], package[32];
} Profile;

static char targets[32][32];
static size_t target_count;

static int load_targets(void) {
    FILE *file = fopen("profiles/targets.txt", "r");
    if (!file) { perror("profiles/targets.txt"); return 0; }
    char line[64];
    while (fgets(line, sizeof(line), file)) {
        size_t length = strcspn(line, "\r\n");
        if (length == 0 || length >= sizeof(targets[0]) ||
            target_count == sizeof(targets) / sizeof(targets[0])) {
            fclose(file);
            fprintf(stderr, "Invalid target list.\n");
            return 0;
        }
        line[length] = '\0';
        for (size_t i = 0; i < length; i++)
            if (!islower((unsigned char)line[i]) && !isdigit((unsigned char)line[i]) &&
                line[i] != '-') { fclose(file); return 0; }
        for (size_t i = 0; i < target_count; i++)
            if (!strcmp(targets[i], line)) { fclose(file); return 0; }
        strcpy(targets[target_count++], line);
    }
    const int valid = !ferror(file) && target_count > 0;
    fclose(file);
    return valid;
}

static int known_target(const char *name) {
    for (size_t i = 0; i < target_count; i++)
        if (!strcmp(name, targets[i])) return 1;
    return 0;
}

static int safe_field(const char *value, int allow_slash) {
    if (!*value || strstr(value, "..") || *value == '/') return 0;
    for (const char *p = value; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-' &&
            *p != '.' && (!allow_slash || *p != '/')) return 0;
    return 1;
}

static int load_profile(const char *name, Profile *profile) {
    char filename[128], line[256];
    if (!known_target(name)) return 0;
    snprintf(filename, sizeof(filename), "profiles/%s.conf", name);
    FILE *file = fopen(filename, "r");
    if (!file) { perror(filename); return 0; }
    memset(profile, 0, sizeof(*profile));
    int valid = 1;
    while (fgets(line, sizeof(line), file)) {
        if (!strchr(line, '\n') && !feof(file)) { valid = 0; break; }
        char *start = line;
        while (isspace((unsigned char)*start)) start++;
        if (*start == '#' || !*start) continue;
        char *eq = strchr(start, '=');
        if (!eq) { valid = 0; break; }
        *eq++ = '\0';
        char *end = eq + strlen(eq);
        while (end > eq && isspace((unsigned char)end[-1])) *--end = '\0';
        char *field = NULL;
        size_t capacity = 0;
        if (!strcmp(start, "platform")) { field = profile->platform; capacity = sizeof(profile->platform); }
        else if (!strcmp(start, "variant")) { field = profile->variant; capacity = sizeof(profile->variant); }
        else if (!strcmp(start, "artifact")) { field = profile->artifact; capacity = sizeof(profile->artifact); }
        else if (!strcmp(start, "assets")) { field = profile->assets; capacity = sizeof(profile->assets); }
        else if (!strcmp(start, "asset_rules")) { field = profile->rules; capacity = sizeof(profile->rules); }
        else if (!strcmp(start, "package")) { field = profile->package; capacity = sizeof(profile->package); }
        if (!field || !*eq || strlen(eq) >= capacity || *field) { valid = 0; break; }
        strcpy(field, eq);
    }
    if (ferror(file)) valid = 0;
    fclose(file);
    valid &= safe_field(profile->platform, 0) && safe_field(profile->variant, 0) &&
             safe_field(profile->artifact, 0) &&
             (!profile->rules[0] || safe_field(profile->rules, 1));
    if (!strcmp(profile->platform, "nds")) {
        const int dsi = !strcmp(profile->variant, "dsi");
        const char *extension = dsi ? ".dsi" : ".nds";
        const size_t length = strlen(profile->artifact), suffix = strlen(extension);
        valid &= (dsi || !strcmp(profile->variant, "ds")) &&
                 !strcmp(profile->assets, "convert") &&
                 !strcmp(profile->rules, "resources.toml") &&
                 !strcmp(profile->package, "sd") && length > suffix &&
                 !strcmp(profile->artifact + length - suffix, extension);
    } else if (!strcmp(profile->platform, "pc"))
        valid &= !strcmp(profile->assets, "original") && !profile->rules[0] &&
                 !strcmp(profile->package, "original") &&
                 !strcmp(profile->variant, name);
    else
        valid &= (!strcmp(profile->assets, "convert") && profile->rules[0]) ||
                 (!strcmp(profile->assets, "original") && !profile->rules[0]);
    if (!valid) fprintf(stderr, "Invalid profile: %s\n", filename);
    return valid;
}

static int run(const char *const args[]) {
#ifdef _WIN32
    int status = _spawnvp(_P_WAIT, args[0], args);
    if (status < 0) perror(args[0]);
    return status;
#else
    pid_t child = fork();
    if (child == 0) {
        execvp(args[0], (char *const *)args);
        perror(args[0]);
        _exit(127);
    }
    if (child < 0) { perror("fork"); return -1; }
    int status;
    if (waitpid(child, &status, 0) < 0) { perror("waitpid"); return -1; }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}

static void usage(void) {
    fprintf(stderr, "Usage: build/harness <list | export-web [FILE] | TARGET | assets TARGET [--source DIR] | build TARGET [--source DIR]>\n");
}

int main(int argc, char **argv) {
    if (!load_targets()) return 1;
    if (argc >= 2 && !strcmp(argv[1], "list")) {
        if (argc != 2) { usage(); return 2; }
        for (size_t i = 0; i < target_count; i++) {
            Profile p;
            if (!load_profile(targets[i], &p)) return 1;
            printf("%s: platform=%s variant=%s artifact=%s assets=%s\n",
                   targets[i], p.platform, p.variant, p.artifact, p.assets);
        }
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "export-web")) {
        if (argc > 3) { usage(); return 2; }
        const char *path = argc == 3 ? argv[2] : "web/profiles.json";
        FILE *file = fopen(path, "w");
        if (!file) { perror(path); return 1; }
        fputs("{\n", file);
        size_t exported = 0;
        for (size_t i = 0; i < target_count; i++) {
            Profile p;
            if (!load_profile(targets[i], &p)) { fclose(file); return 1; }
            if (strcmp(p.platform, "nds") && strcmp(p.platform, "pc")) continue;
            if (exported++) fputs(",\n", file);
            fprintf(file, "  \"%s\": {\"platform\": \"%s\", \"variant\": \"%s\", \"artifact\": \"%s\", \"assets\": \"%s\", \"package\": \"%s\"}",
                    targets[i], p.platform, p.variant, p.artifact, p.assets, p.package);
        }
        fputs(exported ? "\n}\n" : "}\n", file);
        if (fclose(file)) { perror(path); return 1; }
        return 0;
    }
    const int shorthand = argc >= 2 && known_target(argv[1]);
    const char *action = shorthand ? "build" : argc >= 2 ? argv[1] : "";
    const char *target = shorthand ? argv[1] : argc >= 3 ? argv[2] : "";
    const int options_start = shorthand ? 2 : 3;
    if (!known_target(target)) { usage(); return 2; }
    Profile profile;
    if (!load_profile(target, &profile)) return 1;
    const char *source = "game";
    for (int i = options_start; i < argc; i += 2) {
        if (i + 1 == argc) { usage(); return 2; }
        if (!strcmp(argv[i], "--source")) source = argv[i + 1];
        else { usage(); return 2; }
    }
    const int ds = !strcmp(profile.platform, "nds");
    if (!strcmp(action, "assets") || !strcmp(action, "build")) {
        if (!ds && strcmp(profile.platform, "pc")) {
            fprintf(stderr, "%s backend is not implemented yet. No artifact was produced.\n",
                    profile.platform);
            return 1;
        }
        char check[4096];
        struct stat original;
        {
            const char *required[] = {"models/gta3.img", "models/gta_int.img",
                                      "anim/anim.img", "data/gta.dat", "text/american.gxt"};
            const size_t count = ds ? 1 : sizeof(required) / sizeof(required[0]);
            for (size_t i = 0; i < count; i++) {
                if (snprintf(check, sizeof(check), "%s/%s", source, required[i]) >=
                    (int)sizeof(check)) {
                    fprintf(stderr, "Source path is too long.\n");
                    return 2;
                }
                if (stat(check, &original) || !S_ISREG(original.st_mode)) {
                    fprintf(stderr, "Missing original game file: %s\n", check);
                    return 1;
                }
            }
        }
        if (!ds) {
            if (!strcmp(action, "build")) {
                if (strcmp(profile.variant, "linux") &&
                    strcmp(profile.variant, "windows")) {
                    fprintf(stderr, "No PC backend for %s.\n", profile.variant);
                    return 1;
                }
                const char *const pc[] = {"make", "-f", "platform/pc/Makefile",
                                          profile.variant, NULL};
                if (run(pc)) return 1;
                printf("Built build/%s/%s (original game files required at runtime).\n",
                       target, profile.artifact);
            } else
                printf("%s uses the original game files at %s without conversion.\n",
                       target, source);
            return 0;
        }
        char source_arg[4096], asset_arg[128], rom_arg[128];
        if (snprintf(source_arg, sizeof(source_arg), "SOURCE=%s", source) >=
            (int)sizeof(source_arg)) return 2;
        snprintf(asset_arg, sizeof(asset_arg), "ASSET_OUT=build/%s/gtasads", target);
        const char *const assets[] = {"make", source_arg, asset_arg, "assets", NULL};
        if (run(assets)) return 1;
        if (!strcmp(action, "assets")) return 0;
        snprintf(rom_arg, sizeof(rom_arg), "ROM_OUT=build/%s/%s", target, profile.artifact);
        const char *build_target = !strcmp(profile.variant, "ds") ?
            "build-sd-ds" : "build-sd-dsi";
        const char *const make[] = {"make", "ASSETS=0", rom_arg, build_target, NULL};
        return run(make);
    }
    usage();
    return 2;
}
