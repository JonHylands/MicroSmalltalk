/* PWM, analog inputs, SPI, serial ports, and the lines for i2c.c. */
#include "board.h"
#include "hal.h"

#include <string.h>

#define APB1 (SystemCoreClock / 4)
#define APB2 (SystemCoreClock / 2)
#define P(port, bit) ((#port[0] - 'A') * 16u + (bit))

/* Give a pin to a peripheral. */
static void connect(uint32_t pin, uint32_t function, bool pull_up)
{
    GPIO_TypeDef *port = pin_port(pin);
    uint32_t bit = pin % 16;
    hal_pin_mode(pin, pull_up ? HAL_INPUT_PULLUP : HAL_INPUT);
    port->AFR[bit / 8] = (port->AFR[bit / 8] & ~(15u << bit % 8 * 4)) | function << bit % 8 * 4;
    port->OSPEEDR |= 2u << bit * 2;
    port->MODER |= 2u << bit * 2;
}
static bool connected(uint32_t pin, uint32_t function)
{
    GPIO_TypeDef *port = pin_port(pin);
    uint32_t bit = pin % 16;
    return (port->MODER >> bit * 2 & 3) == 2 && (port->AFR[bit / 8] >> bit % 8 * 4 & 15) == function;
}

/* ---- Lines that are only pulled down ------------------------------------- */

static uint32_t paced;
void hal_pace(uint32_t ns)
{
    uint32_t cycles = SystemCoreClock / 1000000 * ns / 1000;
    while (DWT->CYCCNT - paced < cycles) {}
    paced = DWT->CYCCNT;
}
bool hal_line_open(uint32_t pin)
{
    if (!pin_usable(pin)) return false;
    GPIO_TypeDef *port = pin_port(pin);
    uint32_t bit = pin % 16;
    hal_pin_mode(pin, HAL_INPUT_PULLUP);
    port->OTYPER |= 1u << bit;
    port->BSRR = 1u << bit;
    port->MODER |= 1u << bit * 2;
    return true;
}
void hal_line(uint32_t pin, bool high) { pin_port(pin)->BSRR = 1u << (pin % 16 + (high ? 0 : 16)); }
bool hal_line_read(uint32_t pin) { return pin_port(pin)->IDR >> pin % 16 & 1; }

/* ---- Timers: PWM, pulses that arrive, encoders ---------------------------- */

/* A timer does one of these at a time. TIM2 is the clock, and also captures. */
typedef enum { T_PWM, T_PULSES, T_ENCODER } TimerUse;
enum { CLOCK_TIMER = 6, NTIMERS };
static struct {
    TIM_TypeDef *tim;
    uint8_t function;
    bool apb2;
    uint8_t irq, irq2; /* for its channels, and when it wraps */
    uint32_t hz;       /* of the PWM */
    uint8_t users;     /* bit per channel */
    TimerUse use;
} timers[NTIMERS] = {
    {TIM1, 1, true, TIM1_CC_IRQn, TIM1_UP_TIM10_IRQn, 0, 0, T_PWM},
    {TIM3, 2, false, TIM3_IRQn, TIM3_IRQn, 0, 0, T_PWM},
    {TIM4, 2, false, TIM4_IRQn, TIM4_IRQn, 0, 0, T_PWM},
    {TIM5, 2, false, TIM5_IRQn, TIM5_IRQn, 0, 0, T_PWM},
    {TIM8, 3, true, TIM8_CC_IRQn, TIM8_UP_TIM13_IRQn, 0, 0, T_PWM},
    {TIM12, 9, false, TIM8_BRK_TIM12_IRQn, TIM8_BRK_TIM12_IRQn, 0, 0, T_PWM},
    {TIM2, 1, false, TIM2_IRQn, TIM2_IRQn, 0, 0, T_PULSES},
};
static uint32_t timer_clock(uint32_t t) { return timers[t].apb2 ? 2 * APB2 : 2 * APB1; }

/* Stop it and forget what it did before. Not for the clock. */
static void timer_reset(uint32_t t)
{
    TIM_TypeDef *tim = timers[t].tim;
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN | RCC_APB1ENR_TIM4EN | RCC_APB1ENR_TIM5EN | RCC_APB1ENR_TIM12EN;
    RCC->APB2ENR |= RCC_APB2ENR_TIM1EN | RCC_APB2ENR_TIM8EN;
    (void)RCC->APB2ENR;
    tim->CR1 = 0;
    tim->DIER = 0;
    tim->CCER = 0;
    tim->SMCR = 0;
    tim->CCMR1 = tim->CCMR2 = 0;
    tim->SR = 0;
    timers[t].users = 0;
}

