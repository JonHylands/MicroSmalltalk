/* What the ports have in common: the prompt, and starting the application.
 * port.c calls the console_ functions that each port provides. */
#ifndef MST_PORT_H
#define MST_PORT_H

#include "link.h"

extern Link port_packets; /* the port sets buf and cap, and feeds it */

/* To be provided. All of this is the prompt's end of the line. */
void console_put(const char *s, size_t n); /* drops it if nobody is listening */
bool console_get(uint8_t *c); /* false: nothing has been typed */
void console_attach(VM *vm);  /* call vm_input, vm_request and vm_interrupt of this one */
void console_busy(bool busy); /* something is being evaluated: Ctrl-C is not input */
void console_discard_input(void);
void port_delay(uint32_t ms);

/* For VMConfig */
void port_write(void *ctx, const char *s, size_t n);
void port_serve(void *ctx, VM *vm);

/* Load the images, start the application unless safe_boot() gives a reason
 * not to or the board's button is held down, and serve the prompt for ever. vm and bundle may be NULL. */
_Noreturn void port_run(VM *vm, const char *chip, const void *bundle, size_t bundle_size, const char *(*safe_boot)(void));

#endif
