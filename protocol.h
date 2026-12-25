/*
 * Serial protocol between the amplifier controller and the display unit. Anything
 * that sends these messages can control the display unit, e.g. a USB-serial
 * adapter and a terminal: "21" + Enter selects the second effect.
 *
 * This file is the same in avr-amp-controller and avr-spectrum-display. Change it
 * in both, and update the firmware of both units.
 *
 * A message is a command digit, its value and '\r'. The format is 8 data bits, no
 * parity, 1 stop bit. The display receives messages only while its enable input is
 * high, and shows the spectrum while it is low.
 *
 * The controller tells what to show, the display decides how it looks.
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#define BAUD_RATE 19200UL

typedef enum
{
    CMD_TEXT = '1',        // text, at most TEXT_LENGTH_MAX characters, 20 in each line
    CMD_EFFECT = '2',      // effect_t
    CMD_SENSITIVITY = '3', // 0..SENSITIVITY_MAX
    CMD_BRIGHTNESS = '4',  // 0..BRIGHTNESS_MAX
    CMD_STATUS = '5',      // VVMMDDIM: volume 00..MM, its maximum MM, attenuation DD dB, input 1..9, muted 0 or 1
    CMD_CLOCK = '6',       // HHMMSSYYMMDD: time, date (year 20YY)
    CMD_PEAKS = '7',       // 0 or 1: dots at the peaks of the bars
    CMD_WELCOME = '8'      // shows the welcome animation, it takes WELCOME_MS; the value is ignored
} command_t;

// Look of the spectrum
typedef enum
{
    EFFECT_BARGRAPH_1, // solid bars
    EFFECT_BARGRAPH_2, // bars split in the middle
    EFFECT_LADDER,
    EFFECT_OVAL, // only a dot at the top of the bar
    EFFECT_COUNT
} effect_t;

#define WELCOME_MS      1500
#define TEXT_LENGTH_MAX 80 // the whole screen: 4 lines of 20 characters
#define SENSITIVITY_MAX 50
#define BRIGHTNESS_MAX  51 // the display multiplies it by 5: 255 is full PWM

// Characters of a split bar in a text, like the volume bar of the status screen.
// Each character is two steps of the bar.
#define TEXT_BAR_HALF '\x06'
#define TEXT_BAR_FULL '\x07'

#endif
