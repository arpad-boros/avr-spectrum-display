/*
 * The spectrum as a bar in each column of the LCD: the bass in the left half, the
 * treble in the right half. Each line of a bar is one of 4 user defined
 * characters, which are 2, 4, 6 or 8 pixel rows high, so a bar has 4 steps in each
 * line: 16 on an LCD of 4 lines.
 *
 * Everything is drawn into lcd_frame, and lcd_show_frame() writes only the changed
 * characters to the LCD.
 */
#include <avr/pgmspace.h>
#include <util/delay.h>
#include <stddef.h>
#include <string.h>
#include "bars.h"
#include "lcd.h"
#include "spectrum.h"

#define STEPS_PER_CHAR  4
#define HEIGHT_MAX      (LCD_ROWS * STEPS_PER_CHAR)
#define BARS_PER_HALF   (LCD_COLS / 2)
#define BAR_FALL_FRAMES 2 // a bar falls one step after this many frames

#define PEAK_HOLD_FRAMES 20 // the peak stays this many frames, then falls
#define PEAK_FALL_FRAMES 3  // one step after this many frames

#define WELCOME_FRAMES   32
#define WAVE_HEIGHT_MAX  ((LCD_ROWS - 1) * STEPS_PER_CHAR - 1) // below the text, not touching it
#define WELCOME_FRAME_MS ((WELCOME_MS - 150) / WELCOME_FRAMES) // the drawing takes some time too

#define CHAR_BAR  0 // characters 0-3, see bars_set_effect()
#define CHAR_PEAK 4 // characters 4-7

#define LOG_SCALE    64 // the logarithms are stored as integers, multiplied by this
#define BASE_HEIGHT  8  // height at a magnitude of 10, on a scale of 0..SCALE_HEIGHT
#define SCALE_HEIGHT 16 // the heights are calculated for 4 lines, then scaled to HEIGHT_MAX
#define TABLE_BARS   10 // bars of each half in the tables below

// The bands of the spectrum shown by a bar, and its gain.
typedef struct
{
    uint8_t first_band;
    uint8_t last_band;
    int8_t gain; // LOG_SCALE * log10(gain)
} bar_t;

// The bands shown by each bar of the two halves, the strongest one counts. The
// tables are made for 10 bars; with another number, see half_bar_height().
// clang-format off
static const bar_t bass_bars[TABLE_BARS] PROGMEM = {
    {  1,  1, -14 }, // x 0.6: the first two bars would be too high
    {  2,  2, -10 }, // x 0.7
    {  3,  3,   0 },
    {  4,  4,   0 },
    {  5,  5,   0 },
    {  6,  6,   0 },
    {  7,  8,   0 },
    {  9, 10,   0 },
    { 11, 12,   0 },
    { 13, 15,   7 }, // x 1.3: attenuated by the input filter
};
static const bar_t treble_bars[TABLE_BARS] PROGMEM = {
    {  2,  2,   0 },
    {  3,  3,   0 },
    {  4,  4,   0 },
    {  5,  5,   0 },
    {  6,  6,   0 },
    {  7,  7,   0 },
    {  8,  9,   0 },
    { 10, 11,   0 },
    { 12, 13,   0 },
    { 14, 15,   0 },
};
// clang-format on

// LOG_SCALE * log10(magnitude / 10), because the loudness heard is logarithmic too. The
// first value belongs to a magnitude of 0 and is not used.
static const int8_t log_table[256] PROGMEM = {
    -128, -64, -45, -33, -25, -19, -14, -10, -6, -3, 0,  3,  5,  7,  9,  11, 13, 15, 16, 18, 19, 21, 22, 23, 24, 25, 27, 28, 29, 30, 31, 31,
    32,   33,  34,  35,  36,  36,  37,  38,  39, 39, 40, 41, 41, 42, 42, 43, 44, 44, 45, 45, 46, 46, 47, 47, 48, 48, 49, 49, 50, 50, 51, 51,
    52,   52,  52,  53,  53,  54,  54,  54,  55, 55, 56, 56, 56, 57, 57, 57, 58, 58, 58, 59, 59, 59, 60, 60, 60, 61, 61, 61, 62, 62, 62, 63,
    63,   63,  63,  64,  64,  64,  65,  65,  65, 65, 66, 66, 66, 66, 67, 67, 67, 67, 68, 68, 68, 68, 69, 69, 69, 69, 70, 70, 70, 70, 70, 71,
    71,   71,  71,  72,  72,  72,  72,  72,  73, 73, 73, 73, 73, 74, 74, 74, 74, 74, 75, 75, 75, 75, 75, 75, 76, 76, 76, 76, 76, 77, 77, 77,
    77,   77,  77,  78,  78,  78,  78,  78,  78, 79, 79, 79, 79, 79, 79, 80, 80, 80, 80, 80, 80, 80, 81, 81, 81, 81, 81, 81, 82, 82, 82, 82,
    82,   82,  82,  83,  83,  83,  83,  83,  83, 83, 84, 84, 84, 84, 84, 84, 84, 84, 85, 85, 85, 85, 85, 85, 85, 86, 86, 86, 86, 86, 86, 86,
    86,   87,  87,  87,  87,  87,  87,  87,  87, 88, 88, 88, 88, 88, 88, 88, 88, 88, 89, 89, 89, 89, 89, 89, 89, 89, 89, 90, 90, 90, 90, 90,
};

