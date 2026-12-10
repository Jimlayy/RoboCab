#include <stdio.h>
#include <time.h>
#include <stdbool.h> 
#include "packet_handler.h"
#include "protocol.h"
#include "port.h"
#include "common_defs.h"
#include "sensor_data.h"

#define DEBUG_UART 0   // #23: 1 = print every frame sent to the steering module (40 per second)

// Assemble two bytes into a 16-bit number (little-endian: low byte first)
static uint16_t get_u16(const uint8_t *p) { return (uint16_t)(p[0]) | (p[1]<<8); }
static int16_t  get_i16(const uint8_t *p) { return (int16_t)get_u16(p); }

// Assemble four bytes into a 32-bit number (little-endian: low byte first)
static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0]         | ((uint32_t)p[1] << 8) |
          ((uint32_t)p[2] << 16)  | ((uint32_t)p[3] << 24);
}

// Split a 16-bit number into two bytes (big-endian: high byte first, as the steering module reads it)
static void put_u16(uint8_t *p, uint16_t v) { p[0] = (v>>8) & 0xFF; p[1] = (v); }

/* ---------- Receiving ---------- */

// Updates corresponding shared data memory
void save_packet(const uint8_t *data, uint8_t len)
{
    if (len < 1) return;

    switch (data[0]) {
    case PKT_SENSOR: {
        if (len != PKT_SENSOR_LEN) {
            fprintf(stderr, "Sensor packet has wrong length: %u\n", len);
            return;
        }
        sensor_data_t s = {0};
        s.distance              = get_u16(&data[1]);
        s.odo_left_pulse        = get_u32(&data[3]);             // Not yet decided format
        s.odo_right_pulse       = get_u32(&data[7]);
        s.odo_left_tslp         = get_u32(&data[11]);
        s.odo_right_tslp        = get_u32(&data[15]); 
        s.accel_x               = get_i16(&data[19]);
        s.gyro_z                = get_i16(&data[21]);
        s.imu_ok                = data[23];
        clock_gettime(CLOCK_MONOTONIC, &s.timestamp);
        sensor_data_update(&s);
        break;
    }

    case COM_MODULE_PORT_ID:     // a late reply to "who are you?" (identify_port): nothing to do
        break;

    default:
        fprintf(stderr, "Unknown packet type 0x%02X\n", data[0]);
    }
}

/* ---------- Sending ---------- */

// Wraps the payload in header/length/ and writes it to the port
int send_packet(int fd, const uint8_t *data, uint8_t len)
{
    if (len < 1 || len > UART_MAX_PAYLOAD_LENGTH) {
        fprintf(stderr, "send_packet: invalid length %u\n", len);
        return -1;
    }

    uint8_t frame[UART_MAX_PAYLOAD_LENGTH + 4];
    uint8_t checksum = 0;

    frame[0] = UART_HEADER_BYTE;
    frame[1] = len;
    for (uint8_t i = 0; i < len; i++){
        frame[2 + i] = data[i];
        checksum = checksum ^ data[i];
    }
    frame[2 + len] = checksum;

    #if DEBUG_UART
        printf("[uart] frame (%u):", len + 3);
        for (size_t i = 0; i < (size_t)len + 3; i++)
            printf(" %02X", frame[i]);
        printf("\n");
    #endif


    return write_all(fd, frame, (size_t)len + 3);
}

// send manual mode steering parameters. Angle is between 1000 and 2000
int send_manual_steering(int fd, bool motor_dir, bool motor_brake, uint8_t speed, uint16_t angle)
{
    uint8_t data[PKT_MAN_STEERING_LEN];
    data[0] = PKT_MAN_STEERING;
    data[1] = motor_dir;
    data[2] = motor_brake;
    data[3] = speed;
    put_u16(&data[4], angle);
    return send_packet(fd, data, sizeof data);
   
}

// send autonomos mode steering parameters.
// [2, dt, measured_H, measured_L, wanted_H, wanted_L, mode], same order as the steering module's PID_DATA_PAYLOAD_IDX
int send_pid_data(int fd, uint8_t dt_ms, uint8_t mode, int16_t measured, int16_t wanted)
{
    uint8_t d[PKT_PID_DATA_LEN];
    d[0] = PKT_PID_DATA;
    d[1] = dt_ms;
    put_u16(&d[2], (uint16_t)measured);
    put_u16(&d[4], (uint16_t)wanted);
    d[6] = mode;
    return send_packet(fd, d, sizeof d);
}

int send_pid_params(int fd, uint8_t kp, uint8_t kd)
{
    uint8_t d[PKT_PID_PARAMS_LEN] = { PKT_PID_PARAMS, kp, kd };
    return send_packet(fd, d, sizeof d);
}

int send_motor(int fd, bool dir, bool brake, uint8_t speed)
{
    uint8_t d[PKT_MOTOR_LEN] = { PKT_MOTOR, dir, brake, speed };
    return send_packet(fd, d, sizeof d);
}
