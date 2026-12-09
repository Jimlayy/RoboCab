#ifndef LCD_H
#define LCD_H

#include <avr/io.h>
#include <stdbool.h>
#include <util/delay.h>

// LCD macros
#define ENABLE_HIGH     PORTD |= (1 << PD3); _delay_us(1)
#define ENABLE_LOW      PORTD &= ~(1 << PD3); _delay_us(1)

#define INSTRUCTION 0
#define DATA 1

void wait_for_low_busy_flag();

void write_lcd_data(bool data_type, uint8_t data);

void init_lcd();

void update_lcd();

#endif