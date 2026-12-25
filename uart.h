/*
 * Software UART receiver on PC4: 19200 baud, 8 data bits, no parity, 1 stop bit.
 * Received bytes are stored in a buffer by the Timer1 interrupt.
 */
#ifndef UART_H
#define UART_H

#include <stdint.h>

// Clears the buffer and starts receiving.
void uart_start(void);

// Stops receiving. The bytes in the buffer can still be read.
void uart_stop(void);

// Returns the next byte, or -1 if the buffer is empty.
int16_t uart_getc(void);

#endif
