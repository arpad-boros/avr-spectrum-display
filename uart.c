/*
 * Each byte is sent as 10 bits: a start bit (low), 8 data bits from the lowest one,
 * and a stop bit (high). The line is high between the bytes.
 *
 * Timer1 gives 3 ticks during each bit. The first tick with a low level is in the
 * start bit. Counted from that, every data bit is read near its middle:
 *
 *   line   ------|__start__|__bit 0__|__bit 1__| ...
 *   tick           0  1  2  3  4  5  6  7  8
 *   read           ^           ^        ^
 */
#include <avr/interrupt.h>
#include <avr/io.h>
#include "board.h"
#include "protocol.h"
#include "uart.h"

// Software UART: the serial input is wired to PC4, not to the RXD pin of the
// hardware UART.
#define TICKS_PER_BIT  3
#define TIMER_PERIOD   ((F_CPU + TICKS_PER_BIT * BAUD_RATE / 2) / (TICKS_PER_BIT * BAUD_RATE))
#define FIRST_BIT_WAIT 4  // ticks from the start bit to the reading of bit 0
#define BUFFER_SIZE    64 // power of 2

// Ring buffer of the received bytes: the interrupt writes at head, uart_getc()
// reads at tail, both wrap around at the end. Empty if they are equal.
static volatile uint8_t buffer[BUFFER_SIZE];
static volatile uint8_t head; // next byte to write
static volatile uint8_t tail; // next byte to read
static uint8_t wait_ticks;    // ticks until the next sample, 0: waiting for a start bit
static uint8_t bit_count;     // data bits received

// Starts Timer1 for the sampling, the buffer is emptied.
void uart_start(void)
{
    head = tail = 0;
    wait_ticks = 0;
    TCNT1 = 0;
    OCR1A = TIMER_PERIOD - 1;
    TCCR1B = (1 << WGM12) | (1 << CS10); // CTC, no prescaler
    TIFR = (1 << OCF1A);
    TIMSK |= (1 << OCIE1A);
}

void uart_stop(void)
{
    TIMSK &= ~(1 << OCIE1A);
}

// Returns the next received byte, -1 if there is none.
int16_t uart_getc(void)
{
    uint8_t c;

    if (tail == head)
        return -1;
    c = buffer[tail];
    tail = (tail + 1) % BUFFER_SIZE;
    return c;
}

// Called three times per bit, see the figure above.
ISR(TIMER1_COMPA_vect)
{
    static uint8_t data;
    uint8_t level = serial_input();

    if (wait_ticks == 0)
    {
        // The line was idle, a low level is the beginning of a start bit.
        if (!level)
        {
            wait_ticks = FIRST_BIT_WAIT;
            bit_count = 0;
        }
        return;
    }

    if (--wait_ticks)
    {
        if (bit_count == 0 && wait_ticks == FIRST_BIT_WAIT - 1 && level)
            wait_ticks = 0; // only a glitch, not a start bit
        return;
    }

    if (bit_count < 8)
    {
        data >>= 1;
        if (level)
            data |= 0x80; // the bits arrive from the lowest one, shifted to their place
        bit_count++;
        wait_ticks = TICKS_PER_BIT;
    }
    else if (level) // valid stop bit
    {
        uint8_t next = (head + 1) % BUFFER_SIZE;

        if (next != tail) // otherwise the buffer is full and the byte is lost
        {
            buffer[head] = data;
            head = next;
        }
    }
}
