#ifndef PINS_H
#define PINS_H

#include "hal.h"

bool pin_usable(uint32_t pin);  /* not one that flash, PSRAM or USB needs */
void pin_release(uint32_t pin); /* from PWM, SPI and so on, since it is going to be something else */
void count_release(uint32_t pin); /* from pulses and encoders */
void sound_release(uint32_t pin);

#endif
