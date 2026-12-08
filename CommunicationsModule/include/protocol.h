#ifndef PROTOCOL_H
#define PROTOCOL_H
#define PKT_SENSOR          0x10   // #28: must differ from COM_MODULE_PORT_ID (1) in common_defs.h
#define PKT_SENSOR_LEN      24     // type + dist(2) + 4 x odo(4) + accel(2) + gyro(2) + imu_ok(1)

#define PKT_MAN_STEERING      1
#define PKT_MAN_STEERING_LEN  6    // type + dir + brake + speed + angle(2)
#define PKT_PID_DATA          2
#define PKT_PID_DATA_LEN      7    // type + dt + measured(2) + wanted(2) + mode
#define PKT_PID_PARAMS        3
#define PKT_PID_PARAMS_LEN    3    // type + kp + kd
#define PKT_MOTOR             4
#define PKT_MOTOR_LEN         4    // type + dir + brake + speed
#endif