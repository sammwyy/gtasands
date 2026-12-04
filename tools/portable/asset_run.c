#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utime.h>

static pid_t emulator_pid;

static void forward_interrupt(int signal_number) {
    (void)signal_number;
    if (emulator_pid > 0) kill(-emulator_pid, SIGINT);
}

static int join(char *out, size_t length, const char *a, const char *b) {
    return snprintf(out, length, "%s/%s", a, b) < (int)length;
}

static int directory(const char *path) {
    char name[PATH_MAX];
    if (snprintf(name, sizeof name, "%s", path) >= (int)sizeof name) return 0;
    for (char *p = name + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(name, 0777) && errno != EEXIST) return 0;
        *p = '/';
    }
    return !mkdir(name, 0777) || errno == EEXIST;
}

static int file_exists(const char *path) {
    struct stat info;
    return !stat(path, &info) && S_ISREG(info.st_mode);
}

static int copy_if_newer(const char *from, const char *to) {
    struct stat src, dst;
    if (stat(from, &src) || !S_ISREG(src.st_mode)) return 0;
    if (!stat(to, &dst) && dst.st_mtime >= src.st_mtime && dst.st_size == src.st_size)
        return 1;
    char parent[PATH_MAX];
    if (snprintf(parent, sizeof parent, "%s", to) >= (int)sizeof parent) return 0;
    char *slash = strrchr(parent, '/');
    if (!slash) return 0;
    *slash = 0;
    if (!directory(parent)) return 0;
    FILE *source = fopen(from, "rb");
    if (!source) return 0;
    FILE *target = fopen(to, "wb");
    if (!target) { fclose(source); return 0; }
    unsigned char buffer[65536];
    size_t size;
    int ok = 1;
    while ((size = fread(buffer, 1, sizeof buffer, source)) != 0)
        if (fwrite(buffer, 1, size, target) != size) { ok = 0; break; }
    if (ferror(source)) ok = 0;
    if (fclose(source) || fclose(target)) ok = 0;
    if (!ok) { remove(to); return 0; }
    struct utimbuf times = {src.st_atime, src.st_mtime};
    return !utime(to, &times);
}

static int copy_tree(const char *from, const char *to, unsigned depth) {
    if (depth > 32 || !directory(to)) return 0;
    DIR *source = opendir(from);
    if (!source) return 0;
    struct dirent *entry;
    int ok = 1;
    while (ok && (entry = readdir(source))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char src[PATH_MAX], dst[PATH_MAX];
        if (!join(src, sizeof src, from, entry->d_name) ||
            !join(dst, sizeof dst, to, entry->d_name)) { ok = 0; break; }
        struct stat info;
        if (lstat(src, &info)) { ok = 0; break; }
        if (S_ISDIR(info.st_mode)) ok = copy_tree(src, dst, depth + 1);
        else if (S_ISREG(info.st_mode)) ok = copy_if_newer(src, dst);
    }
    closedir(source);
    return ok;
}

static char *read_config(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return strdup("");
    if (fseek(file, 0, SEEK_END)) { fclose(file); return NULL; }
    long size = ftell(file);
    if (size < 0 || size > 1024 * 1024 || fseek(file, 0, SEEK_SET)) {
        fclose(file); return NULL;
    }
    char *data = malloc((size_t)size + 1);
    if (!data) { fclose(file); return NULL; }
    if (fread(data, 1, (size_t)size, file) != (size_t)size) {
        free(data); fclose(file); return NULL;
    }
    data[size] = 0;
    fclose(file);
    return data;
}

static int section_line(const char *line, const char *section) {
    while (*line == ' ' || *line == '\t') line++;
    return *line == '[' && !strncmp(line + 1, section, strlen(section)) &&
           line[1 + strlen(section)] == ']';
}

static int key_line(const char *line, const char *key) {
    while (*line == ' ' || *line == '\t') line++;
    size_t length = strlen(key);
    if (strncmp(line, key, length)) return 0;
    line += length;
    while (*line == ' ' || *line == '\t') line++;
    return *line == '=';
}

static int config_value(const char *config, const char *section, const char *key,
                        char *result, size_t length) {
    int inside = 0;
    const char *line = config;
    while (*line) {
        const char *end = strchr(line, '\n');
        if (!end) end = line + strlen(line);
        if (section_line(line, section)) inside = 1;
        else if (*line == '[') inside = 0;
        else if (inside && key_line(line, key)) {
            const char *eq = memchr(line, '=', (size_t)(end - line));
            const char *first = eq ? strpbrk(eq, "\"'") : NULL;
            if (first && first < end) {
                const char *last = memchr(first + 1, *first, (size_t)(end - first - 1));
                if (last && (size_t)(last - first) < length) {
                    memcpy(result, first + 1, (size_t)(last - first - 1));
                    result[last - first - 1] = 0;
                    return 1;
                }
            }
        }
        line = *end ? end + 1 : end;
    }
    return 0;
}

