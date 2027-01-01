/* PWM, analog inputs, SPI and serial ports. */
#include "board.h"
#include "hal.h"
#include "i2c.h"

#include "hardware/structs/adc.h"
#include "hardware/structs/i2c.h"
#include "hardware/structs/iobank0.h"
#include "hardware/structs/padsbank0.h"
#include "hardware/structs/pio.h"
#include "hardware/structs/pwm.h"
#include "hardware/structs/sio.h"
#include "hardware/structs/spi.h"
#include "hardware/structs/timer.h"

#include <string.h>

#define CLOCK (SYS_MHZ * 1000000u)

/* ---- PWM: 8 slices with 2 channels each. Pins 0 and 16 are the same channel. ---- */

static struct { uint32_t hz; uint8_t pin[2]; } slices[8]; /* pin: + 1; 0: free */

void pwm_release(uint32_t pin)
{
    uint32_t slice = pin / 2 % 8, channel = pin % 2;
    if (slices[slice].pin[channel] != pin + 1) return;
    slices[slice].pin[channel] = 0;
    if (!slices[slice].pin[!channel]) pwm_hw->slice[slice].csr = 0;
}

const char *hal_pwm(uint32_t pin, uint32_t hz, uint32_t high_ns)
{
    if (pin >= PINS) return "there is no such pin";
    uint32_t slice = pin / 2 % 8, channel = pin % 2;
    uint8_t mine = slices[slice].pin[channel];
    if (!hz) {
        if (mine == pin + 1) hal_pin_mode(pin, HAL_OUTPUT), hal_pin_write(pin, false);
        return NULL;
    }
    if (mine && mine != pin + 1) return "this pin shares its PWM channel with a pin 16 higher or lower, which is in use";
    if (slices[slice].pin[!channel] && slices[slice].hz != hz) return "this pin shares its frequency with another one, which is in use";
    /* The divider has 4 bits of fraction, and the counter 16 bits. */
    uint32_t divider = (uint32_t)((CLOCK * 16ull + hz * 65535ull - 1) / (hz * 65535ull));
    if (divider < 16) divider = 16;
    if (divider >= 256 * 16) return "this frequency is too low";
    uint32_t period = (uint32_t)((CLOCK * 16ull + hz * (uint64_t)divider / 2) / (hz * (uint64_t)divider));
    if (period < 2) return "this frequency is too high";
    uint64_t high = (high_ns * (uint64_t)SYS_MHZ * 16 + divider * 500) / (divider * 1000ull);
    if (high > period) high = period;
    pwm_slice_hw_t *s = &pwm_hw->slice[slice];
    if (channel) s->cc = (s->cc & 0xFFFF) | (uint32_t)high << 16;
    else s->cc = (s->cc & 0xFFFF0000) | (uint32_t)high;
    if (mine && slices[slice].hz == hz) return NULL;
    s->div = divider;
    s->top = period - 1;
    slices[slice].hz = hz;
    if (mine) return NULL;
    if (!slices[slice].pin[!channel]) {
        s->ctr = 0;
        s->csr = PWM_CH0_CSR_EN_BITS;
    }
    hal_pin_mode(pin, HAL_OUTPUT); /* it is low until the next line, not floating */
    slices[slice].pin[channel] = (uint8_t)(pin + 1);
    pin_function(pin, IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_PWM_A_0, 0);
    return NULL;
}

/* ---- Analog: pins 26 to 29 ------------------------------------------------------- */

