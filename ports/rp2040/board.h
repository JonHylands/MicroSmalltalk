/* The RP2040 port, for one of its two cores. Who runs when: main() is
 * Smalltalk; PendSV, below all interrupts, does the work for the USB port. */
#ifndef BOARD_H
#define BOARD_H

#include "table.h"
#include "port.h"
#include "pico.h"
#include "hardware/regs/intctrl.h"

/* For ARM's header. The SDK's names for the registers are used for all else. */
typedef enum { HardFault_IRQn = -13, SVCall_IRQn = -5, PendSV_IRQn = -2, SysTick_IRQn = -1 } IRQn_Type;
#define __CM0PLUS_REV 1
#define __NVIC_PRIO_BITS 2
#define __Vendor_SysTickConfig 0
#define __VTOR_PRESENT 1
#define __MPU_PRESENT 1
#include "core_cm0plus.h"

#ifndef SYS_MHZ
#define SYS_MHZ 200
#endif

/* 2 MB of flash, see the linker script */
#define BOARD_TABLE ((const void *)0x10080000)
#define BUNDLE ((const uint32_t *)0x10100000)
#define BUNDLE_SIZE (512 * 1024)
#define SAVED ((const uint8_t *)0x10180000)
#define SAVED_SIZE (128 * 1024) /* two of these; 256 KB behind them are free */

#define PINS 30

/* start.c */
_Noreturn void restart(void);
_Noreturn void enter_bootloader(void);
void start_succeeded(void);
void start_goes_on(void); /* it takes longer, but is all right */
const char *crash_report(void); /* about the last run, or NULL */
extern uint8_t memory_start[], memory_end[]; /* what is left */

/* hal_rp2040.c */
void hal_init(void);
void pin_function(uint32_t pin, uint32_t function, uint32_t pads); /* which part of the chip has it, and bits like PUE */
void usb_hardware(void);                /* before TinyUSB starts */
void usb_serial(char *to, size_t size); /* the number of this board */
#define USB_PRODUCT "RP2040"

/* bus_rp2040.c */
void pwm_release(uint32_t pin); /* it is used for something else now */
void PIO1_IRQHandler(void);
void I2C0_IRQHandler(void);
void I2C1_IRQHandler(void);
void TIMER1_IRQHandler(void); /* I2C takes too long */

/* ../usb_console.c */
void console_init(void);
void console_service(void); /* from the interrupt of USB */

#endif
