#ifndef PINS_H
#define PINS_H

#include "hal.h"

bool pin_usable(uint32_t pin);  /* not one that flash, PSRAM or USB needs */
void pin_release(uint32_t pin); /* from PWM or SPI, since it is going to be something else */

#endif
