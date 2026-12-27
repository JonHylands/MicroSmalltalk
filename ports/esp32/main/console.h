/* The prompt's end of the USB cable. */
#include "link.h"

void console_init(Link *link); /* takes packets for this out of the input */
void console_attach(VM *vm); /* Ctrl-C interrupts this one; NULL: it is input */
void console_discard_input(void);
void console_write_raw(void *ctx, const char *s, size_t n);
void console_idle(VM *vm, void (*fn)(VM *vm)); /* called while waiting for keys, if vm->request */
void console_write(void *ctx, const char *s, size_t n);
/* Read and echo a line, newline included. Returns its length, or one of these
 * if that key was pressed. */
enum { KEY_CTRL_C = -1, KEY_CTRL_B = -2 };
int console_read_line(char *buf, size_t size);
