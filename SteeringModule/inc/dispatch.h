#ifndef DISPATCH_H
#define DISPATCH_H

#include <stdio.h>
#include "definitions.h"
#include "pwm.h"
#include "uart_common.h"

// assigns variables in some UART_DATA struct depending on which message_id is given.
void dispatch_data(const uint8_t *payload, uint8_t payload_length);

#endif