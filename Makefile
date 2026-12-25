MCU        = atmega8
F_CPU      = 16000000UL
PROGRAMMER = usbasp

TARGET = avr-spectrum-display
BUILD  = build
SRCS   = main.c bars.c spectrum.c lcd.c uart.c
OBJS   = $(SRCS:%.c=$(BUILD)/%.o)

CC     = avr-gcc
CFLAGS = -mmcu=$(MCU) -DF_CPU=$(F_CPU) -std=gnu99 -Os -Wall \
         -fpack-struct -fshort-enums -funsigned-char -funsigned-bitfields \
         -MMD -MP

all: $(BUILD)/$(TARGET).hex size

$(BUILD)/%.o: %.c Makefile | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/$(TARGET).elf: $(OBJS)
	$(CC) -mmcu=$(MCU) -Wl,-Map,$(BUILD)/$(TARGET).map -o $@ $^

$(BUILD)/$(TARGET).hex: $(BUILD)/$(TARGET).elf
	avr-objcopy -R .eeprom -O ihex $< $@

$(BUILD):
	mkdir -p $@

size: $(BUILD)/$(TARGET).elf
	avr-size $<

flash: $(BUILD)/$(TARGET).hex
	avrdude -p $(MCU) -c $(PROGRAMMER) -U flash:w:$<:i

# Runs the program in a simulator, see the README
test: $(BUILD)/$(TARGET).hex
	$(MAKE) -C test

clean:
	rm -rf $(BUILD) test/build

-include $(OBJS:.o=.d)

.PHONY: all size flash test clean
