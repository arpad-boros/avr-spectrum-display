/*
 * Display unit of an amplifier
 *
 * While the enable input is low, the spectrum of the music is shown. While it is
 * high, the commands received on the serial input are executed, see protocol.h.
 *
 * It works without the amplifier controller too: with the enable input tied to
 * GND it shows only the spectrum, with the last settings it has received.
 *
 * Based on "audio spectrum analyzer 20*4 - V2", written in BASCOM by
 * HUNTERHOUSE (Adam Kedzierski) and partly MANEKINEN (Pawel Kisielewski), 2009.
 * http://diy.elektroda.eu/analizator-widma-v2
 * Any modifications are allowed, keep this header when publishing.
 * NON-COMMERCIAL USE ONLY
 */
#include <avr/eeprom.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>
#include <stdlib.h>
#include <string.h>
#include "bars.h"
#include "board.h"
#include "lcd.h"
#include "protocol.h"
#include "spectrum.h"
#include "uart.h"

#define MESSAGE_SIZE (TEXT_LENGTH_MAX + 2) // with the command digit and the terminating zero

// The screens of the controller (texts, status, clock) are 4 lines of 20
// characters. A smaller LCD ignores them, and shows only the spectrum.
#define TEXT_COLS    20
#define TEXT_ROWS    4
#define TEXT_SCREENS (LCD_COLS >= TEXT_COLS && LCD_ROWS >= TEXT_ROWS)

// The settings used until the first ones are received, the same as the factory
// settings of the controller
#define DEFAULT_EFFECT      EFFECT_BARGRAPH_1
#define DEFAULT_SENSITIVITY 15
#define DEFAULT_BRIGHTNESS  40
#define DEFAULT_PEAKS       0
#define SETTINGS_MARKER     0xA5 // change it if settings_t changes

// User defined characters of the texts: the big digits and the split bar. They
// replace the characters of the bars, which are defined again when the spectrum
// comes back.
enum
{
    CHAR_TOP,        // the top 3 pixel rows
    CHAR_BOTTOM,     // the bottom 3 pixel rows
    CHAR_MIDDLE,     // the middle 3 pixel rows
    CHAR_UPPER_PART, // from the top to the end of the middle
    CHAR_LOWER_PART, // from the start of the middle to the bottom
    CHAR_COLON,
    CHAR_BAR_HALF = TEXT_BAR_HALF,
    CHAR_BAR_FULL = TEXT_BAR_FULL,
    CHAR_COUNT
};
#define FULL_BLOCK 0xFF // in the character ROM of the LCD

#define T CHAR_TOP
#define B CHAR_BOTTOM
#define M CHAR_MIDDLE
#define U CHAR_UPPER_PART
#define L CHAR_LOWER_PART
#define F FULL_BLOCK
#define _ ' '

// Digits of 3 x 3 characters, each line of a digit is a row of the screen
// clang-format off
static const char big_font[10][3][3] PROGMEM = {
    { { F, T, F }, { F, _, F }, { F, B, F } }, // 0
    { { T, F, _ }, { _, F, _ }, { B, F, B } }, // 1
    { { T, T, F }, { L, M, U }, { F, B, B } }, // 2
    { { T, T, F }, { _, M, F }, { B, B, F } }, // 3
    { { F, _, F }, { U, M, F }, { _, _, F } }, // 4
    { { F, T, T }, { U, M, L }, { B, B, F } }, // 5
    { { F, T, T }, { F, M, L }, { F, B, F } }, // 6
    { { T, T, F }, { _, _, F }, { _, _, F } }, // 7
    { { F, T, F }, { F, M, F }, { F, B, F } }, // 8
    { { F, T, F }, { U, M, F }, { B, B, F } }, // 9
};
// clang-format on

#undef T
#undef B
#undef M
#undef U
#undef L
#undef F
#undef _

