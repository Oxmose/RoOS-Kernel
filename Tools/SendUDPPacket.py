import socket
import sys
import time


def main():
    # --- CONFIGURATION ---
    DESTINATION = ("192.168.0.41", 12345)
    TARGET_PPS = 100000000
    MAX_TARGET_PPS = 1000000000
    UDP_PAYLOAD_SIZE = 1472

    if not 1 <= TARGET_PPS <= MAX_TARGET_PPS:
        print(f"[-] Target speed must be between 1 and {MAX_TARGET_PPS} packets per second.")
        sys.exit(1)

    payload = b"X" * UDP_PAYLOAD_SIZE
    packet_interval = 1.0 / TARGET_PPS

    print(f"[*] Destination: {DESTINATION[0]}:{DESTINATION[1]}")
    print(f"[*] Target speed: {TARGET_PPS} packets per second")
    print(f"[*] UDP payload size: {len(payload)} bytes")

    packet_count = 0
    next_report = time.perf_counter() + 1.0
    next_packet_time = time.perf_counter()

    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            print("[+] Transmission started. Press Ctrl+C to stop.")
            while True:
                delay = next_packet_time - time.perf_counter()
                if delay > 0:
                    time.sleep(delay)

                sock.sendto(payload, DESTINATION)
                packet_count += 1
                now = time.perf_counter()
                next_packet_time += packet_interval
                if next_packet_time < now:
                    next_packet_time = now

                if now >= next_report:
                    print(f" -> Sent: {packet_count} packets in the last second")
                    packet_count = 0
                    next_report = now + 1.0

    except KeyboardInterrupt:
        print("\n[+] Transmission halted cleanly by user.")
    except OSError as error:
        print(f"[-] UDP transmission failed: {error}")
        sys.exit(1)


if __name__ == "__main__":
    main()
