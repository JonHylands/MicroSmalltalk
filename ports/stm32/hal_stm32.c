#include "board.h"
#include "hal.h"
#include "tusb.h"

#include <stdio.h>

/* ---- Pins: 16 for each port, so B2 is 18 --------------------------------- */

static uint16_t outputs[3];
static GPIO_TypeDef *const ports[3] = {GPIOA, GPIOB, GPIOC};
GPIO_TypeDef *pin_port(uint32_t pin) { return ports[pin / 16]; }

bool pin_usable(uint32_t pin)
{
    if (pin >= 48) return false;
    return pin < 11 || pin > 14; /* A11 and A12: USB, our own console. A13 and A14: debug probe */
}

bool hal_pin_named(const char *name, size_t n, uint32_t *pin)
{
    if (n && *name == 'P') name++, n--; /* PB2 is another name for B2. */
    if (n < 2 || n > 3 || name[0] < 'A' || name[0] > 'C') return false;
    uint32_t bit = 0;
    for (size_t i = 1; i < n; i++) {
        if (name[i] < '0' || name[i] > '9') return false;
        bit = bit * 10 + (uint32_t)(name[i] - '0');
    }
    *pin = (uint32_t)(name[0] - 'A') * 16 + bit;
    return bit < 16;
}

static void two_bits(volatile uint32_t *reg, uint32_t bit, uint32_t value)
{
    *reg = (*reg & ~(3u << bit * 2)) | value << bit * 2;
}

bool hal_pin_mode(uint32_t pin, HalPinMode mode)
{
    if (!pin_usable(pin)) return false;
    timer_release(pin);
    GPIO_TypeDef *port = ports[pin / 16];
    uint32_t bit = pin % 16;
    two_bits(&port->PUPDR, bit, mode == HAL_INPUT_PULLUP ? 1 : mode == HAL_INPUT_PULLDOWN ? 2 : 0);
    port->OTYPER &= ~(1u << bit);
    two_bits(&port->OSPEEDR, bit, 1);
    two_bits(&port->MODER, bit, mode == HAL_OUTPUT);
    if (mode == HAL_OUTPUT) outputs[pin / 16] |= (uint16_t)(1u << bit);
    else outputs[pin / 16] &= (uint16_t)~(1u << bit);
    return true;
}

bool hal_pin_write(uint32_t pin, bool high)
{
    if (pin >= 48 || !(outputs[pin / 16] >> pin % 16 & 1)) return false;
    ports[pin / 16]->BSRR = 1u << (pin % 16 + (high ? 0 : 16));
    return true;
}

bool hal_pin_read(uint32_t pin, bool *high)
{
    if (!pin_usable(pin)) return false;
    *high = ports[pin / 16]->IDR >> pin % 16 & 1;
    return true;
}

/* By counting processor cycles. Interrupts have to wait only while the line
 * is high; it may stay low for longer than necessary. */
bool hal_neopixels(uint32_t pin, const uint8_t *bytes, size_t n)
{
    if (!pin_usable(pin)) return false;
    GPIO_TypeDef *port = ports[pin / 16];
    uint32_t bit = pin % 16, up = 1u << bit, down = up << 16;
    port->BSRR = down;
    if (!hal_pin_mode(pin, HAL_OUTPUT)) return false;
    two_bits(&port->OSPEEDR, bit, 2);
    uint32_t ns = SystemCoreClock / 1000000, start = DWT->CYCCNT - 2000 * ns;
    for (size_t i = 0; i < n; i++) {
        for (int b = 7; b >= 0; b--) {
            uint32_t high = (bytes[i] >> b & 1 ? 800 : 350) * ns / 1000;
            while (DWT->CYCCNT - start < 1250 * ns / 1000) {}
            __disable_irq();
            port->BSRR = up;
            start = DWT->CYCCNT;
            while (DWT->CYCCNT - start < high) {}
            port->BSRR = down;
            __enable_irq();
        }
    }
    uint64_t end = hal_microseconds() + 300; /* the pause that makes them take the colors */
    while (hal_microseconds() < end) {}
    return true;
}

/* ---- Time: TIM2 counts microseconds, `wraps` how often it overflowed ------ */

static volatile uint32_t wraps;
static volatile uint64_t alarm_at;
static void (*alarm_ring)(void *);
static void *alarm_ctx;

uint64_t hal_microseconds(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    uint32_t low = TIM2->CNT, high = wraps;
    if (TIM2->SR & TIM_SR_UIF) { /* it has just done so */
        low = TIM2->CNT;
        high++;
    }
    __set_PRIMASK(mask);
    return (uint64_t)high << 32 | low;
}

void TIM2_IRQHandler(void)
{
    if (TIM2->SR & TIM_SR_UIF) {
        TIM2->SR = ~TIM_SR_UIF;
        wraps++;
    }
    if (TIM2->SR & TIM_SR_CC1IF) TIM2->SR = ~TIM_SR_CC1IF;
    clock_captures();
    /* It matches once in 71 minutes; the alarm may be for a later one. */
    if (alarm_at && hal_microseconds() >= alarm_at) {
        alarm_at = 0;
        alarm_ring(alarm_ctx);
    }
    __DSB();
}

void hal_alarm(uint64_t microseconds, void (*ring)(void *ctx), void *ctx)
{
    NVIC_DisableIRQ(TIM2_IRQn);
    __DSB();
    __ISB();
    alarm_at = microseconds;
    alarm_ring = ring;
    alarm_ctx = ctx;
    if (microseconds) {
        TIM2->CCR1 = (uint32_t)microseconds;
        /* If that has gone by already, there will be no match. */
        if (hal_microseconds() >= microseconds) NVIC_SetPendingIRQ(TIM2_IRQn);
    }
    NVIC_EnableIRQ(TIM2_IRQn);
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

void hal_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->APB1ENR;
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    TIM2->PSC = SystemCoreClock / 2 / 1000000 - 1;
    TIM2->ARR = 0xFFFFFFFF;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->SR = 0;
    TIM2->DIER = TIM_DIER_UIE | TIM_DIER_CC1IE;
    TIM2->CR1 = TIM_CR1_CEN;
    NVIC_SetPriority(TIM2_IRQn, 1);
    NVIC_EnableIRQ(TIM2_IRQn);
}

/* ---- USB, for usb_console.c ---------------------------------------------- */

void OTG_FS_IRQHandler(void)
{
    tud_int_handler(0);
    console_service();
    __DSB();
}

void usb_serial(char *to, size_t size)
{
    const uint32_t *id = (const uint32_t *)UID_BASE;
    snprintf(to, size, "%08lX%08lX%08lX", id[0], id[1], id[2]);
}

void usb_hardware(void)
{
    /* A11 and A12 are USB. */
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~0xFF000u) | 0xAA000u;
    GPIOA->OSPEEDR |= 0xFu << 22;
    GPIOA->MODER = (GPIOA->MODER & ~(0xFu << 22)) | 0xAu << 22;
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB2ENR;
    USB_OTG_FS->GCCFG = USB_OTG_GCCFG_NOVBUSSENS; /* A9 is an ordinary pin */
    NVIC_SetPriority(OTG_FS_IRQn, 2);
}
