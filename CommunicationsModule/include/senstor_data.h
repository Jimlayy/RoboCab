#ifndef SENSOR_DATA_H
#define SENSOR_DATA_H
#include <stdint.h>
#include <time.h>

typedef struct {
    uint16_t distance;
    uint16_t speed_left;
    uint16_t speed_right;
    int16_t  gyro_z;
    int16_t  accel_x;
    struct timespec timestamp;   // when the packet arrived
    uint32_t packet_count;       // increases with each new packet
} sensor_data_t;

void sensor_data_update(const sensor_data_t *new_data);  // called by the reader thread
void sensor_data_get(sensor_data_t *out);                // called by the calculation thread

#endif