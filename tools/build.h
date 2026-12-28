/* Turning class files into images. Host only. See README.md for the format
 * of class files. */
#ifndef MST_BUILD_H
#define MST_BUILD_H

#include "../src/vm.h"

typedef struct { char *name, *text; } SourceFile;

typedef struct {
    char cls[64], super[64], vars[MAX_NAMES];
    size_t file;       /* index of its SourceFile */
    size_t start, end; /* where the definition is in there */
    char *comment;     /* what is in the "comment" right before it, or NULL */
    size_t comment_start; /* where that begins; start if there is none */
} ClassDef;

/* X comment: 'text', for classes that the VM makes itself */
typedef struct { char cls[64]; char *text; } ClassComment;

typedef struct { char name[64]; size_t file; } Global;

typedef struct {
    char class_name[64], category[64];
    bool meta;
    char *source;      /* as compiled: without the doubling of ! */
    uint32_t length;
    size_t file;       /* index of its SourceFile, */
    int line;          /* where it is in there: the line, */
    size_t start, end; /* and offsets, not counting space around it */
    size_t section, section_end; /* from the ! of !X methodsFor: to after the last one */
    oop cls, selector, method; /* once compiled */
} BuiltMethod;

typedef struct {
    VM *vm;
    SourceFile *files;
    ClassDef *classes; /* superclasses first, after build_compile */
    Global *globals;
    ClassComment *comments;
    BuiltMethod *methods;
    size_t nfiles, nclasses, nglobals, nmethods, ncomments;
    char error[400];
} Builder;

/* All return false on error, with a message in b->error. */
bool build_add(Builder *b, const char *name, const char *text, size_t n);
bool build_compile(Builder *b); /* after adding every file */
bool build_image(Builder *b, bool with_source, uint8_t **image, size_t *size); /* free the image */
void build_free(Builder *b);
char *chunk_quote(const char *s, size_t n); /* with every ! doubled; free it */

#endif
