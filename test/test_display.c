/*
 * Tests of avr-spectrum-display, with a model of the LCD, sine waves on the audio
 * inputs and a serial transmitter.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "avr_adc.h"
#include "sim.h"

#define CLOCK     16000000
#define COLS      20
#define ROWS      4
#define TREBLE    0 // inputs of the A/D converter
#define BASS      1
#define BARS_HALF (COLS / 2)

static const char *hex_file;

// LCD (HD44780)
static uint8_t lcd_text[128];
static uint8_t lcd_chars[64]; // pixels of the user defined characters
static uint8_t lcd_address;
static int lcd_writes_chars;
static int lcd_4_bit;
static int lcd_nibble; // the first half of a byte, -1: none
static int lcd_second_read;
static avr_cycle_count_t lcd_busy_until;
static int lcd_errors; // written while it was busy
static uint8_t old_portd;

static double frequency[2], amplitude[2]; // Hz, mV
static int bass_conversions;

static int lcd_busy(void)
{
    return avr->cycle < lcd_busy_until;
}

static void lcd_write(int is_data, uint8_t value)
{
    double us = 40;

    if (lcd_busy())
        lcd_errors++;

    if (is_data && lcd_writes_chars)
    {
        lcd_chars[lcd_address] = value;
        lcd_address = (lcd_address + 1) % 64;
    }
    else if (is_data)
    {
        lcd_text[lcd_address++] = value;
        if (lcd_address == 40) // end of the first line of the memory
            lcd_address = 64;
        if (lcd_address == 104)
            lcd_address = 0;
    }
    else if (value & 0x80)
    {
        lcd_writes_chars = 0;
        lcd_address = value & 0x7F;
    }
    else if (value & 0x40)
    {
        lcd_writes_chars = 1;
        lcd_address = value & 0x3F;
    }
    else if (value == 0x01) // clear
    {
        memset(lcd_text, ' ', sizeof(lcd_text));
        lcd_writes_chars = 0;
        lcd_address = 0;
        us = 1600;
    }
    lcd_busy_until = avr->cycle + us * CLOCK / 1e6;
}

// Follows the LCD pins: RS PD1, RW PD2, E PD3, data PD4-PD7
static void after_step(void)
{
    uint8_t portd = avr->data[PORTD];
    int rising = (portd & ~old_portd) & 0x08, falling = (old_portd & ~portd) & 0x08;

    old_portd = portd;
    if (portd & 0x04) // reading the busy flag
    {
        if (rising)
        {
            uint8_t status = (lcd_busy() ? 0x80 : 0) | lcd_address;
            int bit;

            if (lcd_second_read)
                status <<= 4;
            lcd_second_read = !lcd_second_read;
            for (bit = 4; bit < 8; bit++)
                sim_set_input(PIND, bit, status >> bit & 1);
        }
        return;
    }

    lcd_second_read = 0;
    if (!falling)
        return;
    if (!lcd_4_bit)
    {
        lcd_4_bit = (portd & 0xF0) == 0x20;
        lcd_busy_until = avr->cycle + 40 * (CLOCK / 1000000);
    }
    else if (lcd_nibble < 0)
        lcd_nibble = portd & 0xF0;
    else
    {
        lcd_write(portd & 0x02, lcd_nibble | portd >> 4);
        lcd_nibble = -1;
    }
}

static uint8_t lcd_char(int row, int col)
{
    static const uint8_t row_address[ROWS] = { 0, 64, 20, 84 };

    return lcd_text[row_address[row] + col];
}

static int row_is(int row, const char *text)
{
    int col, length = strlen(text);

    for (col = 0; col < COLS; col++)
    {
        if (lcd_char(row, col) != (col < length ? text[col] : ' '))
            return 0;
    }
    return 1;
}

// Checks a part of a row.
static int text_at(int row, int col, const char *text)
{
    for (; *text; text++)
    {
        if (lcd_char(row, col++) != (uint8_t)*text)
            return 0;
    }
    return 1;
}

// Returns the height of a bar, 0-16: the highest pixel in its column.
static int bar_height(int col)
{
    int row, line;

    for (row = 0; row < ROWS; row++)
    {
        uint8_t c = lcd_char(row, col);

        for (line = 0; c < 8 && line < 8; line++)
        {
            if (lcd_chars[c * 8 + line] & 0x1F)
                return (ROWS * 8 - row * 8 - line) / 2;
        }
    }
    return 0;
}

// Called at the start of each A/D conversion.
static void on_adc(avr_irq_t *irq, uint32_t value, void *param)
{
    union
    {
        avr_adc_mux_t mux;
        uint32_t value;
    } request = { .value = value };
    int channel = request.mux.src & 1;
    double mv = 2500 + amplitude[channel] * sin(2 * M_PI * frequency[channel] * sim_ms() / 1000);

    if (channel == BASS)
        bass_conversions++;
    avr_raise_irq(avr_io_getirq(avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + channel), mv);
}

static void play(int channel, double hz, double mv)
{
    frequency[channel] = hz;
    amplitude[channel] = mv;
}

static void enable(int on)
{
    sim_set_input(PINC, 3, on);
    sim_run_ms(50);
}

// Sends a text on the serial input, '|' is the carriage return. speed: 1 is exact
static void send(const char *text, double speed)
{
    double bit_ms = 1000 / 19200.0 / speed, end = sim_ms();

    for (; *text; text++)
    {
        int bits = (*text == '|' ? '\r' : *text) << 1 | 0x200; // with the start and stop bit
        int i;

        for (i = 0; i < 10; i++)
        {
            sim_set_input(PINC, 4, bits >> i & 1);
            end += bit_ms;
            sim_run_ms(end - sim_ms());
        }
    }
    sim_run_ms(10);
}

static void start(const char *name)
{
    sim_test(name);
    sim_start(hex_file, CLOCK);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_OUT_TRIGGER), on_adc, NULL);
    sim_after_step = after_step;

    memset(lcd_text, '#', sizeof(lcd_text));
    lcd_4_bit = 0;
    lcd_nibble = -1;
    lcd_second_read = 0;
    lcd_busy_until = 0;
    old_portd = 0;
    play(BASS, 0, 0);
    play(TREBLE, 0, 0);
    sim_set_input(PINC, 3, 0);
    sim_set_input(PINC, 4, 1);
    sim_run_ms(300);
}

static int highest_bar(int first)
{
    int col, highest = first;

    for (col = first; col < first + BARS_HALF; col++)
    {
        if (bar_height(col) > bar_height(highest))
            highest = col;
    }
    return highest;
}

static void test_spectrum(void)
{
    int col, i, all_zero = 1, minimum = 16, maximum = 0;

    start("Spectrum");
    for (col = 0; col < COLS; col++)
        all_zero &= bar_height(col) == 0;
    sim_check(all_zero, "no bars in silence");

    bass_conversions = 0;
    sim_run_ms(1000);
    sim_check(bass_conversions / 32 >= 50, "at least 50 pictures per second");

    play(BASS, 250, 300);
    play(TREBLE, 6000, 300);
    sim_run_ms(500);
    sim_check(highest_bar(0) == 3, "250 Hz is on bar 4");
    sim_check(highest_bar(BARS_HALF) == 13, "6 kHz is on bar 14");
    for (i = 0; i < 40; i++)
    {
        sim_run_ms(17.3);
        if (bar_height(3) < minimum)
            minimum = bar_height(3);
        if (bar_height(3) > maximum)
            maximum = bar_height(3);
    }
    sim_check(minimum > 0 && maximum - minimum <= 1, "the bar of a steady tone does not flicker");

    play(BASS, 0, 0);
    play(TREBLE, 0, 0);
    sim_run_ms(1000);
    sim_check(bar_height(3) == 0, "the bar falls after the tone");
}

static void test_commands(void)
{
    start("Commands");
    enable(1);
    send("1Hello|", 1);
    sim_check(row_is(0, "Hello") && row_is(1, ""), "text");
    send("1This text is longer than a line|", 1);
    sim_check(row_is(0, "This text is longer ") && row_is(1, "than a line"), "long text");
    send("505334810|", 1);
    sim_check(text_at(0, 9, "Volume") && text_at(1, 9, "-48 dB") && text_at(2, 9, "Input 1"), "status");
    sim_check(lcd_char(0, 4) == 0xFF && lcd_char(2, 6) == 0xFF && lcd_char(0, 0) == ' ', "the volume with a big digit");
    sim_check(text_at(3, 0, "\x07\x07\x07 "), "volume bar");
    send("505334821|", 1);
    sim_check(text_at(1, 9, "MUTE") && text_at(2, 9, "Input 2") && row_is(3, ""), "muted status");
    send("534330010|", 1);
    sim_check(text_at(1, 9, "MUTE"), "an invalid status is ignored");
    send("6123456261219|", 1);
    sim_check(text_at(2, 18, "56") && row_is(3, "     2026-12-19"), "clock");
    send("410|", 1);
    sim_check(avr->data[OCR2] == 50, "brightness");
    send("499|", 1);
    sim_check(avr->data[OCR2] == 255, "the brightness is limited");
    send("203|330|1Together|", 1);
    sim_check(row_is(0, "Together"), "commands without a pause");
    send("1Slow|", 0.975);
    sim_check(row_is(0, "Slow"), "2.5% slower sender");
    send("1Fast|", 1.025);
    sim_check(row_is(0, "Fast"), "2.5% faster sender");

    enable(0);
    send("1Ignored|", 1);
    sim_check(!row_is(0, "Ignored"), "ignored while the enable input is low");
}

static void test_effects(void)
{
    static const char *const commands[4] = { "200|", "201|", "202|", "203|" };
    int effect, row;

    start("Effects");
    play(BASS, 250, 800);
    for (effect = 3; effect >= 0; effect--)
    {
        int filled = 0;
        char description[40];

        enable(1);
        send(commands[effect], 1);
        enable(0);
        sim_run_ms(500);
        for (row = 0; row < ROWS; row++)
            filled += lcd_char(row, 3) < 8;
        snprintf(description, sizeof(description), "effect %d: %s", effect, effect == 3 ? "only a dot" : "a whole bar");
        sim_check(filled == (effect == 3 ? 1 : 4), description);
    }
}

// They do not depend on each other. The Makefile runs each in its own process.
static void (*const tests[])(void) = { test_spectrum, test_commands, test_effects };
#define TEST_COUNT (int)(sizeof(tests) / sizeof(tests[0]))

int main(int argc, char **argv)
{
    int only = argc == 3 ? atoi(argv[2]) : 0, i;

    if (argc < 2 || argc > 3 || only < 0 || only > TEST_COUNT)
    {
        printf("Usage: %s avr-spectrum-display.hex [1-%d]\n", argv[0], TEST_COUNT);
        return 2;
    }
    hex_file = argv[1];

    for (i = 1; i <= TEST_COUNT; i++)
        if (!only || i == only)
            tests[i - 1]();
    sim_check(lcd_errors == 0, "the LCD is never written while it is busy");
    return sim_result();
}