// The state of each bar, the index is its column; heights are 0..HEIGHT_MAX.
static effect_t current_effect;
static uint8_t peaks_on;
static uint8_t height[LCD_COLS];     // height shown
static uint8_t fall_count[LCD_COLS]; // frames since the last fall step
static uint8_t peak[LCD_COLS];       // height of the peak dot
static uint8_t peak_wait[LCD_COLS];  // frames until the peak falls one step

// Pixels of a row of the characters of the bars.
static uint8_t row_pixels(uint8_t row)
{
    switch (current_effect)
    {
    case EFFECT_BARGRAPH_2:
        return 0b11011;
    case EFFECT_LADDER:
        return row % 2 ? 0b11111 : 0b10001;
    default:
        return 0b11111;
    }
}

// Pixel rows of the character of a bar that is step + 1 quarters of a line high:
// the lowest 2, 4, 6 or 8 rows are filled. The oval effect has only an oval at
// the top.
static void bar_char_rows(uint8_t step, uint8_t *rows)
{
    uint8_t top = 6 - 2 * step; // the highest filled row, row 0 is at the top
    uint8_t row;

    for (row = 0; row < 8; row++)
        rows[row] = row >= top ? row_pixels(row) : 0;
    if (current_effect == EFFECT_OVAL)
    {
        memset(rows, 0, 8);
        rows[top] = 0b11111;
        rows[top + 1] = 0b01110;
    }
}

// Pixel rows of the character of a peak dot at the same height: only the highest
// row of the bar.
static void peak_char_rows(uint8_t step, uint8_t *rows)
{
    uint8_t top = 6 - 2 * step;

    memset(rows, 0, 8);
    rows[top] = row_pixels(1);
}

// Defines the characters of the bars (0-3) and the peak dots (4-7) in the look of
// the effect.
void bars_set_effect(effect_t effect)
{
    uint8_t step, rows[8];

    current_effect = effect;
    for (step = 0; step < STEPS_PER_CHAR; step++)
    {
        bar_char_rows(step, rows);
        lcd_define_char(CHAR_BAR + step, rows);
        peak_char_rows(step, rows);
        lcd_define_char(CHAR_PEAK + step, rows);
    }
}

void bars_set_peaks(uint8_t on)
{
    peaks_on = on;
}

// Returns BASE_HEIGHT + sensitivity * log10(gain * magnitude / 10), scaled to the
// lines of the LCD and limited to 0..HEIGHT_MAX. The magnitude is that of the
// strongest band of the bar.
static uint8_t calculate_height(const bar_t *bar, const uint8_t *magnitude, uint8_t sensitivity)
{
    uint8_t band, maximum = 0;
    int16_t result;

    for (band = pgm_read_byte(&bar->first_band); band <= pgm_read_byte(&bar->last_band); band++)
    {
        if (magnitude[band] > maximum)
            maximum = magnitude[band];
    }
    if (maximum == 0)
        return 0;

    result = (int8_t)pgm_read_byte(&log_table[maximum]) + (int8_t)pgm_read_byte(&bar->gain);
    result = BASE_HEIGHT + result * sensitivity / LOG_SCALE;
    result = result * HEIGHT_MAX / SCALE_HEIGHT;
    if (result < 0)
        return 0;
    if (result > HEIGHT_MAX)
        return HEIGHT_MAX;
    return result;
}

