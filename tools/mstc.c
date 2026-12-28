/* mstc: compile class files into a firmware image or an application bundle. */
#include "../src/table.h"
#include "build.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void write_stderr(void *ctx, const char *s, size_t n) { (void)ctx; fwrite(s, 1, n, stderr); }

static char *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    char *data = NULL;
    size_t n = 0, got;
    do {
        data = realloc(data, n + 65536);
        if (!data) { fputs("out of memory\n", stderr); exit(1); }
        n += got = fread(data + n, 1, 65536, f);
    } while (got > 0);
    if (ferror(f)) { perror(path); exit(1); }
    fclose(f);
    *size = n;
    return data;
}

/* ---- A table for a board ------------------------------------------------ */

typedef struct { char *name, *value; } Entry;

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && strchr(" \t\r", s[n - 1])) s[--n] = 0;
    return s;
}

/* Later files change what earlier ones say. */
static int make_table(const char *out, char **files, int nfiles)
{
    static Entry entries[BOARD_MAX];
    size_t n = 0, size;
    for (int f = 0; f < nfiles; f++) {
        size_t first = n; /* of this file */
        char *text = read_file(files[f], &size);
        text = realloc(text, size + 1);
        if (!text) { fputs("out of memory\n", stderr); return 1; }
        text[size] = 0;
        int number = 1;
        for (char *line = text, *next; line; line = next, number++) {
            next = strchr(line, '\n');
            if (next) *next++ = 0;
            for (char *c = line; *c; c++) if (*c == '#' && (c == line || c[-1] == ' ' || c[-1] == '\t')) *c = 0, c--;
            if (!*trim(line)) continue;
            char *value = strchr(line, '=');
            const char *why = value ? NULL : "expected name = value";
            if (value) *value++ = 0;
            char *name = trim(line);
            size_t length = strlen(name);
            if (!why && (!length || length > BOARD_NAME_MAX || strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != length || (*name >= '0' && *name <= '9')))
                why = "a name is up to 31 letters and digits, and begins with a letter";
            size_t i = 0;
            while (!why && i < n && strcmp(entries[i].name, name) != 0) i++;
            if (!why && i < n && i >= first) why = "this name is there already";
            if (!why && i == BOARD_MAX) why = "too many names";
            if (why) { fprintf(stderr, "%s: line %d: %s\n", files[f], number, why); return 1; }
            if (i < n) { /* move it to this file's part, to notice a second one */
                memmove(entries + i, entries + i + 1, (n - i - 1) * sizeof *entries);
                n--;
                if (first) first--;
            }
            entries[n++] = (Entry){name, trim(value)};
        }
    }
    uint32_t table[BOARD_MAX / 4] = {0};
    BoardHeader *h = (BoardHeader *)table;
    char *text = (char *)(h + 1), *to = text, *end = (char *)table + sizeof table;
    for (size_t i = 0; i < n; i++) {
        if (!*entries[i].value) continue; /* taken away */
        if ((size_t)(end - to) < strlen(entries[i].name) + strlen(entries[i].value) + 3) { fputs("the table is too long\n", stderr); return 1; }
        to += sprintf(to, "%s=%s\n", entries[i].name, entries[i].value);
    }
    size = (size_t)(to - text);
    *h = (BoardHeader){BOARD_MAGIC, (uint32_t)size, hash_bytes((const uint8_t *)text, (uint32_t)size)};
    FILE *file = fopen(out, "wb");
    if (!file) { perror(out); return 1; }
    fwrite(table, 1, (sizeof *h + size + 3) & ~(size_t)3, file);
    if (ferror(file) | fclose(file)) { perror(out); return 1; }
    printf("%s", text);
    return 0;
}

int main(int argc, char **argv)
{
    const char *base = NULL, *out = NULL;
    bool as_c = false, source = true, table = false;
    int opt;
    while ((opt = getopt(argc, argv, "b:o:cxt")) != -1) {
        if (opt == 'b') base = optarg;
        else if (opt == 'o') out = optarg;
        else if (opt == 'c') as_c = true;
        else if (opt == 'x') source = false;
        else if (opt == 't') table = true;
        else { out = NULL; break; }
    }
    if (!out || optind >= argc) {
        fprintf(stderr, "usage: %s [-b firmware.img] -o output [-x] [-c] class files...\n"
                        "  -b  build an application bundle for this firmware; without it, build firmware\n"
                        "  -x  leave out the source code\n  -c  write a C array instead of a binary file\n"
                        "or: %s -t -o output tables...\n"
                        "  -t  make the table of a board from text files, see boards/\n", argv[0], argv[0]);
        return 2;
    }
    if (table) return make_table(out, argv + optind, argc - optind);
    VMConfig cfg = {.heap_bytes = 16 << 20, .ot_entries = 1 << 20, .write = write_stderr};
    VM *vm = vm_new(&cfg);
    if (!vm) { fputs("out of memory\n", stderr); return 1; }
    char *firmware = NULL;
    size_t size;
    if (base) firmware = read_file(base, &size);
    if (base ? !vm_load(vm, firmware, size) : !vm_bootstrap(vm)) {
        fprintf(stderr, "%s: %s\n", base ? base : "bootstrap", vm->error);
        return 1;
    }
    Builder b = {.vm = vm};
    uint8_t *image = NULL;
    bool ok = true;
    for (int i = optind; ok && i < argc; i++) {
        char *text = read_file(argv[i], &size);
        ok = build_add(&b, argv[i], text, size);
        free(text);
    }
    if (!ok || !build_compile(&b) || !build_image(&b, source, &image, &size)) {
        fprintf(stderr, "%s\n", b.error);
        return 1;
    }
    FILE *f = fopen(out, "wb");
    if (!f) { perror(out); return 1; }
    if (as_c) {
        fprintf(f, "/* Made by mstc; do not edit. */\n#include <stddef.h>\n#include <stdint.h>\n\n"
                   "extern const uint32_t mst_base_image[];\nextern const size_t mst_base_image_size;\n"
                   "const uint32_t mst_base_image[] = {");
        for (size_t i = 0; i < size / 4; i++)
            fprintf(f, "%s0x%08x,", i % 8 ? " " : "\n    ", ((const uint32_t *)(const void *)image)[i]);
        fprintf(f, "\n};\nconst size_t mst_base_image_size = sizeof mst_base_image;\n");
    } else {
        fwrite(image, 1, size, f);
    }
    if (ferror(f) | fclose(f)) { perror(out); return 1; }
    const ImageHeader *h = (const ImageHeader *)(const void *)image;
    printf("%s: %zu bytes, %u objects, %zu methods, source %zu bytes\n", out, size, h->nobjects, b.nmethods,
           h->sources ? size - h->sources : 0);
    free(image);
    build_free(&b);
    vm_delete(vm);
    free(firmware);
    return 0;
}
