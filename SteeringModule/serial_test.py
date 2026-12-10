import time
import serial

PORT = "COM7"  # Match your USB-to-UART adapter's COM/devTTY port
BAUD = 9600  


def build_packet(speed: int, direction: int, servo_ticks: int, brake: int = 0) -> bytes:
    header = 0xAA
    payload_len = 0x06
    msg_id = 0x01
    servo_hi = (servo_ticks >> 8) & 0xFF
    servo_lo = servo_ticks & 0xFF

    payload = [msg_id, direction, brake, speed, servo_hi, servo_lo]

    checksum = 0
    for b in payload:
        checksum ^= b

    return bytes([header, payload_len, *payload, checksum])


with serial.Serial(PORT, BAUD, timeout=0.5) as ser:
    sleep_time = 1.5

    print("FULL LEFT")
    pkt = build_packet(speed=0x00, direction=0x00, servo_ticks=1000, brake=0)
    ser.write(pkt)
    time.sleep(sleep_time) 
    

    print("FULL RIGHT")
    pkt = build_packet(speed=0x00, direction=0x00, servo_ticks=2000, brake=0)
    ser.write(pkt)
    time.sleep(sleep_time) 
    

    print("MIDDLE")
    pkt = build_packet(speed=0x00, direction=0x00, servo_ticks=1500, brake=0)
    ser.write(pkt)
    time.sleep(sleep_time)
    

    print("FULL SPEED FORWARD")
    pkt = build_packet(speed=0xFF, direction=0x01, servo_ticks=1500, brake=0)
    ser.write(pkt)
    time.sleep(sleep_time)
    

    print("FULL SPEED BACKWARDS")
    pkt = build_packet(speed=0xFF, direction=0x00, servo_ticks=1500, brake=0)
    ser.write(pkt)
    time.sleep(sleep_time)  
     

    print("BRAKE")
    pkt = build_packet(speed=0xFF, direction=0x00, servo_ticks=1500, brake=1)
    ser.write(pkt)
    time.sleep(sleep_time) 