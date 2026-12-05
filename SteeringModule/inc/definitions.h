#ifndef DEFINITIONS_H
#define DEFINITIONS_H

#include "common_defs.h"
#include <stdbool.h>
#include <stdio.h>
#include <avr/io.h>


void init_custom_stdout();
int uart_putchar(char c, FILE *stream);

typedef enum {
    MOTOR_SERVO_MSG_ID = 1,
    PID_DATA_MSG_ID,
    PID_PARAM_MSG_ID,
    MOTOR_MSG_ID,
} MESSAGE_IDS;

//MOTOR
#define MOTOR_FREQ 500
#define MOTOR_PRESCALER 64
#define TOP (F_CPU / (2UL * MOTOR_FREQ * MOTOR_PRESCALER))

//SERVO
#define SERVO_PW_TIME_MS_MIN 1
#define SERVO_PW_TIME_MS_MAX 2
#define SERVO_FREQ 50
#define SERVO_PRESCALER 8
#define SERVO_TOP_50HZ (F_CPU / (SERVO_FREQ * SERVO_PRESCALER) - 1) 

// Raw (un-trimmed) tick limits
#define SERVO_RAW_MIN ((SERVO_PW_TIME_MS_MIN * (uint32_t)F_CPU) / (1000UL * SERVO_PRESCALER))
#define SERVO_RAW_MAX ((SERVO_PW_TIME_MS_MAX * (uint32_t)F_CPU) / (1000UL * SERVO_PRESCALER))
#define SERVO_SPAN    (SERVO_RAW_MAX - SERVO_RAW_MIN)

// Signed trim percentage (-50 to +50) — scales automatically with clock & prescaler
#define SERVO_TRIM_PERCENT 15
#define SERVO_TRIM_OFFSET  ((int32_t)SERVO_SPAN * SERVO_TRIM_PERCENT / 100)

#define SERVO_PULSE_WIDTH_MIN   (SERVO_RAW_MIN + SERVO_TRIM_OFFSET)
#define SERVO_PULSE_WIDTH_MAX   (SERVO_RAW_MAX + SERVO_TRIM_OFFSET)
#define SERVO_START_PULSE_WIDTH (SERVO_PULSE_WIDTH_MIN + (SERVO_SPAN) / 2) 

//PID
#define SHIFT_SCALER_Q_PID 21
#define RECIPROCAL_R_PID ((1UL << SHIFT_SCALER_Q_ANGLE) / DT_MAX_VAL)

#define ENABLE_HIGH     PORTD |= (1 << PD3); _delay_us(1)
#define ENABLE_LOW      PORTD &= ~(1 << PD3); _delay_us(1)

#define INSTRUCTION 0
#define DATA 1

#endif