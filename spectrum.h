/*
 * Samples the audio inputs with the A/D converter and calculates their spectrum.
 */
#ifndef SPECTRUM_H
#define SPECTRUM_H

#include <stdint.h>

// The frequency of a band is band * 62.5 Hz for the bass and band * 1.2 kHz for the
// treble. Band 0 is the DC level, it is not calculated.
#define BANDS 16

// Starts to collect bass samples in the background at 2 kHz. It takes 16 ms.
void spectrum_start(void);

// Waits for the bass samples, takes the treble samples at 38.5 kHz, and calculates
// the magnitude of the bands of both. Also calls spectrum_start() for the next time.
void spectrum_read(uint8_t *bass, uint8_t *treble);

#endif
