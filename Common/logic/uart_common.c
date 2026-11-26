#include "uart_common.h"

uint8_t uart_read_available(uint8_t rx_head, uint8_t rx_tail){
    return (rx_tail != rx_head);
}

uint8_t read_uart_byte(volatile uint8_t *rx_tail, volatile uint8_t rx_buffer[UART_MAX_PAYLOAD_LENGTH]){
    uint8_t data = rx_buffer[*rx_tail];
    *rx_tail = (*rx_tail + 1) % UART_MAX_PAYLOAD_LENGTH; // calculate new tail
    return data;
}

void send_port_identifier(uint8_t fd){
    uint8_t len = 2;
    uint8_t msg_id = COM_MODULE_PORT_ID;
    uint8_t checksum = msg_id ^ fd;
    uint8_t packet[] = {UART_HEADER_BYTE, len, msg_id, fd, checksum};

    for (size_t i = 0; i < ARRAY_SIZE(packet); i++){
        while (!(UCSR0A & (1<<UDRE0))); // wait for UART to become available
        UDR0 = packet[i];
    }
}