// Pixels of the user defined characters: 8 rows from the top, 5 bits in each row
// (31 = all five pixels on).
// clang-format off
static const uint8_t big_chars[CHAR_COUNT][8] PROGMEM = {
    [CHAR_TOP]        = { 31, 31, 31,  0,  0,  0,  0,  0 },
    [CHAR_BOTTOM]     = {  0,  0,  0,  0,  0, 31, 31, 31 },
    [CHAR_MIDDLE]     = {  0,  0,  0, 31, 31, 31,  0,  0 },
    [CHAR_UPPER_PART] = { 31, 31, 31, 31, 31, 31,  0,  0 },
    [CHAR_LOWER_PART] = {  0,  0,  0, 31, 31, 31, 31, 31 },
    [CHAR_COLON]      = {  0, 14, 14,  0,  0, 14, 14,  0 },
    [CHAR_BAR_HALF]   = { 24, 24, 24, 24, 24, 24, 24, 24 }, // the left two pixel columns
    [CHAR_BAR_FULL]   = { 27, 27, 27, 27, 27, 27, 27, 27 }, // two columns, a gap and two columns
};
// clang-format on

// The settings received. They are saved in the EEPROM at once, so the unit starts
// with the last ones. Meanwhile the UART interrupt keeps receiving.
typedef struct
{
    uint8_t effect;      // effect_t
    uint8_t sensitivity; // 0..SENSITIVITY_MAX
    uint8_t brightness;  // 0..BRIGHTNESS_MAX
    uint8_t peaks;       // 0 or 1
} settings_t;

static settings_t settings;
static EEMEM settings_t stored_settings; // EEMEM: in the EEPROM, see the eeprom_ functions
static EEMEM uint8_t stored_marker;      // SETTINGS_MARKER after the first save
// The user defined characters in the LCD
static enum {
    CHARS_NONE, // none, or those of the bars with another effect
    CHARS_BARS,
    CHARS_TEXT
} loaded_chars;

static char message[MESSAGE_SIZE]; // the message being received, without the '\r'
static uint8_t message_length;

// Loads the saved settings, or the defaults if there are no valid ones (e.g. in a
// new chip), and applies them.
static void load_settings(void)
{
    eeprom_read_block(&settings, &stored_settings, sizeof(settings));
    if (eeprom_read_byte(&stored_marker) != SETTINGS_MARKER || settings.effect >= EFFECT_COUNT || settings.sensitivity > SENSITIVITY_MAX ||
        settings.brightness > BRIGHTNESS_MAX || settings.peaks > 1)
    {
        settings.effect = DEFAULT_EFFECT;
        settings.sensitivity = DEFAULT_SENSITIVITY;
        settings.brightness = DEFAULT_BRIGHTNESS;
        settings.peaks = DEFAULT_PEAKS;
    }
    set_brightness(settings.brightness);
    bars_set_peaks(settings.peaks);
}

// Writes only the changed bytes, so the EEPROM wears out slower. A byte takes
// 8.5 ms, the UART buffer holds the bytes received meanwhile.
static void save_settings(void)
{
    eeprom_update_block(&settings, &stored_settings, sizeof(settings));
    eeprom_update_byte(&stored_marker, SETTINGS_MARKER);
}

// Converts a number and limits it to 0..max.
static uint8_t parse_number(const char *text, uint8_t max)
{
    int16_t value = atoi(text);

    if (value < 0)
        return 0;
    return value > max ? max : value;
}

// Converts two digits, returns 0xFF if they are not digits.
static uint8_t parse_two_digits(const char *text)
{
    if (text[0] < '0' || text[0] > '9' || text[1] < '0' || text[1] > '9')
        return 0xFF;
    return (text[0] - '0') * 10 + text[1] - '0';
}

