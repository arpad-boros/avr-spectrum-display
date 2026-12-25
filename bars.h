/*
 * The bars of the spectrum: a bar in each column, the bass on the left half and
 * the treble on the right half.
 */
#ifndef BARS_H
#define BARS_H

#include <stdint.h>
#include "protocol.h"

// Selects the look of the bars and defines its characters in the LCD: 0-7.
void bars_set_effect(effect_t effect);

// Shows a dot at the peak of each bar, which falls slowly. on: 0 or 1
void bars_set_peaks(uint8_t on);

// Calculates the new height of the bars from the magnitudes of the bands, and
// draws them. sensitivity: 0..SENSITIVITY_MAX
void bars_show(const uint8_t *bass, const uint8_t *treble, uint8_t sensitivity);

// Shows "Welcome!" over a wave of the bars, it takes WELCOME_MS. The characters
// of the bars must be defined.
void bars_welcome(void);

#endif