const char *hal_analog(uint32_t pin, bool millivolts, int32_t *value)
{
    if (pin < 26 || pin >= PINS) return "this is not an analog pin; those are 26 to 29";
    if (!hal_pin_mode(pin, HAL_INPUT)) return "there is no such pin";
    padsbank0_hw->io[pin] = PADS_BANK0_GPIO0_OD_BITS; /* no digital input, which would load it */
    iobank0_hw->io[pin].ctrl = IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_NULL;
    if (!(adc_hw->cs & ADC_CS_EN_BITS)) {
        adc_hw->cs = ADC_CS_EN_BITS;
        while (!(adc_hw->cs & ADC_CS_READY_BITS)) {}
    }
    adc_hw->cs = ADC_CS_EN_BITS | (pin - 26) << ADC_CS_AINSEL_LSB;
    hw_set_bits(&adc_hw->cs, ADC_CS_START_ONCE_BITS);
    while (!(adc_hw->cs & ADC_CS_READY_BITS)) {}
    *value = (int32_t)adc_hw->result;
    if (millivolts) *value = (*value * 3300 + 2048) / 4096;
    return NULL;
}

/* ---- SPI -------------------------------------------------------------------------- */

/* Which unit a pin belongs to follows from bit 3, and its role from the last two bits. */
static bool spi_pin(uint32_t pin, uint32_t role, uint32_t unit) { return pin < PINS && pin % 4 == role && pin / 8 % 2 == unit; }

const char *hal_sound(const HalSound *s)
{
    return s->rate ? "this chip cannot play sound yet" : NULL;
}
size_t hal_sound_write(const uint8_t *samples, size_t n)
{
    (void)samples, (void)n;
    return 0;
}

#define ONE_LINE "this chip cannot do SPI with four data pins"
const char *hal_spi_quad(const HalSpi *s, const uint8_t *out, size_t n)
{
    (void)s, (void)out, (void)n;
    return ONE_LINE;
}
const char *hal_spi(const HalSpi *spi, const uint8_t *out, uint8_t *in, size_t n)
{
    if (spi->data2 != HAL_NO_PIN) return ONE_LINE;
    uint32_t unit = spi->sck / 8 % 2;
    if (!spi_pin(spi->sck, 2, unit) || (spi->mosi != HAL_NO_PIN && !spi_pin(spi->mosi, 3, unit)) ||
        (spi->miso != HAL_NO_PIN && !spi_pin(spi->miso, 0, unit))) return "these pins cannot be an SPI bus; docs/rp2040.md has a list";
    /* clock / prescale, which is even, / (1 + rate) */
    uint32_t prescale = 2;
    if (!spi->hz) return "this frequency is too low";
    while (prescale <= 254 && CLOCK / prescale / 256 >= spi->hz) prescale += 2;
    if (prescale > 254) return "this frequency is too low";
    uint32_t rate = (CLOCK / prescale + spi->hz - 1) / spi->hz;
    if (!rate) rate = 1;
    spi_hw_t *u = unit ? spi1_hw : spi0_hw;
    uint32_t cr0 = (rate - 1) << SPI_SSPCR0_SCR_LSB | (spi->mode & 1) << SPI_SSPCR0_SPH_LSB | (spi->mode >> 1 & 1) << SPI_SSPCR0_SPO_LSB | 7;
    if (u->cr0 != cr0 || u->cpsr != prescale || !(u->cr1 & SPI_SSPCR1_SSE_BITS)) {
        u->cr1 = 0;
        u->cpsr = prescale;
        u->cr0 = cr0;
        u->cr1 = SPI_SSPCR1_SSE_BITS;
    }
    const uint32_t pins[3] = {spi->sck, spi->mosi, spi->miso};
    for (int i = 0; i < 3; i++)
        if (pins[i] != HAL_NO_PIN && (iobank0_hw->io[pins[i]].ctrl & 31) != IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_SPI0_RX) {
            hal_pin_mode(pins[i], HAL_INPUT); /* no more PWM */
            pin_function(pins[i], IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_SPI0_RX, 0);
        }
    /* No more under way than its queue of 8 can take when an interrupt comes. */
    for (size_t sent = 0, received = 0; received < n;) {
        if (sent < n && sent - received < 8) u->dr = out ? out[sent] : 0, sent++;
        while (received < sent && u->sr & SPI_SSPSR_RNE_BITS) {
            uint8_t byte = (uint8_t)u->dr;
            if (in) in[received] = byte;
            received++;
        }
    }
    return NULL;
}

