/*
 * HD44780 compatible character LCD in 4-bit mode. Set its size below: 16x2,
 * 16x4, 20x2, 20x4 or 40x2. The screens sent by the controller need 20x4, on a
 * smaller LCD only the spectrum is shown.
 */
#ifndef LCD_H
#define LCD_H

#include <stdint.h>

#define LCD_COLS 20
#define LCD_ROWS 4

// A 40 x 4 LCD has two controllers, it is not supported.
#if (LCD_ROWS != 2 && LCD_ROWS != 4) || LCD_COLS % 2 != 0 || LCD_COLS * LCD_ROWS > 80
#error "The LCD must have 2 or 4 lines, an even number of columns, and at most 80 characters"
#endif

// Clears the LCD and lcd_frame.
void lcd_init(void);

// The screen is drawn into lcd_frame, then lcd_show_frame() writes only the
// characters that differ from the LCD. So the unchanged ones do not flicker, and
// the drawing is fast.
extern char lcd_frame[LCD_ROWS][LCD_COLS];

void lcd_show_frame(void);

// Fills lcd_frame with spaces.
void lcd_clear_frame(void);

// Defines character 0-7. rows: 8 rows from the top, 5 pixels in each. The
// characters already shown change at once.
void lcd_define_char(uint8_t index, const uint8_t *rows);

#endif
