/*
 * HD44780 compatible LCD of 20 x 4 characters, in 4-bit mode: each byte is written
 * as two halves on the upper 4 bits of a port. The pins are set in board.h.
 *
 * The program draws into lcd_frame, then lcd_show_frame() compares it with the
 * content of the LCD (shown), and writes only the different characters. Writing to
 * the LCD is slow, and a character that is not rewritten does not flicker.
 */
#include <avr/io.h>
#include <util/delay.h>
#include <string.h>
#include "board.h"
#include "lcd.h"

#define BUSY_FLAG 0b10000000 // busy flag, the highest data pin when reading

#define CMD_CLEAR      0x01
#define CMD_ENTRY_MODE 0x06 // move the cursor to the right
#define CMD_DISPLAY_ON 0x0C // without a cursor
#define CMD_FUNCTION   0x28 // 4-bit mode, 2 lines (4 lines are 2 x 40 characters)
#define CMD_SET_CGRAM  0x40 // + address in the memory of the user defined characters
#define CMD_SET_DDRAM  0x80 // + address in the memory of the text

// Limit for waiting, so a missing LCD can not hang the program. About 8 ms.
#define BUSY_POLLS 2000

char lcd_frame[LCD_ROWS][LCD_COLS];
static char shown[LCD_ROWS][LCD_COLS]; // the content of the LCD

// The LCD reads the data pins at the falling edge of LCD_E.
static void pulse_enable(void)
{
    LCD_PORT |= LCD_E;
    _delay_us(1);
    LCD_PORT &= ~LCD_E;
    _delay_us(1);
}

// Writes the higher 4 bits of value, the others are ignored.
static void write_nibble(uint8_t value)
{
    LCD_PORT = (LCD_PORT & ~LCD_DATA_MASK) | (value & LCD_DATA_MASK);
    pulse_enable();
}

// Waits until the LCD has finished the previous operation.
static void wait_ready(void)
{
    uint16_t i;
    uint8_t busy;

    LCD_DDR &= ~LCD_DATA_MASK;
    LCD_PORT &= ~(LCD_DATA_MASK | LCD_RS);
    LCD_PORT |= LCD_RW;

    for (i = 0; i < BUSY_POLLS; i++)
    {
        LCD_PORT |= LCD_E;
        _delay_us(1);
        busy = LCD_PIN & BUSY_FLAG;
        LCD_PORT &= ~LCD_E;
        _delay_us(1);
        pulse_enable(); // the lower nibble is not used
        if (!busy)
            break;
    }

    LCD_PORT &= ~LCD_RW;
    LCD_DDR |= LCD_DATA_MASK;
}

// Writes a command (rs = 0) or character data (rs = 1) in two halves.
static void write_byte(uint8_t value, uint8_t rs)
{
    wait_ready();
    if (rs)
        LCD_PORT |= LCD_RS;
    write_nibble(value);
    write_nibble(value << 4);
    LCD_PORT &= ~LCD_RS;
}

void lcd_init(void)
{
    LCD_DDR |= LCD_RS | LCD_RW | LCD_E | LCD_DATA_MASK;

    // Reset sequence of the datasheet, the busy flag can not be used yet.
    _delay_ms(50);
    write_nibble(0x30);
    _delay_ms(5);
    write_nibble(0x30);
    _delay_us(200);
    write_nibble(0x30);
    _delay_us(200);
    write_nibble(0x20); // 4-bit mode
    _delay_us(200);

    write_byte(CMD_FUNCTION, 0);
    write_byte(CMD_DISPLAY_ON, 0);
    write_byte(CMD_ENTRY_MODE, 0);
    write_byte(CMD_CLEAR, 0);
    memset(shown, ' ', sizeof(shown));
    lcd_clear_frame();
}

// The next character is written to this position.
static void set_cursor(uint8_t row, uint8_t col)
{
    // In the memory of the LCD, row 2 continues row 0, and row 3 continues row 1.
    static const uint8_t row_address[4] = { 0, 64, LCD_COLS, 64 + LCD_COLS };

    write_byte(CMD_SET_DDRAM | (row_address[row] + col), 0);
}

// Writes the changed characters of lcd_frame to the LCD. The cursor steps to the
// right after each character, so it is set only after a skipped one.
void lcd_show_frame(void)
{
    uint8_t row, col, cursor_ok;

    for (row = 0; row < LCD_ROWS; row++)
    {
        cursor_ok = 0; // a new line starts at another address
        for (col = 0; col < LCD_COLS; col++)
        {
            char c = lcd_frame[row][col];

            if (c == shown[row][col])
            {
                cursor_ok = 0;
                continue;
            }
            if (!cursor_ok)
                set_cursor(row, col);
            write_byte(c, 1);
            shown[row][col] = c;
            cursor_ok = 1;
        }
    }
}

void lcd_clear_frame(void)
{
    memset(lcd_frame, ' ', sizeof(lcd_frame));
}

// Defines user defined character index (0..7) with 8 rows of 5 pixels, from the top.
void lcd_define_char(uint8_t index, const uint8_t *rows)
{
    uint8_t i;

    write_byte(CMD_SET_CGRAM | (index << 3), 0);
    for (i = 0; i < 8; i++)
        write_byte(rows[i], 1);
    set_cursor(0, 0); // back to the text memory
}