/* ---- I2C ---------------------------------------------------------------------------
 * The interrupts feed a queue of 16 commands: to send a byte, or to receive one. The
 * clock waits while the queue is empty, so being late does no harm. */

#define FIFO 16
#define I2C_LATE 25000 /* microseconds that a device may hold the clock, all together */
typedef struct {
    volatile bool busy, over; /* over: it has ended, but nobody has asked */
    uint32_t scl, sda, hz;
    uint64_t deadline;
    const char *error;
    size_t nout, nin, asked, received; /* asked: commands */
    uint8_t out[1 + HAL_I2C_MAX], in[HAL_I2C_MAX];
    void (*done)(void *ctx, uint32_t bus);
    void *ctx;
} I2cBus;
static I2cBus i2c_buses[HAL_I2CS];
static i2c_hw_t *i2c_unit(uint32_t bus) { return bus ? i2c1_hw : i2c0_hw; }

/* The timer's second alarm is for the bus that has to be ready first. */
static void i2c_watch(void)
{
    uint64_t first = 0;
    for (uint32_t i = 0; i < HAL_I2CS; i++)
        if (i2c_buses[i].busy && !i2c_buses[i].over && (!first || i2c_buses[i].deadline < first)) first = i2c_buses[i].deadline;
    timer_hw->armed = 2;
    if (!first) return;
    timer_hw->alarm[1] = (uint32_t)first;
    if (hal_microseconds() >= first) NVIC_SetPendingIRQ((IRQn_Type)TIMER_IRQ_1);
}

static void i2c_end(uint32_t bus)
{
    i2c_unit(bus)->intr_mask = 0;
    i2c_buses[bus].over = true;
    i2c_watch();
    i2c_buses[bus].done(i2c_buses[bus].ctx, bus);
}

static void i2c_serve(uint32_t bus)
{
    i2c_hw_t *u = i2c_unit(bus);
    I2cBus *b = &i2c_buses[bus];
    uint32_t status = u->intr_stat;
    if (!b->busy || b->over) {
        u->intr_mask = 0;
        return;
    }
    while (u->rxflr && b->received < b->nin) b->in[b->received++] = (uint8_t)u->data_cmd;
    if (status & I2C_IC_INTR_STAT_R_TX_ABRT_BITS) {
        uint32_t why = u->tx_abrt_source;
        b->error = why & I2C_IC_TX_ABRT_SOURCE_ABRT_7B_ADDR_NOACK_BITS ? i2c_no_answer :
                   why & I2C_IC_TX_ABRT_SOURCE_ABRT_TXDATA_NOACK_BITS ? i2c_refused : i2c_stuck;
        (void)u->clr_tx_abrt;
        u->intr_mask = I2C_IC_INTR_MASK_M_STOP_DET_BITS;
        if (why & I2C_IC_TX_ABRT_SOURCE_ARB_LOST_BITS) i2c_end(bus); /* somebody else has the bus */
        return;
    }
    if (status & I2C_IC_INTR_STAT_R_STOP_DET_BITS) {
        (void)u->clr_stop_det;
        if (!b->error && (b->asked < b->nout + b->nin || b->received < b->nin)) b->error = i2c_stuck;
        i2c_end(bus);
        return;
    }
    /* Never more answers under way than there is room for. */
    size_t all = b->nout + b->nin;
    while (b->asked < all && u->txflr < FIFO && (b->asked < b->nout || b->asked - b->nout - b->received < FIFO)) {
        uint32_t command = b->asked < b->nout ? b->out[b->asked] : I2C_IC_DATA_CMD_CMD_BITS;
        if (b->asked == b->nout && b->nout) command |= I2C_IC_DATA_CMD_RESTART_BITS;
        if (++b->asked == all) command |= I2C_IC_DATA_CMD_STOP_BITS;
        u->data_cmd = command;
    }
    /* With nothing to add, or no room for more answers, an empty queue is no reason to come back. */
    if (b->asked == all || (b->asked >= b->nout && b->asked - b->nout - b->received >= FIFO)) hw_clear_bits(&u->intr_mask, I2C_IC_INTR_MASK_M_TX_EMPTY_BITS);
    else hw_set_bits(&u->intr_mask, I2C_IC_INTR_MASK_M_TX_EMPTY_BITS);
}
void I2C0_IRQHandler(void) { i2c_serve(0); }
void I2C1_IRQHandler(void) { i2c_serve(1); }