static const struct { uint8_t pin, timer, channel; } pwm_pins[] = {
    {P(A, 0), 3, 0}, {P(A, 1), 3, 1}, {P(A, 2), 3, 2}, {P(A, 3), 3, 3},
    {P(A, 6), 1, 0}, {P(A, 7), 1, 1}, {P(B, 0), 1, 2}, {P(B, 1), 1, 3}, {P(B, 4), 1, 0}, {P(B, 5), 1, 1},
    {P(A, 8), 0, 0}, {P(A, 9), 0, 1}, {P(A, 10), 0, 2},
    {P(B, 6), 2, 0}, {P(B, 7), 2, 1}, {P(B, 8), 2, 2}, {P(B, 9), 2, 3},
    {P(C, 6), 4, 0}, {P(C, 7), 4, 1}, {P(C, 8), 4, 2}, {P(C, 9), 4, 3},
    {P(B, 14), 5, 0}, {P(B, 15), 5, 1},
};
#define NPWM (sizeof pwm_pins / sizeof pwm_pins[0])
static bool pwm_on[NPWM];

static void pwm_release(uint32_t pin)
{
    for (uint32_t i = 0; i < NPWM; i++) {
        if (pwm_pins[i].pin != pin || !pwm_on[i]) continue;
        pwm_on[i] = false;
        timers[pwm_pins[i].timer].users &= (uint8_t)~(1u << pwm_pins[i].channel);
        timers[pwm_pins[i].timer].tim->CCER &= ~(1u << pwm_pins[i].channel * 4);
    }
}

const char *hal_pwm(uint32_t pin, uint32_t hz, uint32_t high_ns)
{
    if (!hz) {
        if (!hal_pin_mode(pin, HAL_OUTPUT)) return "this pin cannot do PWM";
        hal_pin_write(pin, false);
        return NULL;
    }
    uint32_t i = 0;
    while (i < NPWM && pwm_pins[i].pin != pin) i++;
    if (i == NPWM) return "this pin cannot do PWM";
    uint32_t t = pwm_pins[i].timer, ch = pwm_pins[i].channel;
    TIM_TypeDef *tim = timers[t].tim;
    uint32_t clock = timer_clock(t);
    if (hz > clock / 20) return "this PWM frequency is too high";
    if (!pwm_on[i]) timer_release(pin);
    if (timers[t].users && timers[t].use != T_PWM) return "the timer of this pin is in use, for pulses or an encoder";
    if (timers[t].hz != hz || !timers[t].users) {
        for (uint32_t k = 0; k < NPWM; k++) /* B4 and A6 are the same channel, for example */
            if (k != i && pwm_on[k] && pwm_pins[k].timer == t) return "another pin of the same timer has a different PWM frequency; stop that first";
        timer_reset(t);
        uint32_t ticks = clock / hz, divide = ticks / 65535 + 1;
        tim->CR1 = TIM_CR1_ARPE;
        tim->PSC = divide - 1;
        tim->ARR = ticks / divide - 1;
        pwm_on[i] = false;
        timers[t].use = T_PWM;
        timers[t].hz = hz;
    }
    for (uint32_t k = 0; k < NPWM; k++)
        if (k != i && pwm_on[k] && pwm_pins[k].timer == t && pwm_pins[k].channel == ch) return "another pin has the same PWM channel; stop that first";
    uint64_t high = (uint64_t)high_ns * (clock / 1000000) / 1000 / (tim->PSC + 1);
    if (high > tim->ARR) high = tim->ARR + 1; /* always */
    (&tim->CCR1)[ch] = (uint32_t)high;
    if (!pwm_on[i]) {
        volatile uint32_t *mode = ch < 2 ? &tim->CCMR1 : &tim->CCMR2;
        *mode = (*mode & ~(0xFFu << ch % 2 * 8)) | 0x68u << ch % 2 * 8; /* PWM mode 1, changes at the end of a period */
        tim->BDTR = timers[t].apb2 ? TIM_BDTR_MOE : 0;
        tim->CCER |= 1u << ch * 4;
        if (!(tim->CR1 & TIM_CR1_CEN)) {
            tim->EGR = TIM_EGR_UG;
            tim->CR1 |= TIM_CR1_CEN;
        }
        connect(pin, timers[t].function, false);
        pwm_on[i] = true;
        timers[t].users |= (uint8_t)(1u << ch);
    }
    return NULL;
}