static char *set_value(const char *config, const char *section, const char *key,
                       const char *value) {
    size_t n = strlen(config) + strlen(section) + strlen(key) + strlen(value) + 96;
    char *result = malloc(n);
    if (!result) return NULL;
    size_t at = 0;
    int inside = 0, found = 0, replaced = 0;
    for (const char *line = config; *line;) {
        const char *end = strchr(line, '\n');
        if (!end) end = line + strlen(line);
        if (section_line(line, section)) { inside = found = 1; }
        else if (*line == '[') {
            if (inside && !replaced)
                at += (size_t)snprintf(result + at, n - at, "%s = %s\n", key, value);
            inside = 0;
        }
        if (inside && key_line(line, key)) {
            at += (size_t)snprintf(result + at, n - at, "%s = %s\n", key, value);
            replaced = 1;
        } else {
            size_t size = (size_t)(end - line) + !!*end;
            memcpy(result + at, line, size);
            at += size;
        }
        line = *end ? end + 1 : end;
    }
    if (inside && !replaced)
        at += (size_t)snprintf(result + at, n - at, "%s = %s\n", key, value);
    if (!found)
        at += (size_t)snprintf(result + at, n - at, "\n[%s]\n%s = %s\n",
                              section, key, value);
    result[at] = 0;
    return result;
}

static int update(char **config, const char *section, const char *key,
                  const char *value) {
    char *next = set_value(*config, section, key, value);
    if (!next) return 0;
    free(*config);
    *config = next;
    return 1;
}

static int quoted(char *buffer, size_t capacity, const char *path) {
    if (strchr(path, '"') || strchr(path, '\n') || strchr(path, '\\')) return 0;
    return snprintf(buffer, capacity, "\"%s\"", path) < (int)capacity;
}

static int set_path(char **config, const char *section, const char *key,
                    const char *path) {
    char value[PATH_MAX + 4];
    return quoted(value, sizeof value, path) && update(config, section, key, value);
}

static int write_config(const char *path, const char *settings) {
    char parent[PATH_MAX];
    if (snprintf(parent, sizeof parent, "%s", path) >= (int)sizeof parent) return 0;
    char *slash = strrchr(parent, '/');
    if (!slash) return 0;
    *slash = 0;
    if (!directory(parent)) return 0;
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    int ok = fputs(settings, file) >= 0;
    if (fclose(file)) ok = 0;
    return ok;
}

