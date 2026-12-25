# Spectrum display

Firmware of an amplifier's display unit: an ATmega8 with a 20x4 character LCD. It
shows the spectrum of the music in 20 bars, and the texts and the status sent by
the amplifier controller (`avr-amp-controller`).

It is a C rewrite of a BASCOM program, the spectrum analyzer of Hunterhouse
(Adam Kędzierski) and Manekinen (Paweł Kisielewski):
<http://diy.elektroda.eu/analizator-widma-v2>. The hardware is the same. The
serial protocol is extended: 4-line texts, a status screen with big digits, a
clock screen with the date, peak dots and a welcome animation, so the controller
needs a matching version.

## Operation

The enable input selects what the program does:

- **Low:** it shows the spectrum. The serial input is ignored.
- **High:** the spectrum stops, and the serial commands are executed.

The effect, the sensitivity, the brightness and the peak dots are saved in the
EEPROM when they are received, so the unit starts with the last ones.

### Without the amplifier controller

The unit works alone too, as a spectrum analyzer:

- Connect the enable input (PC3) to GND, otherwise it floats. It shows the
  spectrum with the last settings, or with the defaults in a new chip: bargraph
  1, sensitivity 15, brightness 40, no peak dots (see `DEFAULT_` in `main.c`).
- To change the settings, connect a USB-serial adapter with 5 V levels: its TX
  to the serial input (PC4), GND to GND, and the enable input to 5 V. Send the
  commands below from a terminal at 19200 baud, each ended with Enter (`\r`).
  For example `22` selects the ladder, `440` sets the brightness to 40. Each
  setting is saved at once. Then connect the enable input to GND again.

### Commands

19200 baud, 8 data bits, no parity, 1 stop bit. A command is a digit, a value and
a carriage return:

| Command | Value | Function |
|---|---|---|
| `1` | text, at most 80 characters | Shows a text, 20 characters in each line |
| `2` | 0-3 | Effect: bargraph 1, bargraph 2, ladder, oval |
| `3` | 0-50 | Sensitivity |
| `4` | 0-51 | Brightness |
| `5` | `VVMMDDIM`: volume `00`-`MM`, its maximum `MM`, `DD` dB attenuation, input `1`-`9`, muted `0`/`1` | Status: the volume with big digits and in dB (0 and `MUTE` when muted), the input and a volume bar |
| `6` | `HHMMSSYYMMDD`: time, date in 20YY | Clock: hours and minutes with big digits, the seconds small, the colon blinks; the date in the last line |
| `7` | 0 or 1 | Peak dots off or on |
| `8` | ignored | Shows `Welcome!` in the first line over a wave of the bars, 1.5 s |

For example, `505334810\r` shows volume 5 of 33 (-48 dB) on input 1, not muted.
The display does not need to know the volume control: the sender gives the
maximum and the dB. Larger values are limited, and an invalid status or clock is
ignored.

After setting the enable input, the sender has to wait at least 25 ms, because the
current picture of the spectrum is finished first. No waiting is needed between
the commands: received bytes are stored in a 64 byte buffer.

### Spectrum

1. 32 treble samples are taken at 38.5 kHz, and 32 bass samples at 2 kHz. The bass
   samples are collected in the background during the calculation.
2. The DC level is removed, a Hann window is applied, and a 32 point discrete
   Fourier transform gives the magnitude of 15 bands.
3. On a 20x4 LCD, bars 1-10 show the bass bands (about 60-940 Hz), bars 11-20
   the treble bands (about 2.4-18 kHz). Where a bar covers several bands, the
   strongest one counts.
4. The height of a bar is `sensitivity * log10(magnitude / 10) + 8`, limited to
   0-16 on 4 lines (0-8 on 2 lines). A bar rises at once and falls slowly. The peak dot stays for 20 pictures,
   then falls slowly too; it is shown above the character of the top of the bar.

### Differences from the BASCOM program

- The cosine of the Fourier transform is correct, so steady tones do not flicker.
- About twice as many pictures per second, the bars fall at the same speed.
- Changing from the oval effect always gives the right picture.
- Serial input is buffered, and values out of range are limited.
- The status screen is in English, with big digits.
- Nothing is cleared before drawing, the spectrum included: only the changed
  characters are written to the LCD, so the rest does not flicker, and less time
  is spent on the LCD.

## Hardware

ATmega8 with a 16 MHz crystal. The fuses are the same as for the BASCOM program.

The LCD is 20x4 by default. For another HD44780 LCD set `LCD_COLS` and
`LCD_ROWS` in `lcd.h`: 16x2, 16x4, 20x2, 20x4 and 40x2 work. The bars and the
welcome screen follow the size: the bass is on the left half, the treble on the
right half. The screens of the controller (texts, status, clock) need 20x4; a
smaller LCD ignores them and shows only the spectrum, as a standalone analyzer.

| Pin | Connected to |
|---|---|
| PC0 | Audio input, treble |
| PC1 | Audio input, bass |
| PC3 | Enable input |
| PC4 | Serial input |
| PB3 | Brightness (PWM) |
| PD1, PD2, PD3 | LCD RS, RW, E |
| PD4-PD7 | LCD data, 4-bit mode |

The pins are defined in `board.h`. Timer0 times the bass samples, Timer1 the
serial input, Timer2 the brightness.

## Reusable parts

| File | What it needs |
|---|---|
| `lcd.c` | Any HD44780 LCD, the pins in `board.h`; a picture buffer that writes only the changed characters |
| `spectrum.c` | Timer0, the ADC channels in `board.h`; a 32 point Fourier transform with integers only |
| `uart.c` | Timer1, the serial input pin in `board.h`; a software UART receiver |

## Files

| File | Content |
|---|---|
| `main.c` | Main loop, serial commands and the screens: status, clock |
| `bars.c` | Bar heights, peaks, effects, drawing, the welcome wave |
| `spectrum.c` | Audio sampling and Fourier transform |
| `lcd.c` | LCD driver and the picture buffer that writes only the changes |
| `uart.c` | Software UART receiver |
| `protocol.h` | Serial messages; the same file is in `avr-amp-controller` |
| `board.h` | Pins and brightness |

## Building

Requires `avr-gcc`, `avr-libc` and `make`, and `avrdude` for flashing.

```
make         # builds build/avr-spectrum-display.hex
make flash   # writes it with a USBasp programmer
make test    # runs the tests, see below
```

It uses about 60% of the flash.

## Tests

`make test` runs the compiled program in [simavr](https://github.com/buserror/simavr),
without any hardware, in a few seconds. It needs the packages `simavr` and
`libsimavr-dev`. A wrong behavior is shown as `FAILED`.

`test/test_display.c` contains the tests, with a model of the LCD,
sine waves on the audio inputs and a serial transmitter. `test/sim.c`
runs the simulated ATmega8 and corrects some errors of simavr 1.6; the same file is
used by both projects. To add a test, write a `test_...()` function, add it to
`tests[]`, and its number to `TESTS` in `test/Makefile`.

The models are simplified: the electrical behavior, the noise and the contact bounce
can only be tested on the hardware.

## License

Free to use and modify for non-commercial purposes, if the names of the authors are
kept. These are the terms of the original BASCOM program, see [LICENSE](LICENSE).