/* Pulses. The timer counts microseconds and takes the time of each edge by itself, so
 * it does not matter if the interrupt comes late, as long as that is before the next edge. */

static const struct { uint8_t pin, channel; } clock_pins[] = { /* channel 0 is for the alarm */
    {P(A, 1), 1}, {P(A, 2), 2}, {P(A, 3), 3}, {P(B, 3), 1}, {P(B, 10), 2}, {P(B, 11), 3},
};
#define NCLOCK (sizeof clock_pins / sizeof clock_pins[0])
static struct {
    uint8_t pin;
    bool high;          /* it has seen the start of a pulse */
    uint32_t min, max;
    uint32_t edge;      /* the start: what the timer said, */
    uint64_t start, last; /* and in hal_microseconds, which may be off by 1; that of the last good one */
    uint32_t last_edge;
    HalPulse pulse;
} captures[NTIMERS][4]; /* if timers[].users says so, and it is for pulses */

/* From one edge to another, exactly: a timer of 16 bits wraps, so the clock is needed too. */
static uint32_t between(uint32_t from, uint32_t to, uint64_t about)
{
    return (uint32_t)about + (uint32_t)(int16_t)(to - from - (uint32_t)about);
}

static void take_captures(uint32_t t)
{
    TIM_TypeDef *tim = timers[t].tim;
    for (uint32_t ch = 0; ch < 4; ch++) {
        uint32_t flag = TIM_SR_CC1IF << ch, missed = TIM_SR_CC1OF << ch;
        if (!(timers[t].users >> ch & 1) || !(tim->SR & flag)) continue;
        uint32_t edge = (&tim->CCR1)[ch]; /* clears the flag */
        bool high = pin_port(captures[t][ch].pin)->IDR >> captures[t][ch].pin % 16 & 1;
        uint32_t since = tim->CNT - edge, status = tim->SR;
        uint64_t at = hal_microseconds() - (t == CLOCK_TIMER || timers[t].tim == TIM5 ? since : since & 0xFFFF);
        if (status & (missed | flag)) { /* too fast: what the pin says is not about this edge */
            tim->SR = ~missed;
            captures[t][ch].high = false;
        } else if (high) {
            captures[t][ch].high = true;
            captures[t][ch].edge = edge;
            captures[t][ch].start = at;
        } else if (captures[t][ch].high) {
            captures[t][ch].high = false;
            uint32_t width = between(captures[t][ch].edge, edge, at - captures[t][ch].start);
            if (width < captures[t][ch].min || width > captures[t][ch].max) continue;
            uint64_t period = captures[t][ch].start - captures[t][ch].last;
            HalPulse *p = &captures[t][ch].pulse;
            p->period = p->width && period < 1u << 30 ? between(captures[t][ch].last_edge, captures[t][ch].edge, period) : 0;
            p->width = width;
            p->end = at;
            captures[t][ch].last = captures[t][ch].start;
            captures[t][ch].last_edge = captures[t][ch].edge;
        }
    }
}
void clock_captures(void) { take_captures(CLOCK_TIMER); }

static void captures_release(uint32_t pin)
{
    for (uint32_t t = 0; t < NTIMERS; t++)
        for (uint32_t ch = 0; ch < 4; ch++) {
            if (timers[t].use != T_PULSES || !(timers[t].users >> ch & 1) || captures[t][ch].pin != pin) continue;
            uint32_t mask = __get_PRIMASK();
            __disable_irq(); /* the alarm uses these registers of TIM2 too */
            timers[t].tim->DIER &= ~(TIM_DIER_CC1IE << ch);
            timers[t].tim->CCER &= ~(15u << ch * 4);
            timers[t].users &= (uint8_t)~(1u << ch);
            __set_PRIMASK(mask);
        }
}

/* Whether this channel could be used for that */
static bool channel_free(uint32_t t, uint32_t ch, TimerUse use)
{
    return !timers[t].users || (timers[t].use == use && !(timers[t].users >> ch & 1));
}

