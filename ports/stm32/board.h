/* The STM32F405 port. Who runs when: main() is Smalltalk; PendSV, below all
 * interrupts, does the work for the USB port; TIM2 is the clock. */
#ifndef BOARD_H
#define BOARD_H

#include "table.h"
#include "port.h"
#include "stm32f4xx.h"

#define BUNDLE ((const uint32_t *)0x08080000) /* sectors 8 and 9, see the linker script */
#define BUNDLE_SIZE (256 * 1024)
#define SAVED 0x080C0000 /* sectors 10 and 11, one for each area */
#define SAVED_SIZE (128 * 1024)
#define BOARD_TABLE ((const void *)0x08060000) /* sector 7 */
#define CRASH_LOG 0x08070000 /* its second half, so writing another table erases that too */
#define CRASH_LOG_SIZE (64 * 1024)

/* start.c */
_Noreturn void restart(void);
_Noreturn void enter_bootloader(void);
const char *crash_report(void); /* about the last run, or NULL */
void crash_watch(const VM *vm); /* whose methods to name in a report */
extern uint8_t fast_start[], fast_end[], slow_start[], slow_end[]; /* memory that is left */

/* hal_stm32.c */
void hal_init(void);
void usb_hardware(void);                     /* before TinyUSB starts */
void usb_serial(char *to, size_t size);      /* the number of this chip */
#define USB_PRODUCT "STM32F405"
bool pin_usable(uint32_t pin);
GPIO_TypeDef *pin_port(uint32_t pin); /* of one that is */

/* bus_stm32.c */
void timer_release(uint32_t pin); /* it is used for something else now */
void clock_captures(void);        /* from the interrupt of the clock, TIM2 */

/* ../usb_console.c */
void console_init(void);
void console_service(void); /* from the interrupt of USB */

#endif
