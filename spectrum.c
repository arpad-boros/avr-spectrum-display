#include <avr/interrupt.h>
#include <avr/io.h>
#include <avr/pgmspace.h>
#include "board.h"
#include "spectrum.h"

/*
 * The treble and the bass have separate inputs and sampling rates, because 32
 * samples are too few to show the whole range of hearing.
 *
 * The bass is sampled slowly, in the background: Timer0 starts a conversion every
 * 0.5 ms. The treble needs all the speed of the converter, so the program waits for
 * it. There is only one converter, so the two can not run at the same time.
 *
 * Tables marked with PROGMEM stay in the flash to save RAM, and have to be read with
 * the pgm_read_...() functions.
 */

#define SAMPLES 32 // 8-bit samples, silence is in the middle of the range

#define ADMUX_BASE    ((1 << REFS0) | (1 << ADLAR)) // AVCC reference, 8-bit result in ADCH
#define PRESCALER_32  ((1 << ADPS2) | (1 << ADPS0))
#define PRESCALER_128 ((1 << ADPS2) | (1 << ADPS1) | (1 << ADPS0))

#define BASS_RATE   2000UL
#define BASS_PERIOD (F_CPU / 64 / BASS_RATE) // in Timer0 ticks

static volatile uint8_t bass_samples[SAMPLES];
static volatile uint8_t conversions; // started bass conversions
static volatile uint8_t bass_ready;

// Starts collecting the bass samples in the background.
void spectrum_start(void)
{
    TIMSK &= ~(1 << TOIE0);
    ADMUX = ADMUX_BASE | ADC_BASS;
    ADCSRA = (1 << ADEN) | PRESCALER_128;

    conversions = 0;
    bass_ready = 0;
    TCCR0 = (1 << CS01) | (1 << CS00); // prescaler 64
    TCNT0 = 256 - BASS_PERIOD;
    TIFR = (1 << TOV0);
    TIMSK |= (1 << TOIE0);
}

// Stores the result of the previous conversion and starts the next one.
ISR(TIMER0_OVF_vect)
{
    uint8_t n = conversions;

    TCNT0 += 256 - BASS_PERIOD; // the next overflow is BASS_PERIOD ticks after this one
    if (n > 0)
        bass_samples[n - 1] = ADCH;
    if (n == SAMPLES)
    {
        TIMSK &= ~(1 << TOIE0);
        bass_ready = 1;
        return;
    }
    ADCSRA |= (1 << ADSC);
    conversions = n + 1;
}

// Waits until the bass samples are ready and copies them.
static void read_bass(uint8_t *samples)
{
    uint8_t i;

    while (!bass_ready)
        ;
    for (i = 0; i < SAMPLES; i++)
        samples[i] = bass_samples[i];
}

// Takes treble samples, in 0.9 ms. The bass sampling must not be running.
static void read_treble(uint8_t *samples)
{
    uint8_t i;

    // Free running: a conversion takes 13 ADC clocks, 16 MHz / 32 / 13 = 38.5 kHz.
    ADCSRA = 0;
    ADMUX = ADMUX_BASE | ADC_TREBLE;
    ADCSRA = (1 << ADEN) | (1 << ADSC) | (1 << ADFR) | (1 << ADIF) | PRESCALER_32;

    for (i = 0; i <= SAMPLES; i++)
    {
        while (!(ADCSRA & (1 << ADIF)))
            ;
        ADCSRA |= (1 << ADIF); // cleared by writing a one
        if (i > 0)             // the first conversion is inaccurate
            samples[i - 1] = ADCH;
    }
    ADCSRA = 0;
}