const char *hal_pulses(uint32_t pin, uint32_t min_us, uint32_t max_us)
{
    int t = -1;
    uint32_t ch = 0;
    bool possible = false;
    if (!pin_usable(pin)) return "this pin cannot measure pulses; the README has a list";
    timer_release(pin);
    for (uint32_t i = 0; i < NCLOCK; i++) {
        if (clock_pins[i].pin != pin) continue;
        possible = true;
        if (channel_free(CLOCK_TIMER, clock_pins[i].channel, T_PULSES)) { t = CLOCK_TIMER; ch = clock_pins[i].channel; }
    }
    for (uint32_t i = 0; i < NPWM && t < 0; i++) {
        if (pwm_pins[i].pin != pin) continue;
        possible = true;
        if (channel_free(pwm_pins[i].timer, pwm_pins[i].channel, T_PULSES)) { t = pwm_pins[i].timer; ch = pwm_pins[i].channel; }
    }
    if (!possible) return "this pin cannot measure pulses; the README has a list";
    if (t < 0) return "the timer of this pin is in use for something else";
    TIM_TypeDef *tim = timers[t].tim;
    if (!timers[t].users && t != CLOCK_TIMER) {
        timer_reset((uint32_t)t);
        timers[t].use = T_PULSES;
        tim->PSC = timer_clock((uint32_t)t) / 1000000 - 1;
        tim->ARR = tim == TIM5 ? 0xFFFFFFFF : 0xFFFF;
        tim->EGR = TIM_EGR_UG;
        tim->SR = 0;
        tim->CR1 = TIM_CR1_CEN;
        NVIC_SetPriority(timers[t].irq, 1);
        NVIC_EnableIRQ(timers[t].irq);
    }
    connect(pin, timers[t].function, false);
    pin_port(pin)->PUPDR |= 2u << pin % 16 * 2; /* down, so that nothing connected means no pulses */
    memset(&captures[t][ch], 0, sizeof captures[t][ch]);
    captures[t][ch].pin = (uint8_t)pin;
    captures[t][ch].min = min_us;
    captures[t][ch].max = max_us;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    volatile uint32_t *mode = ch < 2 ? &tim->CCMR1 : &tim->CCMR2;
    *mode = (*mode & ~(0xFFu << ch % 2 * 8)) | 0x31u << ch % 2 * 8; /* its own pin, if stable for 8 cycles */
    tim->CCER |= 11u << ch * 4;                                     /* both edges */
    (void)(&tim->CCR1)[ch];
    tim->SR = ~((TIM_SR_CC1IF | TIM_SR_CC1OF) << ch);
    timers[t].users |= (uint8_t)(1u << ch);
    tim->DIER |= TIM_DIER_CC1IE << ch;
    __set_PRIMASK(mask);
    return NULL;
}

bool hal_pulse(uint32_t pin, HalPulse *pulse)
{
    for (uint32_t t = 0; t < NTIMERS; t++)
        for (uint32_t ch = 0; ch < 4; ch++) {
            if (timers[t].use != T_PULSES || !(timers[t].users >> ch & 1) || captures[t][ch].pin != pin) continue;
            uint32_t mask = __get_PRIMASK();
            __disable_irq();
            *pulse = captures[t][ch].pulse;
            __set_PRIMASK(mask);
            return true;
        }
    return false;
}

/* Encoders. The timer counts every edge of both signals. Most have only 16 bits, so
 * the count is kept here, and brought up to date at least three times each round. */

static struct { uint8_t a, b; uint32_t seen; int32_t count; } encoders[NTIMERS]; /* if timers[].use says so */

static void count_edges(uint32_t t)
{
    TIM_TypeDef *tim = timers[t].tim;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    uint32_t now = tim->CNT, moved = now - encoders[t].seen;
    encoders[t].seen = now;
    encoders[t].count = (int32_t)((uint32_t)encoders[t].count + (tim == TIM5 ? moved : (uint32_t)(int16_t)moved));
    __set_PRIMASK(mask);
}

static int encoder_timer(uint32_t pin) /* or -1 */
{
    for (uint32_t t = 0; t < CLOCK_TIMER; t++)
        if (timers[t].use == T_ENCODER && timers[t].users && (encoders[t].a == pin || encoders[t].b == pin)) return (int)t;
    return -1;
}

