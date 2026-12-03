#include "uart_send.h"

void parse_data(const uint8_t *payload, uint8_t payload_length){
    if (payload[MESSAGE_ID_IDX] == PKT_WHO_ARE_YOU){    
        send_port_identifier(FD_SENSOR_MODULE);
    }
}