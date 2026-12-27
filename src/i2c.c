/* I2C, done by switching two pins, so that it works on all pins of all chips.
 * Nothing else runs during a transfer: 14 bytes take 0.4 ms at 400 kHz. */
#include "i2c.h"
#include "hal.h"

#define STRETCH 25000 /* microseconds that a device may hold the clock */
static const char stuck[] = "the I2C lines do not go high; are there pull-up resistors?";
static const char no_answer[] = "no I2C device answers at this address";
static const char refused[] = "the I2C device did not accept a byte";

typedef struct { uint32_t scl, sda, half; bool failed; } Bus;

static void wait_half(const Bus *b) { hal_pace(b->half); }

static void clock_high(Bus *b)
{
    hal_line(b->scl, true);
    if (!hal_line_read(b->scl)) {
        uint64_t end = hal_microseconds() + STRETCH;
        while (!hal_line_read(b->scl)) {
            if (hal_microseconds() < end) continue;
            b->failed = true;
            return;
        }
        hal_pace(0); /* the time counts from here */
    }
    wait_half(b);
}
static void clock_low(Bus *b)
{
    hal_line(b->scl, false);
    wait_half(b);
}

static bool one_bit(Bus *b, bool bit)
{
    hal_line(b->sda, bit);
    wait_half(b);
    clock_high(b);
    bool got = hal_line_read(b->sda);
    hal_line(b->scl, false);
    return got;
}

/* Both lines are high, or the clock is low if this is another one. */
static void start(Bus *b)
{
    hal_line(b->sda, true);
    wait_half(b);
    clock_high(b);
    hal_line(b->sda, false);
    wait_half(b);
    clock_low(b);
}
static void stop(Bus *b)
{
    hal_line(b->sda, false);
    wait_half(b);
    clock_high(b);
    hal_line(b->sda, true);
    wait_half(b);
}

static bool put_byte(Bus *b, uint8_t byte) /* was it acknowledged? */
{
    for (int i = 7; i >= 0 && !b->failed; i--) one_bit(b, byte >> i & 1);
    return !one_bit(b, true) && !b->failed;
}
static uint8_t get_byte(Bus *b, bool more)
{
    uint8_t byte = 0;
    for (int i = 0; i < 8 && !b->failed; i++) byte = (uint8_t)(byte << 1 | one_bit(b, true));
    one_bit(b, !more);
    return byte;
}

const char *i2c_transfer(uint32_t scl, uint32_t sda, uint32_t hz, uint32_t address,
                         const uint8_t *reg, const uint8_t *out, size_t nout, uint8_t *in, size_t nin, bool *there)
{
    if (scl == sda || !hal_line_open(scl) || !hal_line_open(sda)) return "I2C needs two pins, and not those that the system needs";
    Bus b = {.scl = scl, .sda = sda, .half = 500000000 / hz};
    const char *error = NULL;
    hal_pace(0);
    wait_half(&b);
    /* After a restart in the middle of a transfer, a device may still be sending. */
    for (int i = 0; i < 9 && !hal_line_read(sda) && !b.failed; i++) {
        clock_low(&b);
        clock_high(&b);
    }
    if (b.failed || !hal_line_read(sda) || !hal_line_read(scl)) return stuck;
    *there = true;
    if (reg || nout || !nin) {
        start(&b);
        if (!put_byte(&b, (uint8_t)(address << 1))) { error = no_answer; *there = false; }
        if (!error && reg && !put_byte(&b, *reg)) error = refused;
        for (size_t i = 0; i < nout && !error; i++)
            if (!put_byte(&b, out[i])) error = refused;
    }
    if (nin && !error) {
        start(&b);
        if (!put_byte(&b, (uint8_t)(address << 1 | 1))) { error = no_answer; *there = false; }
        for (size_t i = 0; i < nin && !error && !b.failed; i++) in[i] = get_byte(&b, i + 1 < nin);
    }
    bool failed = b.failed;
    b.failed = false;
    stop(&b);
    return failed || b.failed ? stuck : error;
}