const char *hal_encoder(uint32_t a, uint32_t b)
{
    int t = -1;
    bool swapped = false;
    for (uint32_t i = 0; i < NPWM; i++)
        for (uint32_t k = 0; k < NPWM; k++) {
            if (pwm_pins[i].pin != a || pwm_pins[k].pin != b || pwm_pins[i].timer != pwm_pins[k].timer) continue;
            if (pwm_pins[i].channel + pwm_pins[k].channel != 1 || timers[pwm_pins[i].timer].tim == TIM12) continue;
            t = pwm_pins[i].timer;
            swapped = pwm_pins[i].channel == 1;
        }
    if (t < 0) return "these pins cannot read an encoder; the README has a list";
    timer_release(a);
    timer_release(b);
    if (timers[t].users) return "the timer of these pins is in use for something else";
    TIM_TypeDef *tim = timers[t].tim;
    bool wide = tim == TIM5;
    timer_reset((uint32_t)t);
    connect(a, timers[t].function, true); /* many have open outputs */
    connect(b, timers[t].function, true);
    encoders[t].a = (uint8_t)a;
    encoders[t].b = (uint8_t)b;
    encoders[t].seen = 0;
    encoders[t].count = 0;
    timers[t].use = T_ENCODER;
    timers[t].users = 3;
    tim->PSC = 0;
    tim->ARR = wide ? 0xFFFFFFFF : 0xFFFF;
    tim->CCR3 = wide ? 0x55555555 : 0x5555;
    tim->CCR4 = wide ? 0xAAAAAAAA : 0xAAAA;
    tim->CCMR1 = 0x3131;                     /* their own pins, if stable for 8 cycles */
    tim->CCER = swapped ? TIM_CCER_CC1P : 0; /* one signal upside down is the other direction */
    tim->SMCR = 3;                           /* edges of both */
    tim->EGR = TIM_EGR_UG;
    tim->SR = 0;
    tim->DIER = TIM_DIER_UIE | TIM_DIER_CC3IE | TIM_DIER_CC4IE;
    tim->CR1 = TIM_CR1_CEN;
    NVIC_SetPriority(timers[t].irq, 1);
    NVIC_SetPriority(timers[t].irq2, 1);
    NVIC_EnableIRQ(timers[t].irq);
    NVIC_EnableIRQ(timers[t].irq2);
    return NULL;
}
bool hal_encoder_read(uint32_t a, int32_t *count)
{
    int t = encoder_timer(a);
    if (t < 0 || encoders[t].a != a) return false;
    count_edges((uint32_t)t);
    *count = encoders[t].count;
    return true;
}
bool hal_encoder_set(uint32_t a, int32_t count)
{
    int t = encoder_timer(a);
    if (t < 0 || encoders[t].a != a) return false;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    count_edges((uint32_t)t);
    encoders[t].count = count;
    __set_PRIMASK(mask);
    return true;
}

void timer_release(uint32_t pin)
{
    pwm_release(pin);
    captures_release(pin);
    int t = encoder_timer(pin);
    if (t >= 0) timer_reset((uint32_t)t);
}

static void timer_interrupt(uint32_t t)
{
    if (timers[t].use == T_ENCODER) {
        timers[t].tim->SR = 0;
        if (timers[t].users) count_edges(t);
    } else if (timers[t].use == T_PULSES) {
        take_captures(t);
    }
    __DSB();
}
void TIM1_CC_IRQHandler(void) { timer_interrupt(0); }
void TIM1_UP_TIM10_IRQHandler(void) { timer_interrupt(0); }
void TIM3_IRQHandler(void) { timer_interrupt(1); }
void TIM4_IRQHandler(void) { timer_interrupt(2); }
void TIM5_IRQHandler(void) { timer_interrupt(3); }
void TIM8_CC_IRQHandler(void) { timer_interrupt(4); }
void TIM8_UP_TIM13_IRQHandler(void) { timer_interrupt(4); }
void TIM8_BRK_TIM12_IRQHandler(void) { timer_interrupt(5); }

/* ---- Analog --------------------------------------------------------------- */

static uint32_t convert(uint32_t channel)
{
    ADC1->SQR3 = channel;
    ADC1->SR = 0;
    ADC1->CR2 |= ADC_CR2_SWSTART;
    while (!(ADC1->SR & ADC_SR_EOC)) {}
    return ADC1->DR;
}

