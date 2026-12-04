#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int32_t nearest_even(double number) {
    double lower = floor(number), fraction = number - lower;
    if (fraction > 0.5 || (fraction == 0.5 && fmod(lower, 2) != 0))
        lower++;
    return (int32_t)lower;
}

static int table(FILE *file, const char *name, unsigned count, int window) {
    const unsigned steps = 8192, taps = 48;
    const double pi = 3.14159265358979323846, scale = 1073741824.0;
    if (fprintf(file, "static const int32_t %s[%u] = {\n", name, count) < 0)
        return 0;
    for (unsigned i = 0; i < count; i++) {
        double value = window ?
            (0.42 - 0.5 * cos(2 * pi * i / (taps - 1)) +
             0.08 * cos(4 * pi * i / (taps - 1))) * scale :
            sin(pi * i / steps) * scale;
        if (i % 8 == 0 && fputs("    ", file) == EOF) return 0;
        if (i % 8 && fputs(", ", file) == EOF) return 0;
        if (fprintf(file, "%d", nearest_even(value)) < 0) return 0;
        if (i % 8 == 7 || i + 1 == count)
            if (fputs(",\n", file) == EOF) return 0;
    }
    return fputs("};\n", file) != EOF;
}

int main(int argc, char **argv) {
    const char *output = "tools/portable/resample_coeffs.h";
    if (argc == 3 && !strcmp(argv[1], "--output")) output = argv[2];
    else if (argc != 1) {
        fprintf(stderr, "Usage: resample_table [--output FILE]\n");
        return 2;
    }
    FILE *file = fopen(output, "wb");
    if (!file) { perror(output); return 1; }
    int ok = fputs("#ifndef GTASADS_RESAMPLE_COEFFS_H\n"
                   "#define GTASADS_RESAMPLE_COEFFS_H\n"
                   "#include <stdint.h>\n", file) != EOF &&
        table(file, "gt_sine", 8193, 0) &&
        table(file, "gt_window", 48, 1) &&
        fputs("#endif\n", file) != EOF;
    if (fclose(file)) ok = 0;
    return ok ? 0 : 1;
}
