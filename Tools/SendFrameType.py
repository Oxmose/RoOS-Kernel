from scapy.all import Ether, Dot1Q, IP, IPv6, ARP, UDP, TCP, ICMP, Raw, sendp

# --- Configuration ---
IFACE = "tap0"  # Change to your network interface (e.g., "eth0", "en0", "Wi-Fi")

# Destination MACs
MAC_BCAST = "ff:ff:ff:ff:ff:ff"
MAC_MCAST = "01:00:5e:00:00:01"  # Standard IPv4/generic multicast MAC
MAC_A = "52:54:00:12:34:56"
MAC_B = "00:11:22:33:44:bb"

destinations = [
    ("Multicast", MAC_MCAST),
    ("Broadcast", MAC_BCAST),
    ("MAC A", MAC_A),
    ("MAC B", MAC_B),
]

# Define the protocol payloads (Layer 3 / 2.5)
protocols = {
    "IPv4 UDP": IP(dst="255.255.255.255") / UDP(dport=12345) / Raw(load="IPv4 UDP test"),
    "IPv4 TCP": IP(dst="255.255.255.255") / TCP(dport=80, flags="S") / Raw(load="IPv4 TCP test"),
    "IPv4 ICMP": IP(dst="255.255.255.255") / ICMP(type="echo-request") / Raw(load="IPv4 ICMP test"),
    "IPv4 Unknown": IP(dst="255.255.255.255", proto=253) / Raw(load="IPv4 unknown protocol test"),
    #"ARP": ARP(pdst="192.168.1.100"),
    #"IPv6": IPv6(dst="2001:db8::1") / UDP(dport=12345) / Raw(load="IPv6 test"),
    #"VLAN": Dot1Q(vlan=10)
    #/ IP(dst="192.168.1.100")
    #/ UDP(dport=12345)
    #/ Raw(load="VLAN test"),
}

packets = []

# Generate 28 packets total (7 types x 4 destinations)
for proto_name, payload in protocols.items():
    for dest_name, dst_mac in destinations:
        # Use standard IPv6 multicast MAC (33:33:...) if sending IPv6 multicast
        actual_mac = (
            "33:33:00:00:00:01"
            if (proto_name == "IPv6" and dest_name == "Multicast")
            else dst_mac
        )

        pkt = Ether(dst=actual_mac) / payload
        packets.append(pkt)
        print(f"Prepared {proto_name:<4} -> {dest_name:<9} ({actual_mac})")

# Send all 16 packets at Layer 2
sendp(packets, iface=IFACE, verbose=False, inter=0.1)
print(f"\nSuccessfully sent {len(packets)} packets on {IFACE}.")