const char *hal_analog(uint32_t pin, bool millivolts, int32_t *value)
{
    uint32_t channel = pin <= P(A, 7) ? pin : pin == P(B, 0) || pin == P(B, 1) ? 8 + pin % 16 : pin >= P(C, 0) && pin <= P(C, 5) ? 10 + pin % 16 : 99;
    if (channel == 99) return "this is not an analog pin";
    if (!(RCC->APB2ENR & RCC_APB2ENR_ADC1EN)) {
        RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
        (void)RCC->APB2ENR;
        ADC->CCR = ADC_CCR_ADCPRE_0 | ADC_CCR_TSVREFE; /* 21 MHz */
        ADC1->SMPR1 = 0x4924924 | 7 << 21; /* 84 cycles, 4 microseconds; for the reference 480 */
        ADC1->SMPR2 = 0x24924924;
        ADC1->CR2 = ADC_CR2_ADON;
        port_delay(1);
    }
    GPIO_TypeDef *port = pin_port(pin);
    if ((port->MODER >> pin % 16 * 2 & 3) != 3) {
        hal_pin_mode(pin, HAL_INPUT);
        port->MODER |= 3u << pin % 16 * 2;
    }
    uint32_t raw = convert(channel);
    /* The factory measured the reference at 3.3 V, so this does not depend on the supply. */
    if (millivolts) raw = (raw * 3300u + 2048) / 4095 * *(const uint16_t *)0x1FFF7A2A / convert(17);
    *value = (int32_t)raw;
    return NULL;
}

/* ---- SPI ------------------------------------------------------------------ */

static const struct { uint8_t pin, unit, role, function; } spi_pins[] = { /* roles: clock, out, in */
    {P(A, 5), 0, 0, 5}, {P(B, 3), 0, 0, 5}, {P(A, 7), 0, 1, 5}, {P(B, 5), 0, 1, 5}, {P(A, 6), 0, 2, 5}, {P(B, 4), 0, 2, 5},
    {P(B, 10), 1, 0, 5}, {P(B, 13), 1, 0, 5}, {P(B, 15), 1, 1, 5}, {P(C, 3), 1, 1, 5}, {P(B, 14), 1, 2, 5}, {P(C, 2), 1, 2, 5},
    {P(C, 10), 2, 0, 6}, {P(B, 3), 2, 0, 6}, {P(C, 12), 2, 1, 6}, {P(B, 5), 2, 1, 6}, {P(C, 11), 2, 2, 6}, {P(B, 4), 2, 2, 6},
};
static int spi_pin(uint32_t pin, uint32_t unit, uint32_t role)
{
    for (uint32_t i = 0; i < sizeof spi_pins / sizeof spi_pins[0]; i++)
        if (spi_pins[i].pin == pin && spi_pins[i].unit == unit && spi_pins[i].role == role) return spi_pins[i].function;
    return -1;
}

const char *hal_spi(const HalSpi *s, const uint8_t *out, uint8_t *in, size_t n)
{
    static SPI_TypeDef *const units[] = {SPI1, SPI2, SPI3};
    uint32_t unit = 0;
    int clock = -1, mosi = -1, miso = -1;
    for (; unit < 3; unit++) {
        clock = spi_pin(s->sck, unit, 0);
        mosi = s->mosi == HAL_NO_PIN ? 0 : spi_pin(s->mosi, unit, 1);
        miso = s->miso == HAL_NO_PIN ? 0 : spi_pin(s->miso, unit, 2);
        if (clock >= 0 && mosi >= 0 && miso >= 0) break;
    }
    if (unit == 3) return "these pins cannot do SPI together; the README has a list";
    SPI_TypeDef *spi = units[unit];
    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN | RCC_APB1ENR_SPI3EN;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;
    uint32_t hz = (unit ? APB1 : APB2) / 2, divide = 0;
    while (hz > s->hz && divide < 7) {
        hz /= 2;
        divide++;
    }
    if (hz > s->hz) return "this SPI frequency is too low";
    uint32_t control = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | divide << SPI_CR1_BR_Pos | s->mode;
    if (spi->CR1 != (control | SPI_CR1_SPE)) {
        /* Hold the clock line at its new idle level meanwhile. */
        GPIO_TypeDef *port = pin_port(s->sck);
        uint32_t bit = s->sck % 16;
        bool hold = connected(s->sck, (uint32_t)clock);
        if (hold) {
            port->BSRR = 1u << (s->mode & 2 ? bit : bit + 16);
            port->MODER ^= 3u << bit * 2; /* 2, the SPI's, to 1, an output */
        }
        spi->CR1 &= ~SPI_CR1_SPE;
        spi->CR1 = control;
        if (hold) port->MODER ^= 3u << bit * 2;
    }
    if (!connected(s->sck, (uint32_t)clock)) connect(s->sck, (uint32_t)clock, false);
    if (mosi && !connected(s->mosi, (uint32_t)mosi)) connect(s->mosi, (uint32_t)mosi, false);
    if (miso && !connected(s->miso, (uint32_t)miso)) connect(s->miso, (uint32_t)miso, true);
    /* Only now: it gets its own clock back from the pin, and would count the
     * edge when that is connected. */
    spi->CR1 = control | SPI_CR1_SPE;
    (void)spi->DR;
    for (size_t i = 0; i < n; i++) {
        *(volatile uint8_t *)&spi->DR = out ? out[i] : 0;
        while (!(spi->SR & SPI_SR_RXNE)) {}
        uint8_t byte = (uint8_t)spi->DR;
        if (in) in[i] = byte;
    }
    while (spi->SR & SPI_SR_BSY) {}
    return NULL;
}

