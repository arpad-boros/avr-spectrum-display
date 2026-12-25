/*
 * Runs the firmware of an ATmega8 in simavr, and helps to test it.
 */
#ifndef SIM_H
#define SIM_H

#include <stdint.h>
#include "sim_avr.h"

// Addresses of the registers used by the tests
enum
{
    TWSR = 0x21,
    ADCSRA = 0x26,
    PIND = 0x30,
    DDRD = 0x31,
    PORTD = 0x32,
    PINC = 0x33,
    DDRC = 0x34,
    PORTC = 0x35,
    PINB = 0x36,
    DDRB = 0x37,
    PORTB = 0x38,
    OCR2 = 0x43,
    TWCR = 0x56
};

extern avr_t *avr;

// Called after each instruction, NULL if it is not needed.
extern void (*sim_after_step)(void);

// Starts a new ATmega8 with the program of a hex file.
void sim_start(const char *hex_file, uint32_t frequency);

void sim_run_ms(double ms);
double sim_ms(void); // time since sim_start()

// Sets the level of an input pin. pin: PINB, PINC or PIND
void sim_set_input(uint8_t pin, uint8_t bit, int level);

// Prints the result of a check. sim_result() returns the exit code of the program.
void sim_test(const char *name);
void sim_check(int ok, const char *description);
int sim_result(void);

#endif
