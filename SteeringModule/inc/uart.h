#ifndef UART_H
#define UART_H

#include <avr/io.h>
#include <avr/interrupt.h>
#include <stdlib.h>
#include "definitions.h"
#include "common_defs.h"

// Init UART with given baud rate
void uart_init();

#endif