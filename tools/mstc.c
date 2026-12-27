/* mstc: compile class files into a firmware image or an application bundle. */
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

int main(int argc, char **argv)
{
    const char *base = NULL, *out = NULL;
    bool as_c = false, source = true;
    int opt;
    while ((opt = getopt(argc, argv, "b:o:cx")) != -1) {
        if (opt == 'b') base = optarg;
        else if (opt == 'o') out = optarg;
        else if (opt == 'c') as_c = true;
        else if (opt == 'x') source = false;
        else optind = argc + 1;
    }
    if (!out || optind >= argc) {
        fprintf(stderr, "usage: %s [-b firmware.img] -o output [-x] [-c] class files...\n"
                        "  -b  build an application bundle for this firmware; without it, build firmware\n"
                        "  -x  leave out the source code\n  -c  write a C array instead of a binary file\n", argv[0]);
        return 2;
    }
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