void TIMER1_IRQHandler(void)
{
    timer_hw->intr = 2;
    for (uint32_t i = 0; i < HAL_I2CS; i++) {
        if (!i2c_buses[i].busy || i2c_buses[i].over || hal_microseconds() < i2c_buses[i].deadline) continue;
        i2c_unit(i)->enable = 0;
        i2c_buses[i].error = i2c_stuck;
        i2c_end(i);
    }
    i2c_watch();
}

bool hal_i2c_busy(uint32_t pin)
{
    for (uint32_t i = 0; i < HAL_I2CS; i++)
        if (i2c_buses[i].busy && !i2c_buses[i].over && (i2c_buses[i].scl == pin || i2c_buses[i].sda == pin)) return true;
    return false;
}

HalI2cStart hal_i2c_start(const HalI2c *i2c, const uint8_t *out, size_t nout, size_t nin,
                          void (*done)(void *ctx, uint32_t bus), void *ctx, uint32_t *bus)
{
    /* SDA is an even pin and SCL the next, or 4 or so further on; bit 1 is the unit. */
    uint32_t unit = i2c->scl >> 1 & 1;
    if (i2c->scl >= PINS || i2c->sda >= PINS || i2c->scl % 2 == 0 || i2c->sda % 2 || (i2c->sda >> 1 & 1) != unit) return HAL_I2C_NOT;
    if (i2c->address < 8 || i2c->address > 0x77 || nout > sizeof i2c_buses[0].out || nin > HAL_I2C_MAX) return HAL_I2C_NOT;
    I2cBus *b = &i2c_buses[unit];
    if (b->busy && !b->over) return HAL_I2C_BUSY; /* if it is over, whoever wanted it is gone */
    b->busy = false;

    i2c_hw_t *u = i2c_unit(unit);
    const uint32_t pins[2] = {i2c->scl, i2c->sda}, function = IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_I2C0_SDA;
    if (b->scl != i2c->scl || b->sda != i2c->sda) { /* other pins than before: let go of those */
        if (b->hz && (iobank0_hw->io[b->scl].ctrl & 31) == function) hal_pin_mode(b->scl, HAL_INPUT_PULLUP);
        if (b->hz && (iobank0_hw->io[b->sda].ctrl & 31) == function) hal_pin_mode(b->sda, HAL_INPUT_PULLUP);
        b->hz = 0;
    }
    bool changed = false;
    for (int i = 0; i < 2; i++) {
        if ((iobank0_hw->io[pins[i]].ctrl & 31) == function) continue;
        hal_pin_mode(pins[i], HAL_INPUT_PULLUP);
        changed = true;
    }
    if (changed) hal_pace(0), hal_pace(10000); /* the resistors need a moment */
    if (!(sio_hw->gpio_in >> i2c->scl & 1) || !(sio_hw->gpio_in >> i2c->sda & 1)) return HAL_I2C_NOT;
    if (changed || b->hz != i2c->hz) {
        /* As Raspberry Pi's SDK does it: low for 3/5 of the time */
        uint32_t period = (CLOCK + i2c->hz / 2) / i2c->hz, low = period * 3 / 5, high = period - low;
        if (high > 0xFFFF || low > 0xFFFF) return HAL_I2C_NOT;
        u->enable = 0;
        u->con = I2C_IC_CON_SPEED_VALUE_FAST << I2C_IC_CON_SPEED_LSB | I2C_IC_CON_MASTER_MODE_BITS | I2C_IC_CON_IC_SLAVE_DISABLE_BITS |
                 I2C_IC_CON_IC_RESTART_EN_BITS;
        u->fs_scl_hcnt = high;
        u->fs_scl_lcnt = low;
        u->fs_spklen = low < 16 ? 1 : low / 16 > 255 ? 255 : low / 16;
        hw_write_masked(&u->sda_hold, i2c->hz < 1000000 ? CLOCK / 10000000 * 3 + 1 : CLOCK / 25000000 * 3 + 1, I2C_IC_SDA_HOLD_IC_SDA_TX_HOLD_BITS);
        u->tx_tl = 4;
        u->rx_tl = FIFO / 2 - 1; /* the rest is taken at the end */
        for (int i = 0; i < 2; i++) pin_function(pins[i], function, PADS_BANK0_GPIO0_PUE_BITS);
    }
    b->scl = i2c->scl;
    b->sda = i2c->sda;
    b->hz = i2c->hz;
    b->error = NULL;
    b->nout = nout;
    b->nin = nin;
    b->asked = b->received = 0;
    memcpy(b->out, out, nout);
    b->done = done;
    b->ctx = ctx;
    b->deadline = hal_microseconds() + I2C_LATE + (uint64_t)(nout + nin + 2) * 10 * 1000000 / i2c->hz;
    u->intr_mask = 0;
    u->enable = 0;
    u->tar = i2c->address;
    u->enable = 1;
    (void)u->clr_intr;
    (void)u->clr_tx_abrt;
    b->over = false;
    b->busy = true;
    *bus = unit;
    const uint8_t irqs[] = {I2C0_IRQ, I2C1_IRQ, TIMER_IRQ_1};
    for (int i = 0; i < 3; i++) {
        NVIC_SetPriority((IRQn_Type)irqs[i], 1);
        NVIC_EnableIRQ((IRQn_Type)irqs[i]);
    }
    hw_set_bits(&timer_hw->inte, 2);
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    i2c_watch();
    u->intr_mask = I2C_IC_INTR_MASK_M_TX_ABRT_BITS | I2C_IC_INTR_MASK_M_STOP_DET_BITS | I2C_IC_INTR_MASK_M_RX_FULL_BITS | I2C_IC_INTR_MASK_M_TX_EMPTY_BITS;
    __set_PRIMASK(mask);
    return HAL_I2C_STARTED;
}