// A bar rises at once, but falls slowly. The peak falls only after a while.
static void update_height(uint8_t col, uint8_t new_height)
{
    if (new_height >= height[col])
    {
        height[col] = new_height;
        fall_count[col] = 0;
    }
    else if (++fall_count[col] >= BAR_FALL_FRAMES)
    {
        height[col]--;
        fall_count[col] = 0;
    }

    if (height[col] >= peak[col])
    {
        peak[col] = height[col];
        peak_wait[col] = PEAK_HOLD_FRAMES;
    }
    else if (--peak_wait[col] == 0)
    {
        peak[col]--;
        peak_wait[col] = PEAK_FALL_FRAMES;
    }
}

// Returns the character of a bar in one line. line: 0 at the bottom
static char bar_char(uint8_t bar_height, uint8_t peak_height, uint8_t line)
{
    uint8_t bottom = line * STEPS_PER_CHAR; // height at the bottom of the line

    if (bar_height > bottom)
    {
        if (bar_height > bottom + STEPS_PER_CHAR) // also fills the line above
            return current_effect == EFFECT_OVAL ? ' ' : CHAR_BAR + STEPS_PER_CHAR - 1;
        return CHAR_BAR + bar_height - bottom - 1;
    }
    // The peak is shown only above the line of the top of the bar.
    if (peak_height > bottom && peak_height <= bottom + STEPS_PER_CHAR)
        return CHAR_PEAK + peak_height - bottom - 1;
    return ' ';
}

// Draws the bars into the picture buffer.
static void draw_bars(const uint8_t *peaks)
{
    uint8_t col, row;

    for (row = 0; row < LCD_ROWS; row++)
        for (col = 0; col < LCD_COLS; col++)
            lcd_frame[row][col] = bar_char(height[col], peaks ? peaks[col] : 0, LCD_ROWS - 1 - row);
}

// Updates the bars from the magnitudes of the bands, and shows them.
// Returns the height of bar 0..BARS_PER_HALF-1 of a half. With fewer bars than in
// the table, a bar shows the highest of its table entries, e.g. with 8 bars the
// last one shows entries 8 and 9. With more bars, neighbouring bars show the same
// entry.
static uint8_t half_bar_height(const bar_t *table, uint8_t bar, const uint8_t *magnitude, uint8_t sensitivity)
{
    uint8_t first = bar * TABLE_BARS / BARS_PER_HALF;
    uint8_t last = (bar + 1) * TABLE_BARS / BARS_PER_HALF;
    uint8_t entry, height, highest = 0;

    if (last > first)
        last--; // the next bar starts there
    for (entry = first; entry <= last; entry++)
    {
        height = calculate_height(&table[entry], magnitude, sensitivity);
        if (height > highest)
            highest = height;
    }
    return highest;
}

void bars_show(const uint8_t *bass, const uint8_t *treble, uint8_t sensitivity)
{
    uint8_t bar;

    for (bar = 0; bar < BARS_PER_HALF; bar++)
    {
        update_height(bar, half_bar_height(bass_bars, bar, bass, sensitivity));
        update_height(BARS_PER_HALF + bar, half_bar_height(treble_bars, bar, treble, sensitivity));
    }
    draw_bars(peaks_on ? peak : NULL);
    lcd_show_frame();
}

// The welcome animation: "Welcome!" in the first line, a wave of the bars below
// it. It takes WELCOME_MS.
void bars_welcome(void)
{
    static const char text[] = "Welcome!";
    uint8_t frame, col;

    for (frame = 0; frame < WELCOME_FRAMES; frame++)
    {
        // A wave runs over the bars, it grows and then fades away. It stays below
        // the first line, which shows the text: at most WAVE_HEIGHT_MAX.
        uint8_t size = frame < WELCOME_FRAMES / 2 ? frame : WELCOME_FRAMES - 1 - frame; // 0..15

        for (col = 0; col < LCD_COLS; col++)
        {
            uint8_t phase = (col * 2 + frame * 3) % 16;
            uint8_t wave = phase < 8 ? phase : 15 - phase; // 0..7

            height[col] = (wave + 1) * size * (WAVE_HEIGHT_MAX + 1) / 128; // (wave + 1) * size < 128
        }
        draw_bars(NULL);
        memcpy(&lcd_frame[0][(LCD_COLS - sizeof(text) + 1) / 2], text, sizeof(text) - 1);
        lcd_show_frame();
        _delay_ms(WELCOME_FRAME_MS);
    }
    memset(height, 0, sizeof(height));
    memset(peak, 0, sizeof(peak));
}
