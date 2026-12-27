/* The prompt's end of the USB cable. */
#include "vm.h"

void console_init(void);
void console_attach(VM *vm); /* Ctrl-C interrupts this one; NULL: it is input */
void console_discard_input(void);
void console_write(void *ctx, const char *s, size_t n);
/* Read and echo a line, newline included. Returns its length, or one of these
 * if that key was pressed. */
enum { KEY_CTRL_C = -1, KEY_CTRL_B = -2 };
int console_read_line(char *buf, size_t size);
