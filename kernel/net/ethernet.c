#include "net.h"
#include "../pci.h"
#include "lwip/init.h"
#include "lwip/timeouts.h"
#include "lwip/netif.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"
#include "runtime.h"

extern unsigned int platform_ticks_ms(void);
extern void web_service(void);

#define RING_COUNT 32
#define FRAME_SIZE 2048
#define RX_DONE 1
#define RX_END 2
#define TX_DONE 1

struct rx_descriptor {
    u64_t address;
    u16_t length, checksum;
    u8_t status, errors;
    u16_t special;
};
struct tx_descriptor {
    u64_t address;
    u16_t length;
    u8_t checksum_offset, command, status, checksum_start;
    u16_t special;
};
static volatile struct rx_descriptor rx_ring[RING_COUNT] __attribute__((aligned(128)));
static volatile struct tx_descriptor tx_ring[RING_COUNT] __attribute__((aligned(128)));
static u8_t rx_data[RING_COUNT][FRAME_SIZE] __attribute__((aligned(16)));
static u8_t tx_data[RING_COUNT][FRAME_SIZE] __attribute__((aligned(16)));
static unsigned rx_head, tx_head;
static volatile u32_t *mmio;
static struct netif nic;
static unsigned rx_packets, tx_packets, last_poll;
static unsigned random_state;
static int manual, reply_kind;
static char reply_host[64];
static int reply_tls, address_seen;
static unsigned adapter_started;

