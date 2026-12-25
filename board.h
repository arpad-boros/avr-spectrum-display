/*
 * Pin assignment
 *
 * PC0  audio input, treble       PD1  LCD RS
 * PC1  audio input, bass         PD2  LCD RW
 * PC3  enable input              PD3  LCD E
 * PC4  serial input              PD4-PD7  LCD data
 * PB3  brightness (PWM)
 */
#ifndef BOARD_H
#define BOARD_H

#include <avr/io.h>
#include <stdint.h>

#define ADC_TREBLE 0
#define ADC_BASS   1

// The LCD, see lcd.c. All its pins are on one port, the data on the upper 4 bits.
#define LCD_PORT      PORTD
#define LCD_DDR       DDRD
#define LCD_PIN       PIND
#define LCD_RS        (1 << PD1) // high: character data, low: command
#define LCD_RW        (1 << PD2) // high: read, low: write
#define LCD_E         (1 << PD3) // the LCD takes the data at the end of a pulse
#define LCD_DATA_MASK 0b11110000

// Sets the pin directions and the brightness PWM. The LCD pins are set by
// lcd_init().
static inline void board_init(void)
{
    PORTB = ~(1 << PB3); // pull-ups on the unused pins
    DDRB = (1 << PB3);
    PORTC = (1 << PC2) | (1 << PC4) | (1 << PC5);
    PORTD = (1 << PD0);
    TCCR2 = (1 << WGM20) | (1 << COM21) | (1 << CS20); // phase correct PWM, 31 kHz
}

static inline uint8_t enable_input(void)
{
    return PINC & (1 << PC3);
}

static inline uint8_t serial_input(void)
{
    return PINC & (1 << PC4);
}

// brightness: 0..BRIGHTNESS_MAX, see protocol.h
static inline void set_brightness(uint8_t brightness)
{
    OCR2 = brightness * 5;
}

#endif
