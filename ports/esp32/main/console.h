/* The prompt's end of the USB cable. */
#include "vm.h"

void console_init(void);
void console_attach(VM *vm); /* Ctrl-C interrupts this one; NULL: it is input */
void console_discard_input(void);
void console_write(void *ctx, const char *s, size_t n);
/* Read and echo a line, newline included. Returns its length, or -1 after
 * Ctrl-C. */
int console_read_line(char *buf, size_t size);
