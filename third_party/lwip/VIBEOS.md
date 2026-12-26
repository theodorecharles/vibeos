# VibeOS networking dependency

The IPv4 core and headers in this directory come from lwIP 2.2.1, release tag
`STABLE-2_2_1_RELEASE`, commit `77dcd25a72509eb83f72b033d219b1d40cd8eb95`.
See [upstream](https://github.com/lwip-tcpip/lwip/tree/STABLE-2_2_1_RELEASE)
and [COPYING](COPYING). The VibeOS port, driver and options live in
`kernel/net/`. This build uses the cooperative IPv4, Ethernet, ARP, ICMP,
DHCP, DNS, UDP and TCP paths.
