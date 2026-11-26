#ifndef COMMON_DEFS_H
#define COMMON_DEFS_H

// UART
#define BAUD_RATE 9600
#define UART_MAX_PAYLOAD_LENGTH 64
#define UART_HEADER_BYTE 0xAA

#define MESSAGE_ID_IDX 0    // index of message id in uart payload

// macros for the file descriptors corresponding to each module, for port identification
#define FD_SENSOR_MODULE 1
#define FD_STEERING_MODULE 2

#define PKT_WHO_ARE_YOU 0   // MSG_ID used for sending request to get port identifier from sensor/steering module
#define COM_MODULE_PORT_ID 1  // MSG_ID used for sending port_id to communications module


// OTHER
#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof(arr[0]))

#endif