// The LCD has room for only 8 user defined characters, so the texts and the bars
// share them: each screen loads its own ones if they are not loaded yet.
static void load_text_chars(void)
{
    uint8_t i;

    if (loaded_chars == CHARS_TEXT)
        return;
    for (i = 0; i < CHAR_COUNT; i++)
    {
        uint8_t rows[8];

        memcpy_P(rows, big_chars[i], sizeof(rows));
        lcd_define_char(i, rows);
    }
    loaded_chars = CHARS_TEXT;
}

static void load_bar_chars(void)
{
    if (loaded_chars == CHARS_BARS)
        return;
    bars_set_effect(settings.effect);
    loaded_chars = CHARS_BARS;
}

// Writes a text into the picture buffer, cut at the end of the line.
static void frame_put_text(uint8_t row, uint8_t col, const char *text)
{
    while (*text && col < LCD_COLS)
        lcd_frame[row][col++] = *text++;
}

// Draws a digit in rows 0-2, from column col.
static void frame_big_digit(uint8_t col, uint8_t digit)
{
    uint8_t row;

    for (row = 0; row < 3; row++)
        memcpy_P(&lcd_frame[row][col], big_font[digit][row], 3);
}

// Fills the screen with a text, 20 characters in each line. It may contain the
// characters of the split bar.
static void show_text(const char *text)
{
    uint8_t row, col;

    load_text_chars();
    lcd_clear_frame();
    for (row = 0; row < TEXT_ROWS; row++)
        for (col = 0; col < TEXT_COLS; col++)
            lcd_frame[row][col] = *text ? *text++ : ' ';
    lcd_show_frame();
}

// The content of a status message, see protocol.h
typedef struct
{
    uint8_t volume, max, db;
    char input; // '1'..'9'
    uint8_t muted;
} status_t;

// Reads a status message: VVMMDDIM. Returns 0 if it is not valid.
static uint8_t parse_status(const char *value, status_t *status)
{
    status->volume = parse_two_digits(&value[0]);
    status->max = parse_two_digits(&value[2]);
    status->db = parse_two_digits(&value[4]);
    status->input = value[6];
    status->muted = value[7] == '1';

    return status->max != 0xFF && status->max != 0 && status->volume <= status->max && status->db != 0xFF && status->input >= '1' &&
           status->input <= '9' && (value[7] == '0' || value[7] == '1') && value[8] == '\0';
}

// Draws a split bar from the left in a row: two steps in each character.
static void frame_split_bar(uint8_t row, uint8_t steps)
{
    uint8_t i;

    for (i = 0; i < steps / 2; i++)
        lcd_frame[row][i] = CHAR_BAR_FULL;
    if (steps % 2)
        lcd_frame[row][i] = CHAR_BAR_HALF;
}

// The volume with big digits and in dB, the input, and the volume bar in the last
// line. Muted, the volume heard is shown: 0 and MUTE.
static void show_status(const status_t *status)
{
    uint8_t volume = status->muted ? 0 : status->volume;
    char text[8];

    load_text_chars();
    lcd_clear_frame();
    if (volume >= 10)
        frame_big_digit(0, volume / 10);
    frame_big_digit(4, volume % 10);
    frame_put_text(0, 9, "Volume");

    if (volume == 0)
        frame_put_text(1, 9, "MUTE");
    else
    {
        itoa(-(int16_t)status->db, text, 10);
        strcat(text, " dB");
        frame_put_text(1, 9, text);
    }

    frame_put_text(2, 9, "Input ");
    lcd_frame[2][15] = status->input;
    frame_split_bar(3, (volume * 2 * TEXT_COLS + status->max / 2) / status->max);
    lcd_show_frame();
}

// Checks a clock message: HHMMSSYYMMDD, 12 digits.
static uint8_t clock_valid(const char *value)
{
    uint8_t i;

    for (i = 0; i < 12; i += 2)
        if (parse_two_digits(&value[i]) == 0xFF)
            return 0;
    return value[12] == '\0';
}

