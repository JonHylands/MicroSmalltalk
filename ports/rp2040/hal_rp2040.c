#include "board.h"
#include "hal.h"
#include "tusb.h"

#include "hardware/flash.h"
#include "hardware/irq.h"
#include "hardware/structs/iobank0.h"
#include "hardware/structs/padsbank0.h"
#include "hardware/structs/pio.h"
#include "hardware/structs/sio.h"
#include "hardware/structs/timer.h"

#include <stdio.h>
#include <string.h>

/* ---- Pins ---------------------------------------------------------------- */

static uint32_t outputs; /* bit per pin */

void pin_function(uint32_t pin, uint32_t function, uint32_t pads)
{
    padsbank0_hw->io[pin] = PADS_BANK0_GPIO0_IE_BITS | PADS_BANK0_GPIO0_SCHMITT_BITS |
                            PADS_BANK0_GPIO0_DRIVE_VALUE_4MA << PADS_BANK0_GPIO0_DRIVE_LSB | pads;
    iobank0_hw->io[pin].ctrl = function;
}

bool hal_pin_named(const char *name, size_t n, uint32_t *pin) /* GP15 */
{
    if (n < 3 || n > 4 || name[0] != 'G' || name[1] != 'P') return false;
    *pin = 0;
    for (size_t i = 2; i < n; i++) {
        if (name[i] < '0' || name[i] > '9') return false;
        *pin = *pin * 10 + (uint32_t)(name[i] - '0');
    }
    return *pin < PINS;
}

bool hal_pin_mode(uint32_t pin, HalPinMode mode)
{
    if (pin >= PINS) return false;
    uint32_t bit = 1u << pin;
    pwm_release(pin);
    if (!(outputs & bit)) sio_hw->gpio_clr = bit;
    if (mode == HAL_OUTPUT) sio_hw->gpio_oe_set = bit;
    else sio_hw->gpio_oe_clr = bit;
    pin_function(pin, IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_SIO_0,
                 mode == HAL_INPUT_PULLUP ? PADS_BANK0_GPIO0_PUE_BITS : mode == HAL_INPUT_PULLDOWN ? PADS_BANK0_GPIO0_PDE_BITS : 0);
    if (mode == HAL_OUTPUT) outputs |= bit;
    else outputs &= ~bit;
    return true;
}

bool hal_pin_write(uint32_t pin, bool high)
{
    if (pin >= PINS || !(outputs >> pin & 1)) return false;
    if (high) sio_hw->gpio_set = 1u << pin;
    else sio_hw->gpio_clr = 1u << pin;
    return true;
}

bool hal_pin_read(uint32_t pin, bool *high)
{
    if (pin >= PINS) return false;
    *high = sio_hw->gpio_in >> pin & 1;
    return true;
}

/* An open drain: the output is low, or it is no output. */
bool hal_line_open(uint32_t pin)
{
    if (!hal_pin_mode(pin, HAL_INPUT_PULLUP)) return false;
    sio_hw->gpio_clr = 1u << pin;
    return true;
}
void hal_line(uint32_t pin, bool high)
{
    if (high) sio_hw->gpio_oe_clr = 1u << pin;
    else sio_hw->gpio_oe_set = 1u << pin;
}
bool hal_line_read(uint32_t pin) { return sio_hw->gpio_in >> pin & 1; }

/* SysTick counts down processor cycles, over and over, for 10 ms at a time. */
static uint32_t paced;
void hal_pace(uint32_t ns)
{
    uint32_t cycles = SYS_MHZ * ns / 1000, elapsed;
    do {
        uint32_t now = SysTick->VAL;
        elapsed = paced >= now ? paced - now : paced + SysTick->LOAD + 1 - now;
    } while (elapsed < cycles);
    paced = SysTick->VAL;
}

/* The first state machine of PIO 0 sends to NeoPixels: 10 of its cycles for each
 * bit, high for 2 of them for a 0 and 7 for a 1. */