/* ---- Serial ports --------------------------------------------------------- */

#define SLOTS 3
#define RX 2048 /* powers of two. At 1 Mbaud this is 20 ms, for a garbage collection or so */
#define TX 256
typedef struct {
    volatile uint32_t in, out, tx_in, tx_out;
    void (*received)(void *ctx, uint32_t port);
    void *ctx;
    bool used;
    bool half; /* does not hear itself */
    GPIO_TypeDef *direction; /* or NULL */
    uint32_t direction_bit;
    uint8_t rx[RX], tx[TX];
} Serial;
static Serial slots[SLOTS];
static Serial *serial[6]; /* of a unit, if it is open */
static const struct { USART_TypeDef *usart; IRQn_Type irq; } units[6] = {
    {USART1, USART1_IRQn}, {USART2, USART2_IRQn}, {USART3, USART3_IRQn}, {UART4, UART4_IRQn}, {UART5, UART5_IRQn}, {USART6, USART6_IRQn},
};
static const struct { uint8_t tx, rx, unit; } serial_pins[] = {
    {P(A, 9), P(A, 10), 0}, {P(B, 6), P(B, 7), 0}, {P(A, 2), P(A, 3), 1}, {P(B, 10), P(B, 11), 2}, {P(C, 10), P(C, 11), 2},
    {P(A, 0), P(A, 1), 3}, {P(C, 10), P(C, 11), 3}, {P(C, 6), P(C, 7), 5},
};

/* For a half-duplex port: with its interrupt disabled, or from that. */
static void sending(USART_TypeDef *u, const Serial *s, bool on)
{
    if (on) {
        if (s->direction) s->direction->BSRR = s->direction_bit;
        u->CR1 = (u->CR1 & ~(USART_CR1_RE | USART_CR1_TCIE)) | USART_CR1_TXEIE;
    } else {
        if (s->direction) s->direction->BSRR = s->direction_bit << 16;
        u->CR1 = (u->CR1 & ~USART_CR1_TCIE) | USART_CR1_RE;
    }
}

static void serve(uint32_t unit)
{
    USART_TypeDef *u = units[unit].usart;
    Serial *s = serial[unit];
    uint32_t status = u->SR;
    if (status & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t byte = (uint8_t)u->DR; /* reading it clears the errors as well */
        if (s && (status & USART_SR_RXNE) && s->in - s->out < RX) {
            s->rx[s->in % RX] = byte;
            s->in++;
            s->received(s->ctx, unit);
        }
    }
    if ((u->CR1 & USART_CR1_TXEIE) && (status & USART_SR_TXE)) {
        if (s && s->tx_in != s->tx_out) {
            u->DR = s->tx[s->tx_out % TX];
            s->tx_out++;
        } else u->CR1 = (u->CR1 & ~USART_CR1_TXEIE) | (s && s->half ? USART_CR1_TCIE : 0);
    }
    /* The end of the last stop bit. Others may use the bus from now on. */
    if ((u->CR1 & USART_CR1_TCIE) && (u->SR & USART_SR_TC) && s) sending(u, s, false);
    __DSB();
}
void USART1_IRQHandler(void) { serve(0); }
void USART2_IRQHandler(void) { serve(1); }
void USART3_IRQHandler(void) { serve(2); }
void UART4_IRQHandler(void) { serve(3); }
void USART6_IRQHandler(void) { serve(5); }

static bool is_open(uint32_t unit) { return unit < 6 && serial[unit]; }

void hal_uart_close(uint32_t unit)
{
    if (!is_open(unit)) return;
    NVIC_DisableIRQ(units[unit].irq);
    __DSB();
    __ISB();
    units[unit].usart->CR1 = 0;
    if (serial[unit]->direction) serial[unit]->direction->BSRR = serial[unit]->direction_bit << 16;
    serial[unit]->used = false;
    serial[unit] = NULL;
}

