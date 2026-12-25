#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "sim.h"
#include "sim_hex.h"

avr_t *avr;
void (*sim_after_step)(void);

static uint8_t input_mask[256]; // the pins set by sim_set_input(), for each PIN register
static uint8_t input_level[256];
static int checks, failures;

// avr_init() prints a meaningless message for the ATmega8, so the output is turned off.
static void init_silently(void)
{
    int output, nothing = open("/dev/null", O_WRONLY);

    fflush(stdout);
    output = dup(STDOUT_FILENO);
    dup2(nothing, STDOUT_FILENO);
    avr_init(avr);
    fflush(stdout);
    dup2(output, STDOUT_FILENO);
    close(output);
    close(nothing);
    avr->log = LOG_ERROR;
}

void sim_start(const char *hex_file, uint32_t frequency)
{
    uint32_t size, start;
    uint8_t *program = read_ihex_file(hex_file, &size, &start);

    if (!program)
    {
        printf("Can not read %s\n", hex_file);
        exit(2);
    }
    avr = avr_make_mcu_by_name("atmega8");
    init_silently();
    avr->frequency = frequency;
    avr->vcc = avr->avcc = avr->aref = 5000;
    memcpy(avr->flash + start, program, size);
    avr->codeend = avr->flashend;
    free(program);
    memset(input_mask, 0, sizeof(input_mask));
}

void sim_set_input(uint8_t pin, uint8_t bit, int level)
{
    input_mask[pin] |= 1 << bit;
    input_level[pin] &= ~(1 << bit);
    input_level[pin] |= !!level << bit;
}

// simavr overwrites the inputs with the pull-ups when the port is written.
static void apply_inputs(uint8_t pin)
{
    uint8_t mask = input_mask[pin] & ~avr->data[pin + 1]; // DDR: only the inputs

    avr->data[pin] = (avr->data[pin] & ~mask) | (input_level[pin] & mask);
}

static uint16_t flash_word(uint32_t address)
{
    return avr->flash[address] | avr->flash[address + 1] << 8;
}

// Returns the value that the next instruction writes to an I/O register with OUT, or
// the bit that it sets with SBI. Returns 0 if it does something else.
static uint8_t next_written(uint8_t address)
{
    uint16_t opcode = flash_word(avr->pc);
    uint8_t io = address - 0x20;

    if ((opcode & 0xF800) == 0xB800 && ((opcode & 0x0F) | (opcode >> 5 & 0x30)) == io)
        return avr->data[opcode >> 4 & 0x1F];
    if ((opcode & 0xFF00) == 0x9A00 && (opcode >> 3 & 0x1F) == io)
        return 1 << (opcode & 7);
    return 0;
}

static int is_skip(uint16_t opcode)
{
    return (opcode & 0xFC08) == 0xFC00     // SBRC, SBRS
           || (opcode & 0xFC00) == 0x1000  // CPSE
           || (opcode & 0xFD00) == 0x9900; // SBIC, SBIS
}

// Executes one instruction, and corrects the errors of simavr 1.6. They are errors of
// the simulator only, the real ATmega8 works as described in its datasheet.
static void step(void)
{
    uint32_t pc = avr->pc;
    uint16_t opcode = flash_word(pc), next_opcode = flash_word(pc + 2);
    uint8_t clears_twint = next_written(TWCR) & 0x80;
    uint8_t clears_adif = next_written(ADCSRA) & 0x10;
    uint8_t twi_status = avr->data[TWSR];
    uint8_t adc;

    apply_inputs(PINB);
    apply_inputs(PINC);
    apply_inputs(PIND);

    avr_run(avr);
    if (avr->state == cpu_Done || avr->state == cpu_Crashed)
    {
        printf("The program has crashed at %.1f ms\n", sim_ms());
        exit(2);
    }

    // Some ADIW and SBIW instructions are skipped as if they were two words long.
    if (is_skip(opcode) && (next_opcode & 0xFE00) == 0x9600 && avr->pc == pc + 6)
        avr->pc -= 2;

    // The flags are not cleared by writing a one to them.
    if (clears_twint && avr->data[TWSR] == twi_status)
        avr->data[TWCR] &= ~0x80;
    if (clears_adif)
        avr->data[ADCSRA] &= ~0x10;

    // The free running mode of the A/D converter is missing: start the next conversion
    // if the converter is enabled (0x80), free running (0x20) and ready (not 0x40).
    adc = avr->data[ADCSRA];
    if ((adc & 0xE0) == 0xA0)
    {
        avr_io_addr_t io = ADCSRA - 0x20;

        avr->io[io].w.c(avr, ADCSRA, (adc | 0x40) & ~0x10, avr->io[io].w.param);
        avr->data[ADCSRA] |= adc & 0x10;
    }

    if (sim_after_step)
        sim_after_step();
}

void sim_run_ms(double ms)
{
    avr_cycle_count_t end = avr->cycle + ms * avr->frequency / 1000;

    while (avr->cycle < end)
        step();
}

double sim_ms(void)
{
    return avr->cycle * 1000.0 / avr->frequency;
}

void sim_test(const char *name)
{
    printf("%s\n", name);
}

void sim_check(int ok, const char *description)
{
    checks++;
    if (!ok)
        failures++;
    printf("  %s  %s\n", ok ? "ok    " : "FAILED", description);
    fflush(stdout);
}

int sim_result(void)
{
    printf("%d checks, %d failed\n\n", checks, failures);
    return failures ? 1 : 0;
}
