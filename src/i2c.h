#ifndef MST_I2C_H
#define MST_I2C_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Write the register number, unless that is NULL, and `out`; then read into
 * `in`. With nothing to do it just calls the device. The error, or NULL.
 * *there: false if the only thing wrong is that nobody answered. */
const char *i2c_transfer(uint32_t scl, uint32_t sda, uint32_t hz, uint32_t address,
                         const uint8_t *reg, const uint8_t *out, size_t nout, uint8_t *in, size_t nin, bool *there);

/* What can go wrong */
extern const char i2c_stuck[], i2c_no_answer[], i2c_refused[];

#endif