bool hal_i2c_finish(uint32_t bus, uint8_t *in, size_t nin, const char **error)
{
    I2cBus *b = &i2c_buses[bus];
    if (b->busy && !b->over) return false;
    *error = b->busy ? b->error : "there is no transfer on this bus";
    b->busy = false;
    memcpy(in, b->in, nin);
    return true;
}

/* ---- Serial ports ------------------------------------------------------------------
 * PIO 1 does them, on any pins: state machine 2n sends for port n, and 2n + 1 receives.
 * It switches the direction pin itself, straight after the last stop bit. Its own UARTs
 * could only do that with an interrupt, which may come late. */

/* 8 cycles for each bit. The side pin is the direction. */
#define SIDE 0x1000
#define WAIT(n) ((n) << 8)
#define SET_X(n) (0xE020 | (n))
#define SET_PINS(n) (0xE000 | (n))
#define JMP(to) (0x0000 | (to))
#define JMP_NOT_X(to) (0x0020 | (to))
#define JMP_X_DEC(to) (0x0040 | (to))
#define JMP_PIN(to) (0x00C0 | (to))
#define PULL_BLOCK 0x80A0
#define NOP 0xA042
#define OUT_PINS_1 0x6001
#define IN_PINS_1 0x4001
#define MOV_X_STATUS 0xA025
#define MOV_ISR_NULL 0xA0C3
#define PUSH_NOBLOCK 0x8000
#define WAIT_PIN_LOW 0x2020
enum { SEND_START = 0, SEND_BYTE = 2, SEND_BIT = 4, SEND_MORE = 10, SEND_END = 12, RECEIVE_START = SEND_END, RECEIVE_BIT = RECEIVE_START + 3, PROGRAM_END = RECEIVE_START + 8 };
static const uint16_t programs[] = {
    /* idle: */ PULL_BLOCK,
    /* one bit of rest for the driver of the bus */ NOP | SIDE | WAIT(7),
    /* byte: the start bit */ SET_PINS(0) | SIDE | WAIT(6),
    SET_X(7) | SIDE,
    /* bit: */ OUT_PINS_1 | SIDE | WAIT(6),
    JMP_X_DEC(SEND_BIT) | SIDE,
    /* the stop bit */ SET_PINS(1) | SIDE | WAIT(3),
    MOV_X_STATUS | SIDE, /* 0 if there is another byte */
    JMP_NOT_X(SEND_MORE) | SIDE,
    JMP(SEND_START) | SIDE | WAIT(1),
    /* more: */ PULL_BLOCK | SIDE,
    JMP(SEND_BYTE) | SIDE,

    MOV_ISR_NULL,
    WAIT_PIN_LOW,
    /* to the middle of the first bit */ SET_X(7) | WAIT(10),
    /* bit: */ IN_PINS_1,
    JMP_X_DEC(RECEIVE_BIT) | WAIT(6),
    /* the stop bit */ IN_PINS_1,
    /* drop what this port sends itself */ JMP_PIN(RECEIVE_START),
    PUSH_NOBLOCK,
};
_Static_assert(sizeof programs / 2 == PROGRAM_END && PROGRAM_END <= 32, "it has to fit");