unsigned net_random(void)
{
    unsigned lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    random_state ^= lo + hi + platform_ticks_ms();
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

u32_t sys_now(void) { return platform_ticks_ms(); }

static int is_e1000(unsigned id, unsigned class_subclass)
{
    return class_subclass == 0x0200 &&
        (id == 0x100e8086 || id == 0x100f8086 || id == 0x10048086);
}

static void reg_write(unsigned reg, u32_t value) { mmio[reg / 4] = value; }
static u32_t reg_read(unsigned reg) { return mmio[reg / 4]; }

static err_t transmit(struct netif *interface, struct pbuf *p)
{
    (void)interface;
    volatile struct tx_descriptor *d = &tx_ring[tx_head];
    if (!(d->status & TX_DONE)) return ERR_MEM;
    if (p->tot_len > FRAME_SIZE) return ERR_BUF;
    pbuf_copy_partial(p, tx_data[tx_head], p->tot_len, 0);
    d->length = p->tot_len;
    d->status = 0;
    d->command = 0x0b; /* EOP, insert FCS, report status. */
    __asm__ volatile ("" ::: "memory");
    tx_head = (tx_head + 1) % RING_COUNT;
    reg_write(0x3818, tx_head);
    tx_packets++;
    return ERR_OK;
}

static err_t driver_start(struct netif *interface)
{
    reg_write(0x00d8, 0xffffffff); /* Polling driver, mask device IRQs. */
    reg_write(0x0100, 0);
    reg_write(0x0400, 0);
    reg_write(0, reg_read(0) | (1u << 6)); /* Set link up. */
    u32_t mac_lo = reg_read(0x5400), mac_hi = reg_read(0x5404);
    if (!(mac_lo || (mac_hi & 65535))) return ERR_IF;
    interface->hwaddr_len = 6;
    for (int i = 0; i < 4; i++) interface->hwaddr[i] = (u8_t)(mac_lo >> (8 * i));
    interface->hwaddr[4] = (u8_t)mac_hi;
    interface->hwaddr[5] = (u8_t)(mac_hi >> 8);
    reg_write(0x5404, mac_hi | 0x80000000);
    for (int i = 0; i < RING_COUNT; i++) {
        rx_ring[i].address = (uintptr_t)rx_data[i];
        tx_ring[i].address = (uintptr_t)tx_data[i];
        tx_ring[i].status = TX_DONE;
    }
    reg_write(0x2800, (uintptr_t)rx_ring);
    reg_write(0x2804, 0);
    reg_write(0x2808, sizeof(rx_ring));
    reg_write(0x2810, 0);
    reg_write(0x2818, RING_COUNT - 1);
    reg_write(0x3800, (uintptr_t)tx_ring);
    reg_write(0x3804, 0);
    reg_write(0x3808, sizeof(tx_ring));
    reg_write(0x3810, 0);
    reg_write(0x3818, 0);
    reg_write(0x0410, 10 | (8 << 10) | (6 << 20)); /* TIPG for copper. */
    reg_write(0x0400, 2 | 8 | (15 << 4) | (64 << 12));
    reg_write(0x0100, 2 | (1 << 15) | (1 << 26)); /* Broadcast, strip FCS. */
    interface->hostname = "vibeos";
    interface->name[0] = 'e';
    interface->name[1] = 'n';
    interface->mtu = 1500;
    interface->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    interface->output = etharp_output;
    interface->linkoutput = transmit;
    return ERR_OK;
}

void net_init(void)
{
    int bdf = pci_find_device(is_e1000);
    if (bdf < 0) return;
    u32_t bar = pci_read32((unsigned)bdf, 16);
    if ((bar & 1) || !(bar & ~15u) || ((bar & 6) == 4 && pci_read32((unsigned)bdf, 20))) return;
    pci_enable((unsigned)bdf, 6);
    mmio = (volatile u32_t *)(bar & ~15u);
    lwip_init();
    if (!netif_add(&nic, NULL, NULL, NULL, NULL, driver_start, ethernet_input)) {
        mmio = NULL;
        return;
    }
    adapter_started = platform_ticks_ms();
    netif_set_default(&nic);
    netif_set_up(&nic);
    if (reg_read(8) & 2) netif_set_link_up(&nic);
    dhcp_start(&nic);
}

int net_ready(void) { return mmio && netif_is_link_up(&nic) && (manual || dhcp_supplied_address(&nic)); }
/* Workstation can attach the virtual cable shortly after the desktop boots. */
int net_acquiring_address(void)
{
    if (!mmio) return 0;
    if (netif_is_link_up(&nic)) return !net_ready();
    return !address_seen && platform_ticks_ms() - adapter_started < 15000;
}
void net_observed_reply(unsigned peer_ip, const char *host, int secure)
{
    unsigned ip = lwip_ntohl(peer_ip);
    /* Distinguish an observed local/private service from a globally addressed
       peer. One successful reply is evidence about that peer, not every site. */
    unsigned first = ip >> 24;
    int private_ip = first == 10 || first == 127 || (ip >> 20) == 0xac1 ||
        (ip >> 16) == 0xc0a8 || (ip >> 16) == 0xa9fe || (ip >> 22) == 0x191;
    reply_kind = private_ip || ((peer_ip & netif_ip4_netmask(&nic)->addr) ==
        (netif_ip4_addr(&nic)->addr & netif_ip4_netmask(&nic)->addr)) ? 1 : 2;
    snprintf(reply_host, sizeof(reply_host), "%s", host);
    reply_tls = secure;
}
const char *net_status(void)
{
    if (!mmio) return "No supported Ethernet adapter";
    if (!netif_is_link_up(&nic)) return "Ethernet cable disconnected";
    if (!net_ready()) return "Waiting for a DHCP address";
    if (reply_kind == 2) return "Public IPv4 service reached";
    if (reply_kind == 1) return "LAN service reached";
    return manual ? "Ethernet configured (manual IP)" : "LAN connected";
}

void net_details(char *out, unsigned capacity)
{
    if (!net_ready()) { snprintf(out, capacity, "%s", net_status()); return; }
    char ip[16], gw[16], dns[16];
    ip4addr_ntoa_r(netif_ip4_addr(&nic), ip, sizeof(ip));
    ip4addr_ntoa_r(netif_ip4_gw(&nic), gw, sizeof(gw));
    ipaddr_ntoa_r(dns_getserver(0), dns, sizeof(dns));
    snprintf(out, capacity, "%s  IP %s  gateway %s  DNS %s  RX %u TX %u%s%s", net_status(), ip, gw, dns, rx_packets, tx_packets,
        reply_kind ? (reply_tls ? "  HTTPS reply: " : "  HTTP reply: ") : "", reply_kind ? reply_host : "");
}

void net_poll(void)
{
    unsigned now = platform_ticks_ms();
    if (!mmio || last_poll == now) return;
    last_poll = now;
    if (!!(reg_read(8) & 2) != !!netif_is_link_up(&nic)) {
        reply_kind = 0;
        if (reg_read(8) & 2) netif_set_link_up(&nic);
        else netif_set_link_down(&nic);
    }
    for (int budget = 0; budget < 12 && (rx_ring[rx_head].status & RX_DONE); budget++) {
        volatile struct rx_descriptor *d = &rx_ring[rx_head];
        u16_t length = d->length;
        if ((d->status & RX_END) && !d->errors && length <= FRAME_SIZE && length >= 14) {
            struct pbuf *p = pbuf_alloc(PBUF_RAW, length, PBUF_POOL);
            if (p) {
                if (pbuf_take(p, rx_data[rx_head], length) != ERR_OK || nic.input(p, &nic) != ERR_OK) pbuf_free(p);
                rx_packets++;
            }
        }
        d->status = 0;
        __asm__ volatile ("" ::: "memory");
        reg_write(0x2818, rx_head);
        rx_head = (rx_head + 1) % RING_COUNT;
    }
    sys_check_timeouts();
    if (net_ready()) address_seen = 1;
    web_service();
}

/* Validate all four addresses before changing a live interface. */
const char *net_configure(const char *address, const char *mask, const char *gateway, const char *resolver)
{
    if (!mmio) return "No supported Ethernet adapter";
    ip4_addr_t ip, subnet, gw, dns;
    if (!address) {
        web_stop();
        manual = reply_kind = 0;
        netif_set_addr(&nic, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4);
        dns_setserver(0, IP_ADDR_ANY);
        return dhcp_start(&nic) == ERR_OK ? NULL : "DHCP could not start";
    }
    if (!ip4addr_aton(address, &ip) || !ip4addr_aton(mask, &subnet) ||
        !ip4addr_aton(gateway, &gw) || !ip4addr_aton(resolver, &dns))
        return "Use IPv4 dotted decimal addresses";
    unsigned m = lwip_ntohl(subnet.addr), bits = ~m, id = lwip_ntohl(ip.addr);
    if (!m || (bits & (bits + 1))) return "Netmask bits must be contiguous";
    if ((id >> 24) == 0 || (id >> 24) == 127 || (id >> 24) >= 224 ||
        (bits > 1 && (!(id & bits) || (id & bits) == bits)))
        return "Choose a unicast host address on this subnet";
    if (gw.addr && (!ip4_addr_netcmp(&gw, &ip, &subnet) || gw.addr == ip.addr ||
        (bits > 1 && (!(lwip_ntohl(gw.addr) & bits) || (lwip_ntohl(gw.addr) & bits) == bits))))
        return "Gateway must be another host on this subnet";
    if (dns.addr && (lwip_ntohl(dns.addr) >> 24) >= 224) return "Choose a unicast DNS address";
    web_stop();
    dhcp_release_and_stop(&nic);
    reply_kind = 0;
    manual = 1;
    netif_set_addr(&nic, &ip, &subnet, &gw);
    dns_setserver(0, &dns);
    return NULL;
}