bool hal_neopixels(uint32_t pin, const uint8_t *bytes, size_t n)
{
    static const uint16_t program[] = {
        0x6221, /* 0: out x, 1       side 0 [2] */
        0x1123, /* 1: jmp !x, 3      side 1 [1] */
        0x1400, /* 2: jmp 0          side 1 [4] */
        0xA442, /* 3: nop            side 0 [4] */
    };
    if (!hal_pin_mode(pin, HAL_OUTPUT)) return false;
    pio_sm_hw_t *sm = &pio0_hw->sm[0];
    hw_clear_bits(&pio0_hw->ctrl, 1);
    for (uint32_t i = 0; i < 4; i++) pio0_hw->instr_mem[i] = program[i];
    sm->clkdiv = SYS_MHZ * 256u / 8 << PIO_SM0_CLKDIV_FRAC_LSB; /* 8 MHz */
    sm->execctrl = 3 << PIO_SM0_EXECCTRL_WRAP_TOP_LSB;
    sm->shiftctrl = 1u << PIO_SM0_SHIFTCTRL_FJOIN_TX_LSB | 8u << PIO_SM0_SHIFTCTRL_PULL_THRESH_LSB | PIO_SM0_SHIFTCTRL_AUTOPULL_BITS;
    sm->pinctrl = 1u << PIO_SM0_PINCTRL_SIDESET_COUNT_LSB | 1u << PIO_SM0_PINCTRL_SET_COUNT_LSB |
                  pin << PIO_SM0_PINCTRL_SIDESET_BASE_LSB | pin << PIO_SM0_PINCTRL_SET_BASE_LSB;
    hw_set_bits(&pio0_hw->ctrl, 1u << PIO_CTRL_SM_RESTART_LSB | 1u << PIO_CTRL_CLKDIV_RESTART_LSB);
    sm->instr = 0xE081; /* set pindirs, 1 */
    sm->instr = 0x0000; /* jmp 0 */
    pin_function(pin, IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_PIO0_0, 0);
    hw_set_bits(&pio0_hw->ctrl, 1);
    for (size_t i = 0; i < n; i++) {
        while (pio0_hw->fstat & 1u << PIO_FSTAT_TXFULL_LSB) {}
        pio0_hw->txf[0] = (uint32_t)bytes[i] << 24;
    }
    while (!(pio0_hw->fstat & 1u << PIO_FSTAT_TXEMPTY_LSB)) {}
    /* The last byte, and the pause that makes them take the colors. */
    uint64_t end = hal_microseconds() + 12 + 300;
    while (hal_microseconds() < end) {}
    hw_clear_bits(&pio0_hw->ctrl, 1);
    return hal_pin_mode(pin, HAL_OUTPUT);
}

/* ---- Time ------------------------------------------------------------------ */

static uint64_t alarm_at;
static void (*alarm_ring)(void *);
static void *alarm_ctx;

uint64_t hal_microseconds(void)
{
    uint32_t high = timer_hw->timerawh, low, again;
    for (;; high = again) {
        low = timer_hw->timerawl;
        again = timer_hw->timerawh;
        if (again == high) return (uint64_t)high << 32 | low;
    }
}

void TIMER0_IRQHandler(void)
{
    timer_hw->intr = 1;
    if (!alarm_at) return;
    if (hal_microseconds() >= alarm_at) {
        alarm_at = 0;
        alarm_ring(alarm_ctx);
    } else {
        timer_hw->alarm[0] = (uint32_t)alarm_at; /* it matches once in 71 minutes, and this is for a later one */
    }
}

void hal_alarm(uint64_t microseconds, void (*ring)(void *ctx), void *ctx)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    alarm_at = microseconds;
    alarm_ring = ring;
    alarm_ctx = ctx;
    if (microseconds) {
        timer_hw->alarm[0] = (uint32_t)microseconds;
        /* If that has gone by already, there will be no match. */
        if (hal_microseconds() >= microseconds) NVIC_SetPendingIRQ((IRQn_Type)TIMER_IRQ_0);
    } else {
        timer_hw->armed = 1;
    }
    __set_PRIMASK(mask);
}

static volatile bool woken;
void hal_wake(void) { woken = true; }
void hal_idle(void)
{
    __disable_irq(); /* they still end the wfi, so none gets lost before it */
    while (!woken) {
        __WFI();
        __enable_irq();
        __ISB();
        __disable_irq();
    }
    woken = false;
    __enable_irq();
}

void port_delay(uint32_t ms)
{
    uint64_t end = hal_microseconds() + ms * 1000ull;
    while (hal_microseconds() < end) {}
}

/* ---- USB, for usb_console.c ------------------------------------------------ */

static uint8_t flash_id[FLASH_UNIQUE_ID_SIZE_BYTES]; /* the chip itself has no number */
void usb_serial(char *to, size_t size)
{
    size_t at = 0;
    for (size_t i = 0; i < sizeof flash_id && at + 3 <= size; i++) at += (size_t)snprintf(to + at, size - at, "%02X", flash_id[i]);
}