const char *hal_uart_open(const HalUart *wanted, void (*received)(void *ctx, uint32_t port), void *ctx, uint32_t *port)
{
    uint32_t tx = wanted->tx, rx = wanted->rx, baud = wanted->baud, direction = wanted->direction, i = 0;
    bool one_wire = rx == HAL_NO_PIN;
    while (i < sizeof serial_pins / sizeof serial_pins[0] && (serial_pins[i].tx != tx || (!one_wire && serial_pins[i].rx != rx))) i++;
    if (i == sizeof serial_pins / sizeof serial_pins[0]) return "these pins cannot be a serial port; the README has a list";
    uint32_t unit = serial_pins[i].unit, clock = unit == 0 || unit == 5 ? APB2 : APB1;
    if (baud > clock / 16 || clock / baud > 0xFFFF) return "this chip cannot do this baud rate on these pins";
    if (direction != HAL_NO_PIN && (direction == tx || direction == rx || !pin_usable(direction))) return "this cannot be the direction pin";
    hal_uart_close(unit);
    Serial *s = NULL;
    for (int k = 0; k < SLOTS && !s; k++)
        if (!slots[k].used) s = &slots[k];
    if (!s) return "no more than 3 serial ports can be open";
    s->in = s->out = s->tx_in = s->tx_out = 0;
    s->received = received;
    s->ctx = ctx;
    s->used = true;
    s->half = one_wire || direction != HAL_NO_PIN;
    s->direction = NULL;
    if (direction != HAL_NO_PIN) {
        s->direction = pin_port(direction);
        s->direction_bit = 1u << direction % 16;
        s->direction->BSRR = s->direction_bit << 16; /* low from the start */
        hal_pin_mode(direction, HAL_OUTPUT);
    }
    serial[unit] = s;
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN | RCC_APB1ENR_USART3EN | RCC_APB1ENR_UART4EN;
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN | RCC_APB2ENR_USART6EN;
    (void)RCC->APB2ENR;
    uint32_t function = unit < 3 ? 7 : 8;
    USART_TypeDef *u = units[unit].usart;
    u->CR1 = 0;
    u->CR3 = one_wire ? USART_CR3_HDSEL : 0;
    u->BRR = (clock + baud / 2) / baud;
    u->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    connect(tx, function, true);
    if (!one_wire) connect(rx, function, true);
    (void)u->SR;
    (void)u->DR;
    NVIC_SetPriority(units[unit].irq, 1);
    NVIC_ClearPendingIRQ(units[unit].irq);
    NVIC_EnableIRQ(units[unit].irq);
    *port = unit;
    return NULL;
}

size_t hal_uart_write(uint32_t unit, const uint8_t *bytes, size_t n)
{
    if (!is_open(unit)) return 0;
    Serial *s = serial[unit];
    size_t done = 0;
    while (done < n && s->tx_in - s->tx_out < TX) {
        s->tx[s->tx_in % TX] = bytes[done++];
        __DMB();
        s->tx_in++;
    }
    NVIC_DisableIRQ(units[unit].irq); /* it changes CR1 too */
    __DSB();
    __ISB();
    if (done && s->half) sending(units[unit].usart, s, true);
    else if (done) units[unit].usart->CR1 |= USART_CR1_TXEIE;
    NVIC_EnableIRQ(units[unit].irq);
    return done;
}
size_t hal_uart_available(uint32_t unit) { return is_open(unit) ? serial[unit]->in - serial[unit]->out : 0; }
size_t hal_uart_read(uint32_t unit, uint8_t *bytes, size_t n)
{
    size_t done = 0;
    while (done < n && hal_uart_available(unit)) {
        Serial *s = serial[unit];
        bytes[done++] = s->rx[s->out % RX];
        __DMB();
        s->out++;
    }
    return done;
}

/* I2C: src/i2c.c does it. */
HalI2cStart hal_i2c_start(const HalI2c *i2c, const uint8_t *out, size_t nout, size_t nin,
                          void (*done)(void *ctx, uint32_t bus), void *ctx, uint32_t *bus)
{
    (void)i2c; (void)out; (void)nout; (void)nin; (void)done; (void)ctx; (void)bus;
    return HAL_I2C_NOT;
}
bool hal_i2c_finish(uint32_t bus, uint8_t *in, size_t nin, const char **error)
{
    (void)bus; (void)in; (void)nin;
    *error = "there is no such bus";
    return true;
}
bool hal_i2c_busy(uint32_t pin) { (void)pin; return false; }