// The time with big digits: hours and minutes, the seconds small. The colon
// blinks every second. The date in the last line. value: HHMMSSYYMMDD
static void show_clock(const char *value)
{
    load_text_chars();
    lcd_clear_frame();
    frame_big_digit(0, value[0] - '0');
    frame_big_digit(4, value[1] - '0');
    if ((value[5] - '0') % 2 == 0)
        lcd_frame[1][8] = CHAR_COLON;
    frame_big_digit(10, value[2] - '0');
    frame_big_digit(14, value[3] - '0');
    lcd_frame[2][18] = value[4];
    lcd_frame[2][19] = value[5];

    // "2026-12-19" in the middle
    frame_put_text(3, 5, "20");
    memcpy(&lcd_frame[3][7], &value[6], 2);
    lcd_frame[3][9] = '-';
    memcpy(&lcd_frame[3][10], &value[8], 2);
    lcd_frame[3][12] = '-';
    memcpy(&lcd_frame[3][13], &value[10], 2);
    lcd_show_frame();
}

// Stores, applies and saves a setting received.
static void apply_setting(command_t command, const char *value)
{
    switch (command)
    {
    case CMD_EFFECT:
        settings.effect = parse_number(value, EFFECT_COUNT - 1);
        if (loaded_chars == CHARS_BARS)
            loaded_chars = CHARS_NONE; // the bars get the new effect when they are shown again
        break;
    case CMD_SENSITIVITY:
        settings.sensitivity = parse_number(value, SENSITIVITY_MAX);
        break;
    case CMD_BRIGHTNESS:
        settings.brightness = parse_number(value, BRIGHTNESS_MAX);
        set_brightness(settings.brightness);
        break;
    case CMD_PEAKS:
        settings.peaks = parse_number(value, 1);
        bars_set_peaks(settings.peaks);
        break;
    default:
        return;
    }
    save_settings();
}

// A message is a command character, then its value, see protocol.h.
static void execute_message(void)
{
    const char *value = &message[1];
    status_t status;

    switch (message[0])
    {
    case CMD_TEXT:
        if (TEXT_SCREENS)
            show_text(value);
        break;
    case CMD_STATUS:
        if (TEXT_SCREENS && parse_status(value, &status))
            show_status(&status);
        break;
    case CMD_CLOCK:
        if (TEXT_SCREENS && clock_valid(value))
            show_clock(value);
        break;
    case CMD_WELCOME:
        load_bar_chars();
        bars_welcome();
        break;
    default:
        apply_setting(message[0], value);
        break;
    }
}

// Collects the received bytes and executes the complete messages.
static void process_serial_input(void)
{
    int16_t c;

    while ((c = uart_getc()) >= 0)
    {
        if (c == '\r')
        {
            message[message_length] = '\0';
            execute_message();
            message_length = 0;
        }
        else if (message_length < MESSAGE_SIZE - 1)
            message[message_length++] = c;
    }
}

// Samples the music, and draws its spectrum as bars.
static void show_spectrum(void)
{
    uint8_t bass[BANDS], treble[BANDS];

    spectrum_read(bass, treble);
    bars_show(bass, treble, settings.sensitivity);
}

int main(void)
{
    uint8_t receiving = 0;

    board_init();
    lcd_init();
    load_settings();
    load_bar_chars();
    sei(); // needed by the sampling and the UART
    spectrum_start();

    // The enable input selects one of two states: receiving the messages of the
    // controller, or showing the spectrum.
    while (1)
    {
        if (enable_input())
        {
            if (!receiving)
            {
                uart_start();
                message_length = 0;
            }
            receiving = 1;
            process_serial_input();
        }
        else
        {
            if (receiving)
            {
                uart_stop();
                process_serial_input(); // the bytes still in the buffer
                spectrum_start();       // the old samples are out of date
                load_bar_chars();
            }
            receiving = 0;
            show_spectrum();
        }
    }
}
