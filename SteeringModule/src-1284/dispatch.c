#include "dispatch.h"

void dispatch_data(const uint8_t *payload, uint8_t payload_length){
    printf("--- NEW DATA --- (message id: %u)\n", payload[MESSAGE_ID_IDX]);
    switch (payload[MESSAGE_ID_IDX])
    {   

    case MOTOR_SERVO_MSG_ID:  // motor and servo 
        get_motor_servo_data()->motor_dir = payload[MOTOR_DIR_IDX];
        get_motor_servo_data()->motor_brake = payload[MOTOR_BRAKE_IDX];
        get_motor_servo_data()->motor_speed = payload[MOTOR_SPEED_IDX];

        if (((uint16_t)payload[SERVO_PULSE_WIDTH_HB_IDX] << 8) + payload[SERVO_PULSE_WIDTH_LB_IDX] < SERVO_PULSE_WIDTH_MIN) {
            get_motor_servo_data()->servo_pulse_width = SERVO_PULSE_WIDTH_MIN;
        } else if (((uint16_t)payload[SERVO_PULSE_WIDTH_HB_IDX] << 8) + payload[SERVO_PULSE_WIDTH_LB_IDX] > SERVO_PULSE_WIDTH_MAX){
            get_motor_servo_data()->servo_pulse_width = SERVO_PULSE_WIDTH_MAX;
        } else {
            get_motor_servo_data()->servo_pulse_width = (payload[SERVO_PULSE_WIDTH_HB_IDX] << 8) | payload[SERVO_PULSE_WIDTH_LB_IDX];
        }

        printf("Motor Direction: %u\n", get_motor_servo_data()->motor_dir);
        printf("Motor Brake: %u\n", get_motor_servo_data()->motor_brake);
        printf("Motor Speed: %u\n", get_motor_servo_data()->motor_speed);
        printf("Servo PW: %u\n\n", get_motor_servo_data()->servo_pulse_width);

        get_motor_servo_data()->new_data_is_ready = 1;
        break;

    case PID_DATA_MSG_ID:
        get_pid_data()->dt = payload[DT_IDX];
        get_pid_data()->sensor_in = (payload[SENSOR_IN_H_IDX] << 8) | (payload[SENSOR_IN_L_IDX]);
        get_pid_data()->wanted_in = (payload[WANTED_SENSOR_IN_H_IDX] << 8) | (payload[WANTED_SENSOR_IN_L_IDX]);
        get_pid_data()->sensor_mode = payload[SENSOR_MODE_IDX];
        get_pid_data()->new_data_is_ready = 1;
    break;

    case PID_PARAM_MSG_ID:
        get_pid_params()->k_d = payload[K_D_IDX];
        get_pid_params()->k_p = payload[K_P_IDX];
    break;

    case PORT_ID_MSG_ID:
        send_port_identifier();
    break;
    default:
        break;
    }
}