// One period of the sine, multiplied by 255. The cosine is the sine a quarter period
// later, so it is read from the same table, which is a quarter period longer.
#define COSINE_OFFSET (SAMPLES / 4)
static const int16_t sine[SAMPLES + COSINE_OFFSET] PROGMEM = {
    0,    50,   98,   142,  181,  213,  237,  251,  // 0 degrees
    255,  251,  237,  213,  181,  142,  98,   50,   // 90 degrees
    0,    -50,  -98,  -142, -181, -213, -237, -251, // 180 degrees
    -255, -251, -237, -213, -181, -142, -98,  -50,  // 270 degrees
    0,    50,   98,   142,  181,  213,  237,  251,  // 360 degrees
};

// Hann window, multiplied by 255. The samples are multiplied by it to fade them in and
// out. Without that, the sudden start and end would look like additional frequencies.
static const uint8_t window[SAMPLES] PROGMEM = {
    0,   3,   10,  23,  40,  60,  84,  109, 134, 160, 184, 206, 225, 240, 250, 255,
    255, 250, 240, 225, 206, 184, 160, 134, 109, 84,  60,  40,  23,  10,  3,   0,
};

// Divides by a power of 2 and rounds to the nearest integer. Much faster than a
// 32-bit division.
static inline int16_t divide_round(int32_t value, uint8_t shift)
{
    return (value + (1L << (shift - 1))) >> shift;
}

// Integer square root, rounded down. Tries the bits of the result from the highest one,
// and keeps those with which its square is not too large.
static uint8_t square_root(uint16_t value)
{
    uint8_t root = 0;
    uint8_t bit;

    for (bit = 0x80; bit; bit >>= 1)
    {
        uint8_t next = root | bit;

        if ((uint16_t)next * next <= value)
            root = next;
    }
    return root;
}

// Removes the level of silence (the average) from the samples, and fades them in
// and out with the window. The result is -127..127.
static void prepare_samples(const uint8_t *samples, int8_t *input)
{
    uint16_t sum = 0;
    uint8_t average, i;

    for (i = 0; i < SAMPLES; i++)
        sum += samples[i];
    average = sum / SAMPLES;

    for (i = 0; i < SAMPLES; i++)
    {
        int16_t value = divide_round((int32_t)(samples[i] - average) * pgm_read_byte(&window[i]), 8);

        if (value > 127)
            value = 127;
        if (value < -127)
            value = -127;
        input[i] = value;
    }
}

// Discrete Fourier transform of one band: the samples are multiplied by a sine and
// a cosine of the frequency of the band. The sums are large only if the sound
// contains that frequency. Both are needed, because the phase of the sound is not
// known. Returns the magnitude, 0..255.
static uint8_t band_magnitude(const int8_t *input, uint8_t band)
{
    int32_t real = 0, imaginary = 0;
    uint8_t angle = 0, i;

    for (i = 0; i < SAMPLES; i++)
    {
        imaginary += (int16_t)pgm_read_word(&sine[angle]) * input[i];
        real += (int16_t)pgm_read_word(&sine[angle + COSINE_OFFSET]) * input[i];
        angle = (angle + band) % SAMPLES;
    }

    // Divided by 256, the scale of the sine, and by 8, so the result fits into 8 bits.
    int16_t re = divide_round(real, 11);
    int16_t im = divide_round(imaginary, 11);
    return square_root(re * re + im * im);
}

// Calculates the magnitude of the bands 1..BANDS-1.
static void calculate_magnitudes(const uint8_t *samples, uint8_t *magnitude)
{
    int8_t input[SAMPLES];
    uint8_t band;

    prepare_samples(samples, input);
    for (band = 1; band < BANDS; band++)
        magnitude[band] = band_magnitude(input, band);
}

// Returns the magnitudes of the bands 1..BANDS-1 of the bass and the treble.
void spectrum_read(uint8_t *bass, uint8_t *treble)
{
    uint8_t samples[SAMPLES], treble_samples[SAMPLES];

    read_bass(samples);
    read_treble(treble_samples);
    spectrum_start(); // for the next call, collected during the calculation

    calculate_magnitudes(samples, bass);
    calculate_magnitudes(treble_samples, treble);
}
