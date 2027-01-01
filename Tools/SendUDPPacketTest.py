import socket
import sys
import time

# --- CONFIGURATION ---
DEST_IP = "192.168.0.41"
WORKERS = [
    {"id": 0, "src_ip": "192.168.0.2", "src_port": 12345, "dst_port": 12345},
    {"id": 1, "src_ip": "192.168.0.3", "src_port": 12346, "dst_port": 12346},
]
TARGET_MBPS_PER_IP = 6000.0  # Set to 0 for unthrottled max speed
UDP_PAYLOAD_SIZE = 1472
BURST_PER_STREAM = 32


def main():
    payload = b"X" * UDP_PAYLOAD_SIZE
    sockets = []
    send_fns = []

    if TARGET_MBPS_PER_IP > 0:
        target_pps_per_ip = (TARGET_MBPS_PER_IP * 1024 * 1024) / (UDP_PAYLOAD_SIZE * 8)
        total_target_pps = target_pps_per_ip * len(WORKERS)
        burst_packets = BURST_PER_STREAM * len(WORKERS)
        burst_interval = burst_packets / total_target_pps
        print(
            f"[*] Capped speed: {TARGET_MBPS_PER_IP:.0f} Mbps/IP "
            f"({target_pps_per_ip:,.0f} pkt/s per IP, {total_target_pps:,.0f} pkt/s total)"
        )
    else:
        burst_packets = BURST_PER_STREAM * len(WORKERS)
        burst_interval = 0.0
        print("[*] Unthrottled max speed mode")

    print(f"[*] Target: {DEST_IP}:12345 & 12346 | Payload: {UDP_PAYLOAD_SIZE} bytes")

    for cfg in WORKERS:
        worker_id = cfg["id"]
        src_ip = cfg["src_ip"]
        src_port = cfg["src_port"]
        dst = (DEST_IP, cfg["dst_port"])

        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 4 * 1024 * 1024)

        try:
            sock.bind((src_ip, src_port))
            print(f"[Stream {worker_id}] Bound to {src_ip}:{src_port} -> {dst[0]}:{dst[1]}")
        except OSError:
            sock.bind(("0.0.0.0", src_port))
            print(
                f"[Stream {worker_id}] Warning: {src_ip} not configured on host; "
                f"bound to 0.0.0.0:{src_port} -> {dst[0]}:{dst[1]}"
            )

        sock.connect(dst)
        sockets.append(sock)
        send_fns.append(sock.send)

    send0, send1 = send_fns[0], send_fns[1]
    total_packets = 0
    last_packets = 0
    last_time = time.perf_counter()
    next_report = last_time + 1.0
    next_burst_time = last_time

    print("[+] Transmission started. Press Ctrl+C to stop.")
    try:
        while True:
            if burst_interval > 0.0:
                now = time.perf_counter()
                if now < next_burst_time:
                    continue
                next_burst_time += burst_interval
                # Reset pace anchor if host stalled so it doesn't fire a giant catch-up spike
                if now - next_burst_time > 0.05:
                    next_burst_time = now + burst_interval

            for _ in range(BURST_PER_STREAM):
                send0(payload)
                send1(payload)
            total_packets += burst_packets

            now = time.perf_counter()
            if now >= next_report:
                delta_pkts = total_packets - last_packets
                delta_time = now - last_time
                mbps = (delta_pkts * UDP_PAYLOAD_SIZE * 8) / (delta_time * 1024 * 1024)
                print(f" -> Sent: {delta_pkts} pkt/s ({mbps:.1f} Mbps)")
                last_packets = total_packets
                last_time = now
                next_report = now + 1.0
    except KeyboardInterrupt:
        print("\n[+] Stopping sender...")
    except OSError as error:
        print(f"[-] UDP transmission failed: {error}")
        sys.exit(1)
    finally:
        for sock in sockets:
            sock.close()
        print("[+] Transmission halted cleanly.")


if __name__ == "__main__":
    main()