#define PORTS 2
#define RX 2048 /* powers of two. At 1 Mbaud this is 20 ms, for a garbage collection or so */
#define TX 256
typedef struct {
    volatile uint32_t in, out, tx_in, tx_out;
    void (*received)(void *ctx, uint32_t port);
    void *ctx;
    bool open;
    uint32_t tx_pin, direction;
    uint8_t rx[RX], tx[TX];
} Serial;
static Serial serial[PORTS];

#define SENDER(port) (2 * (port))
#define RECEIVER(port) (2 * (port) + 1)
#define SEND_INTERRUPT(port) (1u << (PIO_INTR_SM0_TXNFULL_LSB + SENDER(port)))
#define RECEIVE_INTERRUPT(port) (1u << (PIO_INTR_SM0_RXNEMPTY_LSB + RECEIVER(port)))

void __not_in_flash_func(PIO1_IRQHandler)(void)
{
    for (uint32_t port = 0; port < PORTS; port++) {
        Serial *s = &serial[port];
        if (!s->open) continue;
        bool any = false;
        while (!(pio1_hw->fstat & 1u << (PIO_FSTAT_RXEMPTY_LSB + RECEIVER(port)))) {
            uint32_t bits = pio1_hw->rxf[RECEIVER(port)] >> 23; /* 8 of the byte, then the stop bit */
            if (!(bits & 0x100) || s->in - s->out >= RX) continue; /* a break or noise, or no room */
            s->rx[s->in % RX] = (uint8_t)bits;
            s->in++;
            any = true;
        }
        if (any) s->received(s->ctx, port);
        while (s->tx_in != s->tx_out && !(pio1_hw->fstat & 1u << (PIO_FSTAT_TXFULL_LSB + SENDER(port)))) {
            pio1_hw->txf[SENDER(port)] = s->tx[s->tx_out % TX];
            s->tx_out++;
        }
        if (s->tx_in == s->tx_out) hw_clear_bits(&pio1_hw->inte0, SEND_INTERRUPT(port));
    }
}

static bool is_open(uint32_t port) { return port < PORTS && serial[port].open; }

