/* What newlib needs on a board without an operating system. */
#include "board.h"

#include <errno.h>
#include <stddef.h>
#include <sys/stat.h>

/* Answers for mstlink and unfinished input; objects are not in here. */
#define C_HEAP (16 * 1024)
void *_sbrk(ptrdiff_t n);
void *_sbrk(ptrdiff_t n)
{
    static uint8_t heap[C_HEAP] __attribute__((aligned(8)));
    static ptrdiff_t used;
    if (used + n > C_HEAP || used + n < 0) {
        errno = ENOMEM;
        return (void *)-1;
    }
    used += n;
    return heap + used - n;
}
int _write(int f, const char *s, int n);
int _write(int f, const char *s, int n) { (void)f; (void)s; return n; }
int _read(int f, char *s, int n);
int _read(int f, char *s, int n) { (void)f; (void)s; (void)n; return 0; }
int _close(int f);
int _close(int f) { (void)f; return -1; }
int _lseek(int f, int p, int w);
int _lseek(int f, int p, int w) { (void)f; (void)p; (void)w; return 0; }
int _fstat(int f, struct stat *s);
int _fstat(int f, struct stat *s) { (void)f; s->st_mode = S_IFCHR; return 0; }
int _isatty(int f);
int _isatty(int f) { (void)f; return 1; }
int _getpid(void);
int _getpid(void) { return 1; }
int _kill(int p, int s);
int _kill(int p, int s) { (void)p; (void)s; return -1; }
void _exit(int code);
void _exit(int code) { (void)code; restart(); }