/* TinyUSB's driver brings its handler this way. */
static irq_handler_t usb_handler;
void irq_add_shared_handler(uint number, irq_handler_t handler, uint8_t priority) { (void)number; (void)priority; usb_handler = handler; }
void irq_remove_handler(uint number, irq_handler_t handler) { (void)number; (void)handler; usb_handler = NULL; }
void irq_set_enabled(uint number, bool enabled)
{
    if (enabled) NVIC_EnableIRQ((IRQn_Type)number);
    else NVIC_DisableIRQ((IRQn_Type)number);
}
void USB_IRQHandler(void)
{
    if (usb_handler) usb_handler();
    console_service();
}
void usb_hardware(void) { NVIC_SetPriority((IRQn_Type)USBCTRL_IRQ, 2); }

void hal_init(void)
{
    __disable_irq(); /* flash cannot run code meanwhile */
    flash_get_unique_id(flash_id);
    __enable_irq();
    SysTick->LOAD = SYS_MHZ * 10000 - 1;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
    timer_hw->inte = 1;
    NVIC_SetPriority((IRQn_Type)TIMER_IRQ_0, 1);
    NVIC_EnableIRQ((IRQn_Type)TIMER_IRQ_0);
}

/* ---- To do ------------------------------------------------------------------ */

#define NOT_YET "this does not work on the RP2040 yet"
const char *hal_pulses(uint32_t pin, uint32_t min_us, uint32_t max_us) { (void)pin; (void)min_us; (void)max_us; return NOT_YET; }
bool hal_pulse(uint32_t pin, HalPulse *pulse) { (void)pin; (void)pulse; return false; }
const char *hal_encoder(uint32_t a, uint32_t b) { (void)a; (void)b; return NOT_YET; }
bool hal_encoder_read(uint32_t a, int32_t *count) { (void)a; (void)count; return false; }
bool hal_encoder_set(uint32_t a, int32_t count) { (void)a; (void)count; return false; }
const char *hal_watchdog(uint32_t milliseconds) { return milliseconds ? NOT_YET : NULL; }
void hal_watchdog_feed(void) {}
void hal_watchdog_pause(bool paused) { (void)paused; }
bool hal_crash(uint32_t index, char *text, size_t size) { (void)index; (void)text; (void)size; return false; }

/* ---- What programs save --------------------------------------------------------
 * While flash is written or erased, nothing can be read from it, so no interrupt may
 * come: it would run from there. The SDK's functions are in RAM. */
static bool saved_range(int area, uint32_t offset, size_t bytes) { return (area == 0 || area == 1) && offset <= SAVED_SIZE && bytes <= SAVED_SIZE - offset; }

const uint8_t *hal_saved(int area, size_t *size)
{
    *size = SAVED_SIZE;
    return SAVED + area * SAVED_SIZE;
}
/* The chip writes pages of 256 bytes. Bytes of all ones leave what is there. */
bool hal_saved_write(int area, uint32_t offset, const void *words, size_t bytes)
{
    static uint8_t page[FLASH_PAGE_SIZE];
    if (offset % 4 || bytes % 4 || !saved_range(area, offset, bytes)) return false;
    size_t size;
    const uint8_t *to = hal_saved(area, &size) + offset, *from = words;
    for (size_t done = 0; done < bytes;) {
        uint32_t at = (uint32_t)(uintptr_t)(to + done) - XIP_BASE, skip = at % FLASH_PAGE_SIZE;
        size_t n = FLASH_PAGE_SIZE - skip < bytes - done ? FLASH_PAGE_SIZE - skip : bytes - done;
        memset(page, 0xFF, sizeof page);
        memcpy(page + skip, from + done, n);
        uint32_t mask = __get_PRIMASK();
        __disable_irq();
        flash_range_program(at - skip, page, sizeof page);
        __set_PRIMASK(mask);
        done += n;
    }
    return !memcmp(to, words, bytes);
}
bool hal_saved_erase(int area)
{
    if (!saved_range(area, 0, SAVED_SIZE)) return false;
    size_t size;
    const uint8_t *from = hal_saved(area, &size);
    /* In pieces, because the start has a time limit: see count_starts. */
    for (size_t done = 0; done < SAVED_SIZE; done += FLASH_BLOCK_SIZE) {
        uint32_t mask = __get_PRIMASK();
        __disable_irq();
        flash_range_erase((uint32_t)(uintptr_t)(from + done) - XIP_BASE, FLASH_BLOCK_SIZE);
        __set_PRIMASK(mask);
        start_goes_on();
    }
    for (size_t i = 0; i < SAVED_SIZE; i++)
        if (from[i] != 0xFF) return false;
    return true;
}