void hal_uart_close(uint32_t port)
{
    if (!is_open(port)) return;
    NVIC_DisableIRQ((IRQn_Type)PIO1_IRQ_0);
    __DSB();
    __ISB();
    Serial *s = &serial[port];
    s->open = false;
    hw_clear_bits(&pio1_hw->inte0, SEND_INTERRUPT(port) | RECEIVE_INTERRUPT(port));
    hw_clear_bits(&pio1_hw->ctrl, 1u << SENDER(port) | 1u << RECEIVER(port));
    hal_pin_mode(s->tx_pin, HAL_INPUT_PULLUP); /* the bus is idle */
    if (s->direction != HAL_NO_PIN) {
        hal_pin_mode(s->direction, HAL_OUTPUT);
        hal_pin_write(s->direction, false);
    }
    NVIC_EnableIRQ((IRQn_Type)PIO1_IRQ_0);
}

static void run_now(uint32_t machine, uint32_t instruction) { pio1_hw->sm[machine].instr = instruction; }

const char *hal_uart_open(const HalUart *wanted, void (*received)(void *ctx, uint32_t port), void *ctx, uint32_t *port)
{
    uint32_t tx = wanted->tx, rx = wanted->rx, baud = wanted->baud, direction = wanted->direction, p = PORTS;
    if (rx == HAL_NO_PIN) return "a port on one wire does not work on the RP2040 yet";
    if (tx >= PINS || rx >= PINS) return "there is no such pin";
    if (direction != HAL_NO_PIN && (direction == tx || direction == rx || direction >= PINS)) return "this cannot be the direction pin";
    uint64_t divider = baud ? (CLOCK * 256ull / 8 + baud / 2) / baud : 0; /* 16 bits and 8 bits of fraction */
    if (divider < 256 || divider > 0xFFFFFF) return "this chip cannot do this baud rate";
    /* The same pins again are the same port. */
    for (uint32_t i = PORTS; i-- > 0;)
        if (!serial[i].open) p = i;
    for (uint32_t i = 0; i < PORTS; i++)
        if (serial[i].open && serial[i].tx_pin == tx) p = i;
    if (p == PORTS) return "no more than 2 serial ports can be open";
    hal_uart_close(p);
    Serial *s = &serial[p];
    s->in = s->out = s->tx_in = s->tx_out = 0;
    s->received = received;
    s->ctx = ctx;
    s->tx_pin = tx;
    s->direction = direction;

    for (uint32_t i = 0; i < PROGRAM_END; i++) pio1_hw->instr_mem[i] = programs[i];
    /* Nobody has pin 31, so that is where a direction goes that is not wanted, and it reads as low. */
    uint32_t side = direction == HAL_NO_PIN ? 31 : direction, out = SENDER(p), in = RECEIVER(p);
    pio_sm_hw_t *sender = &pio1_hw->sm[out], *receiver = &pio1_hw->sm[in];
    sender->clkdiv = receiver->clkdiv = (uint32_t)divider << PIO_SM0_CLKDIV_FRAC_LSB;
    sender->execctrl = (uint32_t)(SEND_END - 1) << PIO_SM0_EXECCTRL_WRAP_TOP_LSB | 1u << PIO_SM0_EXECCTRL_STATUS_N_LSB; /* status: is its queue empty? */
    receiver->execctrl = (uint32_t)(PROGRAM_END - 1) << PIO_SM0_EXECCTRL_WRAP_TOP_LSB | (uint32_t)RECEIVE_START << PIO_SM0_EXECCTRL_WRAP_BOTTOM_LSB |
                         side << PIO_SM0_EXECCTRL_JMP_PIN_LSB;
    /* Clearing FJOIN empties the queues; then each has all 8 places for one direction. */
    sender->shiftctrl = receiver->shiftctrl = 0;
    sender->shiftctrl = PIO_SM0_SHIFTCTRL_FJOIN_TX_BITS | PIO_SM0_SHIFTCTRL_OUT_SHIFTDIR_BITS;
    receiver->shiftctrl = PIO_SM0_SHIFTCTRL_FJOIN_RX_BITS | PIO_SM0_SHIFTCTRL_IN_SHIFTDIR_BITS;
    receiver->pinctrl = rx << PIO_SM0_PINCTRL_IN_BASE_LSB;
    hw_set_bits(&pio1_hw->ctrl, 1u << (PIO_CTRL_SM_RESTART_LSB + out) | 1u << (PIO_CTRL_SM_RESTART_LSB + in) |
                                    1u << (PIO_CTRL_CLKDIV_RESTART_LSB + out) | 1u << (PIO_CTRL_CLKDIV_RESTART_LSB + in));
    /* The levels first, then the outputs: the bus sees nothing. */
    if (direction != HAL_NO_PIN) {
        sender->pinctrl = 1u << PIO_SM0_PINCTRL_SET_COUNT_LSB | direction << PIO_SM0_PINCTRL_SET_BASE_LSB;
        run_now(out, SET_PINS(0));
        run_now(out, 0xE081); /* set pindirs, 1 */
        hal_pin_mode(direction, HAL_INPUT_PULLDOWN);
        pin_function(direction, IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_PIO1_0, 0);
    }
    sender->pinctrl = 1u << PIO_SM0_PINCTRL_SET_COUNT_LSB | tx << PIO_SM0_PINCTRL_SET_BASE_LSB;
    run_now(out, SET_PINS(1));
    run_now(out, 0xE081);
    hal_pin_mode(tx, HAL_INPUT_PULLUP);
    pin_function(tx, IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_PIO1_0, PADS_BANK0_GPIO0_PUE_BITS);
    /* What sends to rx may be this chip too. Then it is an output already. */
    if ((iobank0_hw->io[rx].ctrl & 31) != IO_BANK0_GPIO0_CTRL_FUNCSEL_VALUE_PIO1_0) {
        hal_pin_mode(rx, HAL_INPUT_PULLUP);
    }
    sender->pinctrl = 1u << PIO_SM0_PINCTRL_SET_COUNT_LSB | tx << PIO_SM0_PINCTRL_SET_BASE_LSB | 1u << PIO_SM0_PINCTRL_OUT_COUNT_LSB |
                      tx << PIO_SM0_PINCTRL_OUT_BASE_LSB | 1u << PIO_SM0_PINCTRL_SIDESET_COUNT_LSB | side << PIO_SM0_PINCTRL_SIDESET_BASE_LSB;
    run_now(out, JMP(SEND_START));
    run_now(in, JMP(RECEIVE_START));
    s->open = true;
    hw_set_bits(&pio1_hw->ctrl, 1u << out | 1u << in);
    hw_set_bits(&pio1_hw->inte0, RECEIVE_INTERRUPT(p));
    NVIC_SetPriority((IRQn_Type)PIO1_IRQ_0, 0); /* its queue holds 80 us at 1 Mbaud */
    NVIC_EnableIRQ((IRQn_Type)PIO1_IRQ_0);
    *port = p;
    return NULL;
}

size_t hal_uart_write(uint32_t port, const uint8_t *bytes, size_t n)
{
    if (!is_open(port)) return 0;
    Serial *s = &serial[port];
    size_t done = 0;
    while (done < n && s->tx_in - s->tx_out < TX) {
        s->tx[s->tx_in % TX] = bytes[done++];
        __DMB();
        s->tx_in++;
    }
    if (done) hw_set_bits(&pio1_hw->inte0, SEND_INTERRUPT(port));
    return done;
}
size_t hal_uart_available(uint32_t port) { return is_open(port) ? serial[port].in - serial[port].out : 0; }
size_t hal_uart_read(uint32_t port, uint8_t *bytes, size_t n)
{
    size_t done = 0;
    while (done < n && hal_uart_available(port)) {
        Serial *s = &serial[port];
        bytes[done++] = s->rx[s->out % RX];
        __DMB();
        s->out++;
    }
    return done;
}
