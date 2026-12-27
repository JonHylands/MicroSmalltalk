/* Turning class files into images. Host only. See README.md for the format
 * of class files. */
#ifndef MST_BUILD_H
#define MST_BUILD_H

#include "../src/vm.h"

typedef struct {
    char *name, *text;      /* file name and contents */
    char cls[64], super[64], vars[MAX_NAMES], globals[MAX_NAMES];
    bool extend, defined;
    const char *body;       /* where the methods start, */
    int body_line;          /* and on which line */
} ClassFile;

typedef struct {
    oop cls, selector, method;
    const char *source;
    uint32_t length;
    size_t file; /* index of its ClassFile, */
    int line;    /* and where it starts there */
    bool meta;
} BuiltMethod;

typedef struct {
    VM *vm;
    ClassFile *files;
    size_t nfiles;
    BuiltMethod *methods;
    size_t nmethods;
    char error[400];
} Builder;

/* All return false on error, with a message in b->error. */
bool build_add(Builder *b, const char *name, const char *text, size_t n);
bool build_compile(Builder *b); /* after adding every file */
bool build_image(Builder *b, bool with_source, uint8_t **image, size_t *size); /* free the image */
void build_free(Builder *b);

#endif