static int prepare(const char *root, const char *mode, const char *storage,
                   const char *rom, char *profile, char *alias) {
    const char *home = getenv("HOME"), *config_env = getenv("MELONDS_CONFIG");
    char config_path[PATH_MAX], firmware[PATH_MAX], local[PATH_MAX];
    if (!home && !config_env) return 0;
    if (!config_env) {
        if (snprintf(config_path, sizeof config_path,
                     "%s/.config/melonDS/melonDS.toml", home) >= (int)sizeof config_path)
            return 0;
    } else if (snprintf(config_path, sizeof config_path, "%s", config_env) >=
               (int)sizeof config_path) return 0;
    char *settings = read_config(config_path);
    if (!settings) return 0;
    const char *suffix = getenv("GTASADS_PROFILE");
    for (const char *p = suffix ? suffix : ""; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') {
            fprintf(stderr, "Invalid GTASADS_PROFILE suffix.\n");
            free(settings);
            return 0;
        }
    int ok = snprintf(profile, PATH_MAX, "%s/build/emulator/%s-%s%s", root, mode,
                      storage, suffix ? suffix : "") < PATH_MAX &&
             join(firmware, sizeof firmware, root, "build/emulator/firmware");
    if (ok && !strcmp(mode, "dsi")) {
        const char *keys[] = {"BIOS9Path", "BIOS7Path", "FirmwarePath", "NANDPath"};
        const char *names[] = {"biosdsi9.bin", "biosdsi7.bin", "dsifirmware.bin", "dsinand.bin"};
        for (int i = 0; ok && i < 4; i++) {
            char candidate[PATH_MAX], resolved[PATH_MAX];
            int configured = config_value(settings, "DSi", keys[i],
                                          candidate, sizeof candidate) &&
                             file_exists(candidate);
            if (!configured && (!join(candidate, sizeof candidate, firmware, names[i]) ||
                                !file_exists(candidate))) {
                fprintf(stderr, "DSi mode requires your own %s.\n", names[i]);
                ok = 0; break;
            }
            if (!realpath(candidate, resolved)) { ok = 0; break; }
            if (i >= 2) {
                const char *dest = i == 2 ? "firmware.bin" : "nand.bin";
                if (!join(local, sizeof local, profile, dest) ||
                    (!file_exists(local) && !copy_if_newer(resolved, local)) ||
                    !set_path(&settings, "DSi", keys[i], local)) ok = 0;
            } else ok = set_path(&settings, "DSi", keys[i], resolved);
        }
    }
    if (ok) {
        const char *keys[] = {"BIOS9Path", "BIOS7Path", "FirmwarePath"};
        const char *names[] = {"biosnds9.bin", "biosnds7.bin", "dsfirmware.bin"};
        char files[3][PATH_MAX];
        int all = 1;
        for (int i = 0; i < 3; i++) {
            if (!join(files[i], sizeof files[i], firmware, names[i]) ||
                !file_exists(files[i])) all = 0;
        }
        if (all) for (int i = 0; ok && i < 3; i++) {
            if (i == 2) {
                ok = join(local, sizeof local, profile, "dsfirmware.bin") &&
                     copy_if_newer(files[i], local) &&
                     set_path(&settings, "DS", keys[i], local);
            } else ok = set_path(&settings, "DS", keys[i], files[i]);
        }
        ok &= update(&settings, "Emu", "ExternalBIOSEnable",
                     !strcmp(mode, "dsi") || all ? "true" : "false");
        ok &= update(&settings, "Emu", "ConsoleType",
                     !strcmp(mode, "dsi") ? "1" : "0");
    }
    char sd[PATH_MAX], asset_dir[PATH_MAX], image[PATH_MAX];
    if (ok) ok = join(sd, sizeof sd, profile, "sd-root") && directory(sd);
    if (ok && !strcmp(storage, "sd")) {
        const char *source = getenv("GTASADS_ASSET_SOURCE");
        char fallback[PATH_MAX];
        if (!source) {
            if (!join(fallback, sizeof fallback, root, "build/gtasads")) ok = 0;
            source = fallback;
        }
        if (ok) ok = join(asset_dir, sizeof asset_dir, sd, "gtasads") &&
                     copy_tree(source, asset_dir, 0);
    }
    if (ok) {
        ok &= update(&settings, "DLDI", "Enable",
                     !strcmp(storage, "sd") ? "true" : "false");
        ok &= update(&settings, "DLDI", "FolderSync",
                     !strcmp(storage, "sd") ? "true" : "false");
        ok &= set_path(&settings, "DLDI", "FolderPath", sd);
        ok &= join(image, sizeof image, profile, "dldi.bin") &&
              set_path(&settings, "DLDI", "ImagePath", image);
        ok &= update(&settings, "DSi.SD", "Enable",
                     !strcmp(mode, "dsi") ? "true" : "false");
        ok &= update(&settings, "DSi.SD", "FolderSync",
                     !strcmp(mode, "dsi") ? "true" : "false");
        ok &= set_path(&settings, "DSi.SD", "FolderPath", sd);
        ok &= join(image, sizeof image, profile, "dsisd.bin") &&
              set_path(&settings, "DSi.SD", "ImagePath", image);
        ok &= join(local, sizeof local, profile, "melonDS/melonDS.toml") &&
              write_config(local, settings);
    }
    if (ok && !strcmp(mode, "dsi")) {
        struct stat info;
        ok = join(alias, PATH_MAX, profile, "gtasads.nds");
        if (ok && !lstat(alias, &info)) {
            char existing[PATH_MAX], resolved[PATH_MAX];
            ssize_t length = readlink(alias, existing, sizeof existing - 1);
            if (length < 0) ok = 0;
            else {
                existing[length] = 0;
                ok = realpath(existing, resolved) && !strcmp(resolved, rom);
            }
        } else if (ok) ok = !symlink(rom, alias);
    }
    free(settings);
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 3 || argc > 4 ||
        (strcmp(argv[1], "ds") && strcmp(argv[1], "dsi")) ||
        (strcmp(argv[2], "sd") && strcmp(argv[2], "rom"))) {
        fprintf(stderr, "Usage: asset_run ds|dsi rom|sd [EMULATOR]\n");
        return 2;
    }
    const char *emulator = argc == 4 ? argv[3] : "melonds";
    char root[PATH_MAX], profile[PATH_MAX], rom[PATH_MAX], alias[PATH_MAX];
    if (!getcwd(root, sizeof root)) return 1;
    const char *override = getenv("GTASADS_ROM");
    const char *extension = !strcmp(argv[1], "dsi") ? "dsi" : "nds";
    char filename[64];
    snprintf(filename, sizeof filename, "build/%sgtasads.%s",
             !strcmp(argv[2], "rom") ? "fat-" : "", extension);
    const char *source_rom = override ? override : filename;
    if (!realpath(source_rom, rom) ||
        !prepare(root, argv[1], argv[2], rom, profile, alias)) {
        fprintf(stderr, "Could not prepare melonDS profile or ROM.\n");
        return 1;
    }
    emulator_pid = fork();
    if (emulator_pid < 0) return 1;
    if (emulator_pid == 0) {
        setsid();
        setenv("XDG_CONFIG_HOME", profile, 1);
        execlp(emulator, emulator, !strcmp(argv[1], "dsi") ? alias : rom, (char *)NULL);
        perror(emulator);
        _exit(127);
    }
    signal(SIGINT, forward_interrupt);
    signal(SIGTERM, forward_interrupt);
    int status = 1;
    while (waitpid(emulator_pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
