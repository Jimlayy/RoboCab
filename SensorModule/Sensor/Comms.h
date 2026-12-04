// Packs sensor data into a binary frame and sends it to the communications module on UART0.
// Hardware:
// UART0 TX (PD1), 115200 baud, set up by init_UART() in DistanceSensor.h
//
// Frame layout:
//   [HEADER][LENGTH][PAYLOAD: LENGTH bytes][CHECKSUM]
//   CHECKSUM = (LENGTH + all payload bytes) & 0xFF
//
// Payload: the sensor values appended in this order, 23 bytes, little-endian:
//   offset  size  field
//    0      4     time_ms        uint32  ms since start
//    4      2     dist_adc       uint16  raw ADC value from IR distance sensor (0-1023)
//    6      4     left_pulses    uint32  hall pulses since start
//   10      4     right_pulses   uint32
//   14      2     left_tslp      uint16  ms since last left pulse (capped at 65535)
//   16      2     right_tslp     uint16  ms since last right pulse (capped at 65535)
//   18      2     fwd_accel      int16   raw forward acceleration, 4096 counts = 1 g
//   20      2     yaw_rate       int16   raw rotation around vertical axis, 128 counts = 1 deg/s
//   22      1     flags          uint8   bit0: IMU read ok

#ifndef COMMS_HW_H
#define COMMS_HW_H

#include <avr/io.h>
#include <stdint.h>

#include "Odometry.h"
#include "IMU.h"

#define PKT_HEADER          0xAA    // set to whatever your protocol uses
#define PKT_SENSOR_LEN      23

// Which IMU axes to send, depending on how the board is mounted in the robot.
// Change the axis (ax/ay/az, gx/gy/gz) or add a minus sign to flip direction.
#define FORWARD_ACCEL(imu)  ((imu)->ax)     // the board axis pointing forward
#define YAW_RATE(imu)       ((imu)->gz)     // the vertical axis (Z, from az ~ +1 g at rest)

static void uart_send_byte(uint8_t b) {
    while (!(UCSR0A & (1<<UDRE0)));     // wait for UART to be ready
    UDR0 = b;
}

// Write values into the buffer low byte first (little-endian)
static uint8_t *put_u16(uint8_t *p, uint16_t v) {
    p[0] = v; p[1] = v >> 8;
    return p + 2;
}

static uint8_t *put_u32(uint8_t *p, uint32_t v) {
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
    return p + 4;
}

static uint16_t cap_u16(uint32_t v) { return v > 0xFFFF ? 0xFFFF : (uint16_t)v; }

void send_sensor_packet(uint16_t dist, const odometry_sample_t *odo, const imu_sample_t *imu) {
    uint8_t payload[PKT_SENSOR_LEN];
    uint8_t *p = payload;
    uint8_t sum;

    p = put_u32(p, odo->now_ms);
    p = put_u16(p, dist);
    p = put_u32(p, odo->left_pulses);
    p = put_u32(p, odo->right_pulses);
    p = put_u16(p, cap_u16(odo->left_tslp));
    p = put_u16(p, cap_u16(odo->right_tslp));
    p = put_u16(p, (uint16_t)FORWARD_ACCEL(imu));
    p = put_u16(p, (uint16_t)YAW_RATE(imu));
    *p = imu->ok ? 0x01 : 0x00;

    uart_send_byte(PKT_HEADER);
    uart_send_byte(PKT_SENSOR_LEN);
    sum = PKT_SENSOR_LEN;
    for (uint8_t i = 0; i < PKT_SENSOR_LEN; i++) {
        uart_send_byte(payload[i]);
        sum += payload[i];
    }
    uart_send_byte(sum);
}

#endif