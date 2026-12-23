/* ifconfig: Network interface status. */
#include <nova.h>

int main(void) {
    struct netinfo n;
    char a[16], b[16], c[16], d[16];
    if (SC(netinfo, &n)) die("no network interface");
    ip_str(a, n.ip); ip_str(b, n.mask); ip_str(c, n.gateway); ip_str(d, n.dns);
    printf("%s (%s) %s, %02x:%02x:%02x:%02x:%02x:%02x\n", n.name, n.driver, n.up ? "link up" : "no link", n.mac[0], n.mac[1], n.mac[2], n.mac[3], n.mac[4], n.mac[5]);
    if (n.up) printf("  speed %u Mbit/s, %s duplex\n", n.speed, n.full_duplex ? "full" : "half");
    printf("  address %s  mask %s\n  gateway %s  dns %s\n", n.configured ? a : "none", b, c, d);
    printf("  rx %lu packets, %lu bytes, %lu dropped\n  tx %lu packets, %lu bytes\n", n.rx_packets, n.rx_bytes, n.rx_dropped, n.tx_packets, n.tx_bytes);
    return 0;
}
