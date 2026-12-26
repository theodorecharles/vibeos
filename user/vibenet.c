/* VibeNet: Interactive Networking & Protocol Visual Lab for VibeOS
 * (native x86-64 ELF64, 640x360 software framebuffer via art_gfx.h).
 *
 * Pure freestanding C99/GNU11, zero host libc, pure integer arithmetic.
 *
 * 3 Interactive Labs (Tabs 1..3):
 *   1. IPv4 CIDR Subnet Calculator & 32-Bit Binary Bit Visualizer
 *      - Interactive 4-octet controls, /0..32 prefix slider, quick CIDR pills,
 *        5 presets (QEMU 10.0.2.15/24, LAN 192.168.1.42/24, RFC1918 172.16.0.1/16,
 *        Subnet 10.10.5.99/27, Loopback 127.0.0.1/8)
 *      - Exact Network, Broadcast, Subnet Mask, Wildcard, First/Last Usable,
 *        Total/Usable Hosts (64-bit safe for /0, RFC 3021 /31, Host /32),
 *        IP Class & RFC Scope, and clickable 32-bit Network vs Host bit grid
 *   2. Animated Protocol Sequence Lab
 *      - Live animated Client <-> VibeOS Server packet diagrams for:
 *          * TCP 3-Way Handshake, Data & FIN Teardown (RFC 9293)
 *          * VibeOS SSH-2 (Curve25519 + ECDSA-P256 + AES-128-CTR + HMAC-SHA2-256)
 *          * HTTPS TLS 1.2 + BearSSL (ECDHE + ChaCha20-Poly1305 + X.509 + HTTP/1.1)
 *          * DHCP DORA + ARP Probe + Renewal (RFC 2131 / 5227)
 *      - Play/Pause, Step Prev/Next, 1x/2x Speed, clickable packet inspection
 *        with live flags, decoded header fields, wire hex, and RFC notes
 *   3. Ethernet + IPv4 + TCP + SSH-2 Packet Header Bit-Layout Inspector
 *      - Visual RFC-accurate 32-bit ruler (0..31) diagram for Ethernet II,
 *        IPv4 (20 B), TCP (20 B), and SSH-2 Binary Packet framing
 *      - Clickable field blocks with live decoded values, RFC descriptions,
 *        highlighted raw header hex dump, live RFC 1071 IPv4 & TCP checksum
 *        verification (with Corrupt Bit / Router Hop TTL-1 / Recalc),
 *        IEEE 802.3 CRC-32 FCS verification, and AES-128-CTR padding verifier
 *
 * Exports:
 *   e / e:Txt : /home/user/vibenet.txt
 *   s / s:Bmp : /home/user/vibenet.bmp
 *
 * CLI:
 *   --help, -h  : print usage
 *   --self-test : verify CIDR math (10.0.2.15/24, 192.168.10.77/26, /0, /31, /32),
 *                 RFC 1071 IPv4 checksum, TCP checksum, Ethernet CRC-32, SSH-2
 *                 block framing, render & export /home/user/vibenet-test.bmp,
 *                 print "vibenet: OK" and exit 0
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Palette & Studio Constants
 * ========================================================================= */
#define VN_WELL2      0x080c14u
#define VN_CYAN       0x22d3eeu
#define VN_CYAN_DIM   0x0e2a38u
#define VN_CYAN_BDR   0x1b5972u
#define VN_AMBER      0xfbbf24u
#define VN_AMBER_DIM  0x32250du
#define VN_AMBER_BDR  0x6b4e16u
#define VN_GREEN      0x4ade80u
#define VN_GREEN_DIM  0x102c1du
#define VN_PURP       0xc084fcu
#define VN_PURP_DIM   0x26163au
#define VN_PINK       0xf43f5eu
#define VN_PINK_DIM   0x381320u
#define VN_BLUE       0x60a5fau
#define VN_BLUE_DIM   0x132642u
#define VN_TEAL       0x2dd4bfu

enum {
    TAB_CIDR   = 0,
    TAB_PROTO  = 1,
    TAB_HEADER = 2
};

enum {
    PROTO_TCP  = 0,
    PROTO_SSH2 = 1,
    PROTO_TLS  = 2,
    PROTO_DHCP = 3,
    PROTO_COUNT = 4
};

enum {
    HDR_ETH  = 0,
    HDR_IPV4 = 1,
    HDR_TCP  = 2,
    HDR_SSH2 = 3,
    HDR_COUNT = 4
};

#define REPORT_CAP 8192

/* =========================================================================
 * Freestanding String, Number, Hex & IPv4 Formatting Helpers (Zero libc)
 * ========================================================================= */
static const char VN_HEX_HI[16] = {
    '0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'
};

static int buf_ch(char *dst, int pos, int cap, char c) {
    if (pos < cap - 1) {
        dst[pos++] = c;
        dst[pos] = 0;
    }
    return pos;
}

static int buf_str(char *dst, int pos, int cap, const char *s) {
    while (s && *s && pos < cap - 1) {
        dst[pos++] = *s++;
    }
    if (cap > 0) dst[pos] = 0;
    return pos;
}

static int buf_u64(char *dst, int pos, int cap, vu_u64 v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    } while (v && n < 24);
    while (n > 0) pos = buf_ch(dst, pos, cap, tmp[--n]);
    return pos;
}

static int buf_u64_commas(char *dst, int pos, int cap, vu_u64 v) {
    char raw[24];
    int n = 0;
    do {
        raw[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    } while (v && n < 24);
    for (int i = n - 1; i >= 0; --i) {
        pos = buf_ch(dst, pos, cap, raw[i]);
        if (i > 0 && (i % 3) == 0) pos = buf_ch(dst, pos, cap, ',');
    }
    return pos;
}

static int buf_hex8(char *dst, int pos, int cap, vu_u8 v) {
    pos = buf_ch(dst, pos, cap, VN_HEX_HI[(v >> 4) & 15u]);
    pos = buf_ch(dst, pos, cap, VN_HEX_HI[v & 15u]);
    return pos;
}

static int buf_hex16(char *dst, int pos, int cap, vu_u16 v) {
    pos = buf_hex8(dst, pos, cap, (vu_u8)(v >> 8));
    pos = buf_hex8(dst, pos, cap, (vu_u8)(v & 0xffu));
    return pos;
}

static int buf_hex32(char *dst, int pos, int cap, vu_u32 v) {
    pos = buf_hex16(dst, pos, cap, (vu_u16)(v >> 16));
    pos = buf_hex16(dst, pos, cap, (vu_u16)(v & 0xffffu));
    return pos;
}

static int buf_ipv4(char *dst, int pos, int cap, vu_u32 ip) {
    pos = buf_u64(dst, pos, cap, (ip >> 24) & 0xffu);
    pos = buf_ch(dst, pos, cap, '.');
    pos = buf_u64(dst, pos, cap, (ip >> 16) & 0xffu);
    pos = buf_ch(dst, pos, cap, '.');
    pos = buf_u64(dst, pos, cap, (ip >> 8) & 0xffu);
    pos = buf_ch(dst, pos, cap, '.');
    pos = buf_u64(dst, pos, cap, ip & 0xffu);
    return pos;
}

static int buf_mac(char *dst, int pos, int cap, const vu_u8 mac[6]) {
    for (int i = 0; i < 6; ++i) {
        if (i > 0) pos = buf_ch(dst, pos, cap, ':');
        pos = buf_hex8(dst, pos, cap, mac[i]);
    }
    return pos;
}

static int buf_bits(char *dst, int pos, int cap, vu_u32 val, int nbits) {
    if (nbits > 32) nbits = 32;
    for (int i = nbits - 1; i >= 0; --i) {
        pos = buf_ch(dst, pos, cap, ((val >> i) & 1u) ? '1' : '0');
        if (i > 0 && (i & 3) == 0 && nbits > 8) pos = buf_ch(dst, pos, cap, ' ');
    }
    return pos;
}

static vu_u16 rd_be16(const vu_u8 *p) {
    return (vu_u16)(((vu_u16)p[0] << 8) | (vu_u16)p[1]);
}

static vu_u32 rd_be32(const vu_u8 *p) {
    return ((vu_u32)p[0] << 24) | ((vu_u32)p[1] << 16) |
           ((vu_u32)p[2] << 8)  | (vu_u32)p[3];
}

static void wr_be16(vu_u8 *p, vu_u16 v) {
    p[0] = (vu_u8)(v >> 8);
    p[1] = (vu_u8)(v & 0xffu);
}

static void wr_be32(vu_u8 *p, vu_u32 v) {
    p[0] = (vu_u8)(v >> 24);
    p[1] = (vu_u8)((v >> 16) & 0xffu);
    p[2] = (vu_u8)((v >> 8) & 0xffu);
    p[3] = (vu_u8)(v & 0xffu);
}

static void wr_le32(vu_u8 *p, vu_u32 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
    p[2] = (vu_u8)((v >> 16) & 0xffu);
    p[3] = (vu_u8)(v >> 24);
}

static vu_u32 rd_le32(const vu_u8 *p) {
    return (vu_u32)p[0] | ((vu_u32)p[1] << 8) |
           ((vu_u32)p[2] << 16) | ((vu_u32)p[3] << 24);
}

/* =========================================================================
 * Extra Drawing Primitives (Dashed Lines, Wrapped Text, Padlock, Badges)
 * ========================================================================= */
static void vn_hline_dashed(int x0, int x1, int y, int dash, int gap, unsigned rgb) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    int period = dash + gap;
    if (period <= 0) period = 1;
    for (int x = x0; x <= x1; ++x) {
        if (((x - x0) % period) < dash) ag_px(x, y, rgb);
    }
}

static void vn_vline_dashed(int x, int y0, int y1, int dash, int gap, unsigned rgb) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    int period = dash + gap;
    if (period <= 0) period = 1;
    for (int y = y0; y <= y1; ++y) {
        if (((y - y0) % period) < dash) ag_px(x, y, rgb);
    }
}

static void vn_draw_lock(int x, int y, unsigned rgb) {
    /* Crisp 7x8 padlock glyph */
    ag_rect(x + 2, y, 3, 1, rgb);
    ag_px(x + 1, y + 1, rgb);
    ag_px(x + 5, y + 1, rgb);
    ag_px(x + 1, y + 2, rgb);
    ag_px(x + 5, y + 2, rgb);
    ag_rect(x, y + 3, 7, 5, rgb);
    ag_px(x + 3, y + 5, AG_WELL);
    ag_px(x + 3, y + 6, AG_WELL);
}

static void vn_draw_wrapped(int x, int y, int max_w, int max_lines, int line_h,
                            const char *text, unsigned rgb) {
    if (!text || max_w < 12 || max_lines <= 0) return;
    int max_chars = max_w / 6;
    if (max_chars < 1) max_chars = 1;
    int line = 0;
    const char *p = text;
    while (*p && line < max_lines) {
        while (*p == ' ') ++p;
        if (!*p) break;
        int len = 0;
        int last_sp = -1;
        while (p[len] && p[len] != '\n' && len < max_chars) {
            if (p[len] == ' ') last_sp = len;
            ++len;
        }
        int take = len;
        if (p[len] && p[len] != '\n' && p[len] != ' ' && last_sp > 0) {
            take = last_sp;
        }
        for (int i = 0; i < take; ++i) {
            ag_char(x + i * 6, y + line * line_h, p[i], rgb, 1);
        }
        p += take;
        if (*p == '\n') ++p;
        ++line;
    }
}

static void vn_pill(int x, int y, int w, int h, const char *label,
                    unsigned bg, unsigned bd, unsigned fg) {
    ag_panel(x, y, w, h, bg, bd);
    int lw = ag_slen(label) * 6;
    int tx = x + (w - lw) / 2;
    if (tx < x + 2) tx = x + 2;
    ag_text_clip(tx, y + (h - 7) / 2, w - 4, label, fg);
}

/* =========================================================================
 * Core Networking Math Engine: CIDR, RFC 1071 IPv4/TCP, Ethernet CRC-32, SSH-2
 * ========================================================================= */
typedef struct {
    vu_u32 ip;
    int    prefix;
    vu_u32 mask;
    vu_u32 wildcard;
    vu_u32 network;
    vu_u32 broadcast;
    vu_u32 first_host;
    vu_u32 last_host;
    vu_u64 total_addrs;
    vu_u64 usable_hosts;
    char   ip_class;
    const char *class_bits;
    const char *scope_name;
    const char *scope_rfc;
    unsigned    scope_color;
    int    is_rfc3021;
    int    is_host_route;
    int    is_network_id;
    int    is_broadcast_id;
    vu_u32 next_subnet;
    int    has_next_subnet;
} CidrResult;

static void cidr_compute(vu_u32 ip, int prefix, CidrResult *out) {
    vu_memset(out, 0, sizeof(*out));
    prefix = ag_clamp(prefix, 0, 32);
    out->ip = ip;
    out->prefix = prefix;

    /* Guard against C undefined behavior when shifting 32-bit int by 32 */
    out->mask = (prefix == 0) ? 0u : (0xffffffffu << (32 - prefix));
    out->wildcard = ~out->mask;
    out->network = ip & out->mask;
    out->broadcast = out->network | out->wildcard;
    out->total_addrs = 1ULL << (32 - prefix);

    if (prefix == 32) {
        out->is_host_route = 1;
        out->usable_hosts = 1ULL;
        out->first_host = out->network;
        out->last_host = out->network;
    } else if (prefix == 31) {
        /* RFC 3021 Point-to-Point link: both addresses usable */
        out->is_rfc3021 = 1;
        out->usable_hosts = 2ULL;
        out->first_host = out->network;
        out->last_host = out->broadcast;
    } else {
        out->usable_hosts = out->total_addrs - 2ULL;
        out->first_host = out->network + 1u;
        out->last_host = out->broadcast - 1u;
        out->is_network_id = (ip == out->network);
        out->is_broadcast_id = (ip == out->broadcast);
    }

    if (prefix > 0 && out->broadcast != 0xffffffffu) {
        out->next_subnet = out->broadcast + 1u;
        out->has_next_subnet = 1;
    }

    vu_u32 o0 = (ip >> 24) & 0xffu;
    vu_u32 o1 = (ip >> 16) & 0xffu;
    if (o0 < 128u)      { out->ip_class = 'A'; out->class_bits = "0xxxxxxx"; }
    else if (o0 < 192u) { out->ip_class = 'B'; out->class_bits = "10xxxxxx"; }
    else if (o0 < 224u) { out->ip_class = 'C'; out->class_bits = "110xxxxx"; }
    else if (o0 < 240u) { out->ip_class = 'D'; out->class_bits = "1110xxxx"; }
    else                { out->ip_class = 'E'; out->class_bits = "1111xxxx"; }

    if (o0 == 10u) {
        out->scope_name = "RFC 1918 Private";
        out->scope_rfc = "10.0.0.0/8";
        out->scope_color = VN_GREEN;
    } else if (o0 == 172u && o1 >= 16u && o1 <= 31u) {
        out->scope_name = "RFC 1918 Private";
        out->scope_rfc = "172.16.0.0/12";
        out->scope_color = VN_GREEN;
    } else if (o0 == 192u && o1 == 168u) {
        out->scope_name = "RFC 1918 Private";
        out->scope_rfc = "192.168.0.0/16";
        out->scope_color = VN_GREEN;
    } else if (o0 == 127u) {
        out->scope_name = "Loopback Host";
        out->scope_rfc = "RFC 1122 /8";
        out->scope_color = VN_PURP;
    } else if (o0 == 169u && o1 == 254u) {
        out->scope_name = "Link-Local APIPA";
        out->scope_rfc = "RFC 3927 /16";
        out->scope_color = VN_AMBER;
    } else if (o0 == 100u && o1 >= 64u && o1 <= 127u) {
        out->scope_name = "CGNAT Shared";
        out->scope_rfc = "RFC 6598 /10";
        out->scope_color = VN_AMBER;
    } else if (o0 == 0u) {
        out->scope_name = "This Network";
        out->scope_rfc = "RFC 1122 /8";
        out->scope_color = AG_MUTED;
    } else if (o0 >= 224u && o0 <= 239u) {
        out->scope_name = "IPv4 Multicast";
        out->scope_rfc = "RFC 5771 /4";
        out->scope_color = VN_PURP;
    } else if (ip == 0xffffffffu) {
        out->scope_name = "Limited Broadcast";
        out->scope_rfc = "RFC 919";
        out->scope_color = VN_PINK;
    } else if (o0 >= 240u) {
        out->scope_name = "Reserved Class E";
        out->scope_rfc = "RFC 1112 /4";
        out->scope_color = VN_PINK;
    } else {
        out->scope_name = "Public Unicast";
        out->scope_rfc = "Global Routable";
        out->scope_color = VN_CYAN;
    }
}

/* RFC 1071 16-bit one's complement IPv4 header checksum.
 * If skip_cksum_word != 0, treats bytes [10..11] (word 5) as 0x0000 to compute
 * the checksum value. If skip_cksum_word == 0, includes [10..11] to verify:
 * a valid IPv4 header returns 0x0000 (folded sum == 0xFFFF). */
static vu_u16 rfc1071_ipv4_calc(const vu_u8 hdr[20], int skip_cksum_word,
                                vu_u32 *raw_sum_out, vu_u16 *folded_out) {
    vu_u32 sum = 0u;
    for (int w = 0; w < 10; ++w) {
        if (skip_cksum_word && w == 5) continue;
        sum += (vu_u32)rd_be16(hdr + w * 2);
    }
    if (raw_sum_out) *raw_sum_out = sum;
    while (sum >> 16) {
        sum = (sum & 0xffffu) + (sum >> 16);
    }
    if (folded_out) *folded_out = (vu_u16)(sum & 0xffffu);
    return (vu_u16)((~sum) & 0xffffu);
}

/* RFC 9293 / 1071 TCP Checksum over IPv4 Pseudo-Header + TCP header + payload */
static vu_u16 rfc1071_tcp_calc(const vu_u8 src_ip[4], const vu_u8 dst_ip[4],
                               const vu_u8 *tcp, int tcp_len, int skip_cksum_word) {
    vu_u32 sum = 0u;
    /* Pseudo-header: SrcIP (4B) + DstIP (4B) + 0x0006 (TCP) + TCP length (2B) */
    sum += (vu_u32)rd_be16(src_ip);
    sum += (vu_u32)rd_be16(src_ip + 2);
    sum += (vu_u32)rd_be16(dst_ip);
    sum += (vu_u32)rd_be16(dst_ip + 2);
    sum += 6u; /* IPPROTO_TCP */
    sum += (vu_u32)(tcp_len & 0xffff);

    for (int off = 0; off < tcp_len; off += 2) {
        if (skip_cksum_word && off == 16) continue;
        vu_u16 word = (vu_u16)((vu_u16)tcp[off] << 8);
        if (off + 1 < tcp_len) word |= (vu_u16)tcp[off + 1];
        sum += (vu_u32)word;
    }
    while (sum >> 16) {
        sum = (sum & 0xffffu) + (sum >> 16);
    }
    return (vu_u16)((~sum) & 0xffffu);
}

typedef struct {
    vu_u8  msg_type;
    vu_u32 payload_len;
    vu_u32 pad_len;
    vu_u32 packet_len;
    vu_u32 enc_bytes;
    vu_u32 mac_bytes;
    vu_u32 total_wire;
    int    encrypted;
} Ssh2FrameInfo;

static void ssh2_calc_framing(vu_u8 msg_type, vu_u32 payload_len, int encrypted,
                              Ssh2FrameInfo *out) {
    /* RFC 4253 Sec 6: total (4 + 1 + payload + pad) multiple of cipher block
     * (16B for aes128-ctr, 8B pre-NEWKEYS) and pad_len >= 4. */
    vu_u32 blk = encrypted ? 16u : 8u;
    vu_u32 rem = (5u + payload_len) % blk;
    vu_u32 pad = (blk - rem) % blk;
    if (pad < 4u) pad += blk;

    out->msg_type = msg_type;
    out->payload_len = payload_len;
    out->pad_len = pad;
    out->packet_len = 1u + payload_len + pad;
    out->enc_bytes = 4u + out->packet_len;
    out->mac_bytes = encrypted ? 32u : 0u; /* hmac-sha2-256 = 32 bytes */
    out->total_wire = out->enc_bytes + out->mac_bytes;
    out->encrypted = encrypted;
}

/* =========================================================================
 * Lab 1 Presets
 * ========================================================================= */
typedef struct {
    const char *label;
    vu_u8 o0, o1, o2, o3;
    int prefix;
} CidrPreset;

static const CidrPreset CIDR_PRESETS[5] = {
    { "10.0.2.15/24",    10,   0,  2, 15, 24 },
    { "192.168.1.42/24", 192, 168, 1, 42, 24 },
    { "172.16.0.1/16",   172,  16, 0,  1, 16 },
    { "10.10.5.99/27",    10,  10, 5, 99, 27 },
    { "127.0.0.1/8",     127,   0, 0,  1,  8 }
};

/* =========================================================================
 * Lab 2: Animated Protocol Sequence Data (TCP, SSH-2, TLS 1.2, DHCP)
 * ========================================================================= */
#define PROTO_MAX_STEPS 8
#define PROTO_MAX_FIELDS 6

typedef struct {
    const char *k;
    const char *v;
} ProtoKV;

typedef struct {
    int dir;          /* 0 = C->S, 1 = S->C */
    int encrypted;    /* 1 = show lock badge */
    int broadcast;    /* 1 = dashed amber broadcast arrow */
    vu_u8 flag_mask;  /* 6-bit mask for protocol flag pills */
    vu_u16 wire_len;
    const char *short_lbl;  /* shown above arrow (<= 36 chars) */
    const char *name;       /* shown in inspector header */
    const char *transport;  /* e.g. "TCP 49152->80" */
    const char *cli_state;
    const char *srv_state;
    ProtoKV fields[PROTO_MAX_FIELDS];
    vu_u8 hex_bytes[16];
    int   hex_len;
    const char *rfc_note;
} ProtoStep;

typedef struct {
    const char *tab_label;
    const char *title;
    const char *rfc_tag;
    const char *cli_name;
    const char *cli_addr;
    const char *srv_name;
    const char *srv_addr;
    unsigned accent;
    const char *flag_names[6];
    int step_count;
    ProtoStep steps[PROTO_MAX_STEPS];
} ProtoScenario;

static const ProtoScenario PROTO_SCENARIOS[PROTO_COUNT] = {
    /* 0: TCP 3-Way Handshake, HTTP Data & FIN Teardown */
    {
        "TCP 3-Way", "TCP 3-Way Handshake & FIN Teardown", "RFC 9293",
        "VIBEOS CLIENT", "10.0.2.15:49152",
        "VIBEOS SERVER", "10.0.2.2:80",
        VN_CYAN,
        { "SYN", "ACK", "PSH", "FIN", "RST", "URG" },
        8,
        {
            {
                0, 0, 0, 0x01u, 60u,
                "SYN  Seq=1000 Win=32768 MSS=1460",
                "TCP SYN (Active Open)", "TCP 49152 -> 80",
                "SYN_SENT", "LISTEN",
                {
                    { "Flags", "0x02 (SYN)" },
                    { "Seq Num", "1000 (ISN random)" },
                    { "Ack Num", "0 (not valid)" },
                    { "Window", "32768 bytes" },
                    { "Options", "MSS=1460, SACKOK" },
                    { "Hdr Len", "24 B (DataOff=6)" }
                },
                { 0xc0,0x00,0x00,0x50,0x00,0x00,0x03,0xe8, 0x00,0x00,0x00,0x00,0x60,0x02,0x80,0x00 },
                16,
                "Client picks random ISN=1000 and sends SYN to port 80. Consumes 1 sequence number."
            },
            {
                1, 0, 0, 0x03u, 60u,
                "SYN+ACK  Seq=5000 Ack=1001 MSS=1460",
                "TCP SYN+ACK (Handshake 2/3)", "TCP 80 -> 49152",
                "SYN_SENT", "SYN_RCVD",
                {
                    { "Flags", "0x12 (SYN | ACK)" },
                    { "Seq Num", "5000 (Server ISN)" },
                    { "Ack Num", "1001 (Cli ISN + 1)" },
                    { "Window", "32768 bytes" },
                    { "Options", "MSS=1460, WScale=2" },
                    { "RTT Est", "Start SRTT timer" }
                },
                { 0x00,0x50,0xc0,0x00,0x00,0x00,0x13,0x88, 0x00,0x00,0x03,0xe9,0x60,0x12,0x80,0x00 },
                16,
                "Server allocates TCB, acknowledges client SYN (Ack=1001), and advertises its own ISN=5000."
            },
            {
                0, 0, 0, 0x02u, 54u,
                "ACK  Seq=1001 Ack=5001 [ESTABLISHED]",
                "TCP ACK (Handshake 3/3)", "TCP 49152 -> 80",
                "ESTABLISHED", "ESTABLISHED",
                {
                    { "Flags", "0x10 (ACK)" },
                    { "Seq Num", "1001" },
                    { "Ack Num", "5001 (Srv ISN + 1)" },
                    { "Window", "32768 bytes" },
                    { "Payload", "0 bytes" },
                    { "State", "Full-duplex READY" }
                },
                { 0xc0,0x00,0x00,0x50,0x00,0x00,0x03,0xe9, 0x00,0x00,0x13,0x89,0x50,0x10,0x80,0x00 },
                16,
                "3-way handshake completes! Both sides enter ESTABLISHED and can stream bidirectional data."
            },
            {
                0, 0, 0, 0x06u, 102u,
                "PSH+ACK  Seq=1001 Len=48 \"GET /\"",
                "TCP Data Segment (HTTP GET)", "TCP 49152 -> 80",
                "ESTABLISHED", "ESTABLISHED",
                {
                    { "Flags", "0x18 (PSH | ACK)" },
                    { "Seq Num", "1001..1048" },
                    { "Ack Num", "5001" },
                    { "Payload", "48 B HTTP/1.1 GET" },
                    { "NextSeq", "1049 (1001 + 48)" },
                    { "PSH Bit", "Flush to app now" }
                },
                { 0xc0,0x00,0x00,0x50,0x00,0x00,0x03,0xe9, 0x00,0x00,0x13,0x89,0x50,0x18,0x80,0x00 },
                16,
                "Client transmits 48-byte HTTP GET with PSH flag so server delivers bytes immediately."
            },
            {
                1, 0, 0, 0x06u, 182u,
                "PSH+ACK  Seq=5001 Ack=1049 Len=128",
                "TCP Data + Piggyback ACK", "TCP 80 -> 49152",
                "ESTABLISHED", "ESTABLISHED",
                {
                    { "Flags", "0x18 (PSH | ACK)" },
                    { "Seq Num", "5001..5128" },
                    { "Ack Num", "1049 (Confirms 48B)" },
                    { "Payload", "128 B HTTP 200 OK" },
                    { "NextSeq", "5129 (5001 + 128)" },
                    { "FlowCtl", "Adv Win=32768" }
                },
                { 0x00,0x50,0xc0,0x00,0x00,0x00,0x13,0x89, 0x00,0x00,0x04,0x19,0x50,0x18,0x80,0x00 },
                16,
                "Server piggybacks Ack=1049 onto its 128-byte HTTP 200 OK response segment."
            },
            {
                0, 0, 0, 0x0au, 54u,
                "FIN+ACK  Seq=1049 Ack=5129 (Close)",
                "TCP FIN+ACK (Active Close)", "TCP 49152 -> 80",
                "FIN_WAIT_1", "CLOSE_WAIT",
                {
                    { "Flags", "0x11 (FIN | ACK)" },
                    { "Seq Num", "1049 (FIN consumes 1)" },
                    { "Ack Num", "5129 (Confirms 128B)" },
                    { "HalfCls", "Cli TX stream EOF" },
                    { "NextSeq", "1050" },
                    { "Timer", "FIN retransmit" }
                },
                { 0xc0,0x00,0x00,0x50,0x00,0x00,0x04,0x19, 0x00,0x00,0x14,0x09,0x50,0x11,0x80,0x00 },
                16,
                "Client finishes sending and sends FIN. Like SYN, FIN occupies 1 phantom sequence number."
            },
            {
                1, 0, 0, 0x0au, 54u,
                "FIN+ACK  Seq=5129 Ack=1050",
                "TCP Server FIN+ACK", "TCP 80 -> 49152",
                "TIME_WAIT", "LAST_ACK",
                {
                    { "Flags", "0x11 (FIN | ACK)" },
                    { "Seq Num", "5129 (FIN consumes 1)" },
                    { "Ack Num", "1050 (Acks Cli FIN)" },
                    { "HalfCls", "Srv TX stream EOF" },
                    { "NextSeq", "5130" },
                    { "CliWait", "2*MSL TIME_WAIT" }
                },
                { 0x00,0x50,0xc0,0x00,0x00,0x00,0x14,0x09, 0x00,0x00,0x04,0x1a,0x50,0x11,0x80,0x00 },
                16,
                "Server acknowledges client FIN (Ack=1050) and closes its side with FIN (Seq=5129)."
            },
            {
                0, 0, 0, 0x02u, 54u,
                "ACK  Seq=1050 Ack=5130 [CLOSED]",
                "TCP Final ACK (Teardown Done)", "TCP 49152 -> 80",
                "TIME_WAIT", "CLOSED",
                {
                    { "Flags", "0x10 (ACK)" },
                    { "Seq Num", "1050" },
                    { "Ack Num", "5130 (Acks Srv FIN)" },
                    { "SrvTCB", "Freed -> CLOSED" },
                    { "CliTCB", "2*MSL guards dupes" },
                    { "Status", "Graceful 4-way end" }
                },
                { 0xc0,0x00,0x00,0x50,0x00,0x00,0x04,0x1a, 0x00,0x00,0x14,0x0a,0x50,0x10,0x80,0x00 },
                16,
                "Client ACKs server FIN. Server frees TCB immediately; client lingers in TIME_WAIT."
            }
        }
    },

    /* 1: VibeOS SSH-2 (Curve25519 + ECDSA-P256 + AES-128-CTR + HMAC-SHA2-256) */
    {
        "SSH-2 VibeOS", "VibeOS SSH-2 (X25519 + P-256 + AES-CTR)", "RFC 4253/8731",
        "SSH CLIENT", "OpenSSH :51420",
        "VIBEOS SSHD", "10.0.2.15:22",
        VN_PURP,
        { "TXT", "KEX", "SIG", "ENC", "MAC", "CHN" },
        8,
        {
            {
                1, 0, 0, 0x01u, 20u,
                "BANNER: SSH-2.0-VibeOS_1.0\\r\\n",
                "SSH-2 Protocol Banner Exchange", "TCP 22 -> 51420",
                "BANNER_EXCH", "BANNER_SENT",
                {
                    { "Banner", "SSH-2.0-VibeOS_1.0" },
                    { "RFC", "RFC 4253 Sec 4.2" },
                    { "Format", "Plaintext CR+LF" },
                    { "KEXHash", "V_S hashed into H" },
                    { "Port", "TCP 22 (sshd.c)" },
                    { "MaxConn", "SSHD_MAX_CONNS=2" }
                },
                { 0x53,0x53,0x48,0x2d,0x32,0x2e,0x30,0x2d, 0x56,0x69,0x62,0x65,0x4f,0x53,0x5f,0x31 },
                16,
                "Both peers exchange SSH-2.0 version strings. Exact banners feed into exchange hash H."
            },
            {
                0, 0, 0, 0x02u, 248u,
                "MSG 20 KEXINIT (X25519/P256/AES128)",
                "SSH_MSG_KEXINIT (Algo Negot.)", "TCP 51420 -> 22",
                "KEXINIT_SENT", "KEXINIT_EXCH",
                {
                    { "Msg ID", "20 (KEXINIT)" },
                    { "KEX", "curve25519-sha256" },
                    { "HostKey", "ecdsa-sha2-nistp256" },
                    { "Cipher", "aes128-ctr (RFC4344)" },
                    { "MAC", "hmac-sha2-256" },
                    { "Strict", "kex-strict-s-v00" }
                },
                { 0x00,0x00,0x00,0xf4,0x07,0x14,0xa1,0x4c, 0x99,0x08,0x5e,0x21,0x77,0x3f,0xbc,0x10 },
                16,
                "Client and VibeOS sshd trade 16B random cookies and algorithm lists; first match wins."
            },
            {
                0, 0, 0, 0x02u, 48u,
                "MSG 30 KEX_ECDH_INIT (Q_C 32B)",
                "SSH_MSG_KEX_ECDH_INIT (X25519)", "TCP 51420 -> 22",
                "WAIT_REPLY", "COMPUTE_ECDH",
                {
                    { "Msg ID", "30 (KEX_ECDH_INIT)" },
                    { "Curve", "Curve25519 (RFC8731)" },
                    { "Q_C Len", "32 bytes ephemeral" },
                    { "PktLen", "44 B (Pad=6, 8B aln)" },
                    { "Secret", "K = X25519(d_S, Q_C)" },
                    { "PFS", "Fresh key per conn" }
                },
                { 0x00,0x00,0x00,0x2c,0x06,0x1e,0x00,0x00, 0x00,0x20,0x8f,0x3a,0x19,0xe4,0x5c,0x72 },
                16,
                "Client sends 32-byte Curve25519 ephemeral public key Q_C for forward-secret ECDH."
            },
            {
                1, 0, 0, 0x06u, 272u,
                "MSG 31 KEX_ECDH_REPLY (P256 Sig H)",
                "SSH_MSG_KEX_ECDH_REPLY (Host Sig)", "TCP 22 -> 51420",
                "VERIFY_SIG", "REPLY_SENT",
                {
                    { "Msg ID", "31 (KEX_ECDH_REPLY)" },
                    { "K_S", "NIST P-256 PubKey" },
                    { "Q_S", "32B X25519 Srv Pub" },
                    { "Hash H", "SHA-256(V|I|K_S|Q|K)" },
                    { "Sig(H)", "RFC6979 ECDSA-P256" },
                    { "Session", "SessionID = H" }
                },
                { 0x00,0x00,0x01,0x0c,0x08,0x1f,0x00,0x00, 0x00,0x68,0x00,0x00,0x00,0x13,0x65,0x63 },
                16,
                "VibeOS computes shared K, hashes transcript into H, and signs H with ECDSA-P256 host key."
            },
            {
                0, 1, 0, 0x1au, 16u,
                "MSG 21 NEWKEYS -> AES-128-CTR ON!",
                "SSH_MSG_NEWKEYS (Activate Crypto)", "TCP 51420 -> 22",
                "ENCRYPTED", "ENCRYPTED",
                {
                    { "Msg ID", "21 (NEWKEYS)" },
                    { "KeyDer", "SHA-256(K||H||A..F)" },
                    { "Cipher", "AES-128-CTR (16B)" },
                    { "MAC", "HMAC-SHA2-256 (32B)" },
                    { "SeqRst", "kex-strict resets 0" },
                    { "Status", "All next msgs ENC" }
                },
                { 0x00,0x00,0x00,0x0c,0x0a,0x15,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
                16,
                "Both peers derive 6 directional IV/Key/MAC keys from (K,H) and enable AES-128-CTR."
            },
            {
                0, 1, 0, 0x18u, 112u,
                "MSG 50 USERAUTH_REQ (password) [ENC]",
                "SSH_MSG_USERAUTH_REQUEST", "TCP 51420 -> 22",
                "AUTH_WAIT", "VERIFY_USER",
                {
                    { "Msg ID", "50 (USERAUTH_REQ)" },
                    { "Service", "ssh-connection" },
                    { "Method", "password (RFC 4252)" },
                    { "Cipher", "AES-128-CTR block" },
                    { "MAC Tag", "32 B HMAC-SHA2-256" },
                    { "Limit", "Max 5 auth failures" }
                },
                { 0x7a,0xe1,0x49,0x0c,0xd3,0x82,0x55,0xb9, 0x1e,0x64,0xfa,0x20,0x9b,0x41,0x0d,0xc8 },
                16,
                "Username & password travel inside AES-128-CTR + HMAC-SHA2-256 encrypted binary packet."
            },
            {
                1, 1, 0, 0x38u, 48u,
                "MSG 52 USERAUTH_OK -> OPEN CHAN [ENC]",
                "SSH_MSG_USERAUTH_SUCCESS", "TCP 22 -> 51420",
                "AUTH_OK", "SESSION_RDY",
                {
                    { "Msg ID", "52 (USERAUTH_OK)" },
                    { "Next", "MSG 90 CHANNEL_OPEN" },
                    { "ChanTyp", "session (RFC 4254)" },
                    { "Window", "32768 B local win" },
                    { "MaxPkt", "2048 B chunk cap" },
                    { "AuthLog", "sshd stats.auth_ok++" }
                },
                { 0x3f,0x88,0xc2,0x14,0x90,0x6b,0x27,0xde, 0x45,0xa1,0x7c,0x03,0xe6,0x52,0x19,0x84 },
                16,
                "Auth succeeds! Client opens an RFC 4254 session channel with pty-req and shell/exec."
            },
            {
                1, 1, 0, 0x38u, 128u,
                "MSG 94 CHANNEL_DATA (shell I/O) [ENC]",
                "SSH_MSG_CHANNEL_DATA", "TCP 22 -> 51420",
                "SHELL_ACTIVE", "SHELL_ACTIVE",
                {
                    { "Msg ID", "94 (CHANNEL_DATA)" },
                    { "ChanID", "0 (interactive tty)" },
                    { "Payload", "VibeOS shell output" },
                    { "PadAln", "16B AES-CTR aligned" },
                    { "MAC", "32B HMAC-SHA2-256" },
                    { "Timeout", "Idle 600s linger 5s" }
                },
                { 0x91,0x2b,0x4d,0xe8,0x07,0x63,0xbc,0x5a, 0x2e,0xf0,0x81,0x39,0xd4,0x6a,0x1c,0x77 },
                16,
                "Interactive VibeOS terminal streams encrypted MSG 94 chunks protected by 128-bit CTR + MAC."
            }
        }
    },

    /* 2: HTTPS TLS 1.2 + BearSSL */
    {
        "HTTPS TLS1.2", "HTTPS TLS 1.2 + BearSSL (AEAD)", "RFC 5246/8439",
        "VIBEOS BROWSER", "10.0.2.15:52104",
        "HTTPS SERVER", "93.184.216.34:443",
        VN_GREEN,
        { "HSK", "CRT", "ECD", "CCS", "ENC", "HTTP" },
        8,
        {
            {
                0, 0, 0, 0x01u, 198u,
                "ClientHello (TLS 1.2, RDRAND, SNI)",
                "TLS 1.2 ClientHello (Rec 0x16)", "TCP 52104 -> 443",
                "HELLO_SENT", "WAIT_HELLO",
                {
                    { "Record", "0x16 Handshake v0303" },
                    { "Random", "32B CPU RDRAND seed" },
                    { "Suite 1", "ECDHE_ECDSA_CHACHA20" },
                    { "Suite 2", "ECDHE_RSA_AES128_GCM" },
                    { "Ext SNI", "example.com" },
                    { "Reneg", "BR_OPT_NO_RENEG" }
                },
                { 0x16,0x03,0x03,0x00,0xc1,0x01,0x00,0x00, 0xbd,0x03,0x03,0x94,0x2a,0x71,0xe5,0x3c },
                16,
                "BearSSL seeds DRBG from x86 RDRAND and proposes AEAD-only ECDHE TLS 1.2 cipher suites."
            },
            {
                1, 0, 0, 0x03u, 1340u,
                "ServerHello + Certificate Chain",
                "ServerHello + X.509 Certs", "TCP 443 -> 52104",
                "VERIFY_X509", "CERT_SENT",
                {
                    { "Chosen", "CHACHA20_POLY1305" },
                    { "Random", "32B Server Random" },
                    { "Certs", "Leaf -> Interm -> CA" },
                    { "Engine", "br_x509_minimal" },
                    { "Clock", "CMOS RTC date check" },
                    { "Roots", "anchors.h TrustAnch" }
                },
                { 0x16,0x03,0x03,0x00,0x4a,0x02,0x00,0x00, 0x46,0x03,0x03,0x67,0x1b,0x88,0x42,0xaf },
                16,
                "Server picks ChaCha20-Poly1305 and sends its X.509 chain. VibeOS checks dates via CMOS RTC."
            },
            {
                1, 0, 0, 0x05u, 338u,
                "ServerKeyExchange (ECDHE) + Done",
                "ECDHE Params + ServerHelloDone", "TCP 443 -> 52104",
                "VERIFY_ECDHE", "WAIT_CKE",
                {
                    { "MsgType", "0x0C SrvKeyExchange" },
                    { "Curve", "secp256r1 / X25519" },
                    { "SigAlg", "ECDSA-SHA256" },
                    { "DoneMsg", "0x0E ServerHelloDone" },
                    { "Verify", "Cert key signs ECDHE" },
                    { "PFS", "Ephemeral DH key" }
                },
                { 0x16,0x03,0x03,0x01,0x4b,0x0c,0x00,0x01, 0x47,0x03,0x00,0x1d,0x20,0x4d,0x9e,0x11 },
                16,
                "Server sends ephemeral ECDHE public key signed by its leaf certificate, then ServerHelloDone."
            },
            {
                0, 0, 0, 0x0cu, 126u,
                "ClientKeyExchange + ChangeCipherSpec",
                "ClientKeyExchange + CCS (0x14)", "TCP 52104 -> 443",
                "KEYS_READY", "DERIVE_KEYS",
                {
                    { "MsgType", "0x10 ClientKeyExch" },
                    { "PreMast", "ECDHE shared secret" },
                    { "PRF", "TLS1.2 SHA-256 PRF" },
                    { "Master", "48 B Master Secret" },
                    { "CCS Rec", "0x14 0x03 0x03 0x01" },
                    { "Buf", "BR_SSL_BUFSIZE_BIDI" }
                },
                { 0x16,0x03,0x03,0x00,0x25,0x10,0x00,0x00, 0x21,0x20,0xb3,0x74,0x09,0xe1,0x55,0x2c },
                16,
                "Browser sends client ECDHE pubkey, derives Master Secret via SHA-256 PRF, and sends CCS."
            },
            {
                0, 1, 0, 0x11u, 45u,
                "Finished (Encrypted VerifyData) [ENC]",
                "Client Finished (AEAD Sealed)", "TCP 52104 -> 443",
                "WAIT_SRV_FIN", "VERIFY_FIN",
                {
                    { "Record", "0x16 Encrypted HSK" },
                    { "Verify", "12B PRF(master,hash)" },
                    { "AEAD", "ChaCha20-Poly1305" },
                    { "AuthTag", "16 B Poly1305 MAC" },
                    { "SeqNum", "Implicit 64-bit seq" },
                    { "Tamper", "Any bit flip -> alert" }
                },
                { 0x16,0x03,0x03,0x00,0x28,0x82,0xdf,0x19, 0x4c,0x73,0xa0,0x5b,0xe8,0x11,0x64,0x9a },
                16,
                "First encrypted record! Proves neither peer saw a tampered handshake transcript."
            },
            {
                1, 1, 0, 0x19u, 51u,
                "ChangeCipherSpec + Finished [ENC]",
                "Server CCS + Finished", "TCP 443 -> 52104",
                "TLS_ACTIVE", "TLS_ACTIVE",
                {
                    { "CCS Rec", "0x14 Switch to AEAD" },
                    { "SrvFin", "12B verify_data OK" },
                    { "Cipher", "ChaCha20 + Poly1305" },
                    { "State", "Handshake COMPLETE" },
                    { "RTTs", "2 RTTs (TLS 1.2)" },
                    { "Ready", "HTTP/1.1 Tunnel Open" }
                },
                { 0x14,0x03,0x03,0x00,0x01,0x01,0x16,0x03, 0x03,0x00,0x28,0x44,0x91,0x0e,0xc7,0x2a },
                16,
                "Server enables AEAD encryption and sends Finished. Authenticated HTTPS channel is open."
            },
            {
                0, 1, 0, 0x30u, 96u,
                "AppData 0x17: GET / HTTP/1.1 [ENC]",
                "Encrypted HTTP/1.1 Request", "TCP 52104 -> 443",
                "HTTP_WAIT", "HTTP_PARSE",
                {
                    { "Record", "0x17 AppData v0303" },
                    { "Plain", "GET / HTTP/1.1\\r\\n" },
                    { "Host", "Host: example.com" },
                    { "AEAD", "Ciphertext + 16B tag" },
                    { "AAD", "Seq||0x17||0303||Len" },
                    { "Engine", "VibeOS http.c" }
                },
                { 0x17,0x03,0x03,0x00,0x5b,0xa7,0x31,0xc9, 0x04,0x8e,0x52,0xbb,0x61,0xd0,0x2f,0x73 },
                16,
                "HTTP request headers and cookies travel inside TLS Record 0x17 authenticated with Poly1305."
            },
            {
                1, 1, 0, 0x30u, 540u,
                "AppData 0x17: HTTP/1.1 200 OK [ENC]",
                "Encrypted HTTP/1.1 Response", "TCP 443 -> 52104",
                "PAGE_RENDER", "KEEP_ALIVE",
                {
                    { "Record", "0x17 AppData v0303" },
                    { "Status", "HTTP/1.1 200 OK" },
                    { "Content", "text/html (512 B)" },
                    { "AuthTag", "Poly1305 verified OK" },
                    { "Parser", "VibeOS libweb.inc" },
                    { "Privacy", "E2E Encrypted HTML" }
                },
                { 0x17,0x03,0x03,0x02,0x17,0x5e,0x19,0x83, 0xf2,0x40,0xac,0x11,0x7d,0x98,0x3b,0x06 },
                16,
                "BearSSL decrypts and verifies the Poly1305 MAC tag before feeding HTML to VibeOS browser."
            }
        }
    },

    /* 3: DHCP DORA + ARP Probe + Renewal */
    {
        "DHCP DORA", "DHCP Discover / Offer / Request / Ack", "RFC 2131/5227",
        "VIBEOS NIC", "0.0.0.0:68",
        "QEMU DHCP", "10.0.2.2:67",
        VN_AMBER,
        { "BCST", "UCST", "UDP", "OPT", "ARP", "LEAS" },
        6,
        {
            {
                0, 0, 1, 0x0du, 342u,
                "DHCPDISCOVER  Dst=255.255.255.255",
                "DHCPDISCOVER (Broadcast)", "UDP 68 -> 67",
                "SELECTING", "LISTENING",
                {
                    { "Op/Type", "BOOTREQUEST Opt53=1" },
                    { "XID", "0x56494245 ('VIBE')" },
                    { "Src/Dst", "0.0.0.0 -> 255^4" },
                    { "CHADDR", "52:54:00:12:34:56" },
                    { "Magic", "0x63825363 (RFC2131)" },
                    { "Opt 55", "Mask,Router,DNS req" }
                },
                { 0x01,0x01,0x06,0x00,0x56,0x49,0x42,0x45, 0x00,0x00,0x80,0x00,0x00,0x00,0x00,0x00 },
                16,
                "Unconfigured VibeOS lwIP broadcasts DHCPDISCOVER on UDP 68->67 to locate a DHCP server."
            },
            {
                1, 0, 0, 0x0eu, 342u,
                "DHCPOFFER  YIADDR=10.0.2.15/24",
                "DHCPOFFER (Lease Proposal)", "UDP 67 -> 68",
                "SELECTING", "OFFERED",
                {
                    { "Op/Type", "BOOTREPLY  Opt53=2" },
                    { "XID", "0x56494245 (match)" },
                    { "YIADDR", "10.0.2.15 (offered)" },
                    { "Opt 1", "Mask 255.255.255.0" },
                    { "Opt 3/6", "GW 10.0.2.2 DNS .3" },
                    { "Opt 51", "Lease = 86400 sec" }
                },
                { 0x02,0x01,0x06,0x00,0x56,0x49,0x42,0x45, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
                16,
                "QEMU SLIRP server offers IP 10.0.2.15/24 with gateway 10.0.2.2, DNS 10.0.2.3, 24h lease."
            },
            {
                0, 0, 1, 0x0du, 342u,
                "DHCPREQUEST  Req=10.0.2.15 Srv=.2",
                "DHCPREQUEST (Accept Offer)", "UDP 68 -> 67",
                "REQUESTING", "OFFERED",
                {
                    { "Op/Type", "BOOTREQUEST Opt53=3" },
                    { "Opt 50", "Req IP = 10.0.2.15" },
                    { "Opt 54", "ServerID = 10.0.2.2" },
                    { "Dst IP", "255.255.255.255" },
                    { "WhyBcst", "Declines other srvs" },
                    { "XID", "0x56494245" }
                },
                { 0x01,0x01,0x06,0x00,0x56,0x49,0x42,0x45, 0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00 },
                16,
                "Client broadcasts DHCPREQUEST naming ServerID 10.0.2.2 so any competing servers withdraw."
            },
            {
                1, 0, 0, 0x2eu, 342u,
                "DHCPACK  Bound 10.0.2.15/24 (24h)",
                "DHCPACK (Lease Committed)", "UDP 67 -> 68",
                "BOUND", "COMMITTED",
                {
                    { "Op/Type", "BOOTREPLY  Opt53=5" },
                    { "Assigned", "10.0.2.15 / 24" },
                    { "Gateway", "10.0.2.2 (SLIRP)" },
                    { "DNS Srv", "10.0.2.3" },
                    { "T1 / T2", "43200s / 75600s" },
                    { "Status", "Interface UP!" }
                },
                { 0x02,0x01,0x06,0x00,0x56,0x49,0x42,0x45, 0x00,0x01,0x00,0x00,0x0a,0x00,0x02,0x0f },
                16,
                "Server commits lease with DHCPACK. VibeOS configures IPv4, route table, and T1/T2 timers."
            },
            {
                0, 0, 1, 0x11u, 42u,
                "ARP PROBE: Who has 10.0.2.15?",
                "RFC 5227 Duplicate Addr Probe", "EtherType 0x0806",
                "BOUND", "ARP_CACHE",
                {
                    { "OpCode", "1 (ARP Request)" },
                    { "SPA", "0.0.0.0 (probe)" },
                    { "TPA", "10.0.2.15 (self)" },
                    { "SHA", "52:54:00:12:34:56" },
                    { "DstMAC", "FF:FF:FF:FF:FF:FF" },
                    { "Result", "No reply -> Unique!" }
                },
                { 0x00,0x01,0x08,0x00,0x06,0x04,0x00,0x01, 0x52,0x54,0x00,0x12,0x34,0x56,0x00,0x00 },
                16,
                "Client broadcasts an ARP Probe to verify no duplicate host claims 10.0.2.15 on the LAN."
            },
            {
                0, 0, 0, 0x2eu, 342u,
                "DHCPREQUEST (T1 Renew Unicast)",
                "DHCP Lease Renewal (T1=50%)", "UDP 68 -> 67",
                "RENEWING", "EXTENDED",
                {
                    { "Op/Type", "BOOTREQUEST Opt53=3" },
                    { "CIADDR", "10.0.2.15 (current)" },
                    { "Dst IP", "10.0.2.2 (Unicast!)" },
                    { "Trigger", "T1 = 43200s elapsed" },
                    { "Fallback", "T2=87.5% Rebind" },
                    { "Result", "Lease reset -> 86400s" }
                },
                { 0x01,0x01,0x06,0x00,0x56,0x49,0x42,0x46, 0x00,0x00,0x00,0x00,0x0a,0x00,0x02,0x0f },
                16,
                "At 50% lease time (T1), VibeOS unicasts DHCPREQUEST directly to 10.0.2.2 to renew."
            }
        }
    }
};

/* =========================================================================
 * Lab 3: RFC 32-Bit Header Layout Descriptors
 * ========================================================================= */
typedef struct {
    int row;        /* 0..4 */
    int bit_start;  /* 0..31 */
    int bit_len;    /* 1..32 */
    int byte_off;   /* starting byte offset in header buffer */
    int byte_len;   /* bytes spanned (for hex highlight) */
    const char *short_name;
    const char *full_name;
    unsigned color;
    const char *rfc_desc;
} HdrField;

static const HdrField ETH_FIELDS[] = {
    { 0, 0, 32, 0, 4, "Destination MAC [0..3]", "Destination MAC (High 32b)", VN_AMBER,
      "IEEE 802.3 48-bit destination hardware MAC address (bytes 0..3). FF:FF:FF:FF:FF:FF is L2 broadcast." },
    { 1, 0, 16, 4, 2, "Dst MAC [4..5]", "Destination MAC (Low 16b)", VN_AMBER,
      "Lower 16 bits of the 48-bit destination MAC address (bytes 4..5). In QEMU SLIRP, gateway is 52:55:0A:00:02:02." },
    { 1, 16, 16, 6, 2, "Src MAC [0..1]", "Source MAC (OUI High 16b)", VN_CYAN,
      "First 2 bytes of the 48-bit sender MAC address (OUI vendor prefix). 52:54:00 is the QEMU virtual NIC OUI." },
    { 2, 0, 32, 8, 4, "Source MAC [2..5]", "Source MAC (Low 32b)", VN_CYAN,
      "Remaining 4 bytes of the sender NIC MAC address (bytes 8..11). Uniquely identifies the VibeOS Ethernet NIC." },
    { 3, 0, 16, 12, 2, "EtherType", "EtherType (RFC 894)", VN_PURP,
      "16-bit protocol ID >= 0x0600: 0x0800 = IPv4, 0x0806 = ARP, 0x8100 = 802.1Q VLAN, 0x86DD = IPv6." },
    { 3, 16, 16, 14, 2, "Payload [0..1] ...", "L3 Payload Start (46..1500 B)", VN_BLUE,
      "Encapsulated Layer-3 packet (IPv4/ARP). Ethernet requires at least 46 payload bytes (64 B wire min incl. FCS)." },
    { 4, 0, 32, 60, 4, "FCS / IEEE 802.3 CRC-32 (4 Bytes)", "Frame Check Sequence (CRC-32)", VN_GREEN,
      "32-bit IEEE 802.3 CRC-32 trailer computed over DstMAC..Payload (little-endian on wire). Detects bit errors on wire." }
};
#define ETH_FIELD_COUNT ((int)(sizeof(ETH_FIELDS) / sizeof(ETH_FIELDS[0])))

static const HdrField IPV4_FIELDS[] = {
    { 0, 0, 4, 0, 1, "Ver", "Version (4 bits)", VN_CYAN,
      "IP protocol version. Always 4 (0100b) for IPv4 (RFC 791). IPv6 uses 6." },
    { 0, 4, 4, 0, 1, "IHL", "Internet Header Length (4b)", VN_CYAN,
      "Header length in 32-bit words. Minimum is 5 (5 x 4 = 20 bytes, no options); max 15 (60 bytes)." },
    { 0, 8, 6, 1, 1, "DSCP", "DiffServ Code Point (6b)", VN_PURP,
      "Differentiated Services (RFC 2474) QoS class for traffic priority (e.g. 0=Best Effort, 46=EF Voice)." },
    { 0, 14, 2, 1, 1, "EC", "ECN (Explicit Congest. Notif.)", VN_PURP,
      "RFC 3168 congestion signaling (00=Not-ECT, 10=ECT0, 01=ECT1, 11=CE Congestion Experienced)." },
    { 0, 16, 16, 2, 2, "Total Length", "Total Datagram Length (16b)", VN_BLUE,
      "Total IPv4 packet length in bytes (header + payload), from 20 up to 65,535 bytes." },
    { 1, 0, 16, 4, 2, "Identification", "Fragment Identification (16b)", VN_AMBER,
      "Unique datagram ID shared by all fragments of an original IP packet during reassembly." },
    { 1, 16, 3, 6, 1, "Flg", "IPv4 Flags (R | DF | MF)", VN_PINK,
      "3 control bits: Bit 0 Reserved (0), Bit 1 DF (Don't Fragment), Bit 2 MF (More Fragments)." },
    { 1, 19, 13, 6, 2, "Fragment Offset", "Fragment Offset (13 bits)", VN_AMBER,
      "Offset of this fragment relative to original payload in 8-byte (64-bit) units. 0 for unfragmented." },
    { 2, 0, 8, 8, 1, "TTL", "Time To Live (8 bits)", VN_GREEN,
      "Max router hops remaining. Each router decrements TTL by 1 and updates Header Checksum; 0 triggers ICMP Time Exceeded." },
    { 2, 8, 8, 9, 1, "Protocol", "Upper-Layer Protocol (8b)", VN_TEAL,
      "Identifies encapsulated L4 protocol (IANA): 1=ICMP, 6=TCP, 17=UDP, 47=GRE, 50=ESP." },
    { 2, 16, 16, 10, 2, "Header Checksum", "Header Checksum (RFC 1071)", VN_GREEN,
      "16-bit one's complement of the one's complement sum of all 16-bit words in the 20B IPv4 header. Recomputed per hop!" },
    { 3, 0, 32, 12, 4, "Source IPv4 Address (32 bits)", "Source IPv4 Address", VN_CYAN,
      "32-bit network-byte-order IPv4 address of the packet sender (e.g. 192.168.0.1 or VibeOS 10.0.2.15)." },
    { 4, 0, 32, 16, 4, "Destination IPv4 Address (32 bits)", "Destination IPv4 Address", VN_BLUE,
      "32-bit network-byte-order IPv4 address of the intended recipient (e.g. 192.168.0.199 or QEMU 10.0.2.2)." }
};
#define IPV4_FIELD_COUNT ((int)(sizeof(IPV4_FIELDS) / sizeof(IPV4_FIELDS[0])))

static const HdrField TCP_FIELDS[] = {
    { 0, 0, 16, 0, 2, "Source Port", "TCP Source Port (16 bits)", VN_CYAN,
      "Sender port (0..65535). Ephemeral client ports typically use 49152..65535 (IANA dynamic range)." },
    { 0, 16, 16, 2, 2, "Destination Port", "TCP Destination Port (16b)", VN_BLUE,
      "Target service port: 22=SSH-2 (VibeOS sshd), 80=HTTP, 443=HTTPS/TLS." },
    { 1, 0, 32, 4, 4, "Sequence Number (32 bits)", "TCP Sequence Number", VN_AMBER,
      "Byte-stream sequence number of the first payload byte in this segment (or Initial Seq Num if SYN=1)." },
    { 2, 0, 32, 8, 4, "Acknowledgment Number (32 bits)", "TCP Acknowledgment Number", VN_GREEN,
      "Valid when ACK=1: next sequence number the sender expects to receive (cumulative acknowledgment)." },
    { 3, 0, 4, 12, 1, "Off", "Data Offset / Header Len (4b)", VN_PURP,
      "TCP header size in 32-bit words. 5 = 20 bytes (minimum); up to 15 = 60 bytes with TCP options." },
    { 3, 4, 4, 12, 1, "Rsv", "Reserved (4 bits)", AG_MUTED,
      "Reserved bits for future TCP extensions (RFC 9293). Must be transmitted as 0000b." },
    { 3, 8, 8, 13, 1, "Flags", "TCP Control Flags (8 bits)", VN_PINK,
      "CWR|ECE|URG|ACK|PSH|RST|SYN|FIN. Controls handshake (SYN/ACK), delivery (PSH), and teardown (FIN/RST)." },
    { 3, 16, 16, 14, 2, "Window Size", "Receive Window Size (16b)", VN_TEAL,
      "Flow-control advertised receive buffer capacity in bytes (scaled by Window Scale option if negotiated)." },
    { 4, 0, 16, 16, 2, "TCP Checksum", "TCP Checksum (Pseudo-Hdr)", VN_GREEN,
      "RFC 1071 checksum covering IPv4 Pseudo-Header (SrcIP, DstIP, Proto=6, TCPLen) + TCP Header + Payload." },
    { 4, 16, 16, 18, 2, "Urgent Pointer", "Urgent Pointer (16 bits)", AG_MUTED,
      "Offset from Sequence Number pointing to end of urgent data when URG flag is set; otherwise 0." }
};
#define TCP_FIELD_COUNT ((int)(sizeof(TCP_FIELDS) / sizeof(TCP_FIELDS[0])))

static const HdrField SSH2_FIELDS[] = {
    { 0, 0, 32, 0, 4, "Packet Length (uint32 BE)", "SSH-2 Packet Length (32b)", VN_CYAN,
      "Length in bytes of (PadLen + Payload + Padding), excluding this 4B field and trailing 32B MAC. Encrypted under AES-CTR!" },
    { 1, 0, 8, 4, 1, "PadLen", "Padding Length (8 bits)", VN_AMBER,
      "Number of random padding bytes (4..255) ensuring (4 + PacketLen) is a multiple of 16B AES-128-CTR cipher block." },
    { 1, 8, 8, 5, 1, "MsgID", "SSH Message Type (8 bits)", VN_PINK,
      "RFC 4253/4254 opcode: 20=KEXINIT, 21=NEWKEYS, 30=ECDH_INIT, 31=ECDH_REPLY, 50=USERAUTH, 94=CHANNEL_DATA." },
    { 1, 16, 16, 6, 2, "Payload [1..2]", "SSH Payload Start (Header)", VN_PURP,
      "Beginning of structured RFC 4251 payload (big-endian uint32 lengths, strings, mpints, or channel ID)." },
    { 2, 0, 32, 8, 4, "Payload Data (N - PadLen - 1 Bytes)", "SSH Encrypted Payload Body", VN_PURP,
      "Variable-length SSH message body (e.g. 32B Curve25519 key or shell TTY bytes). Encrypted with AES-128-CTR after NEWKEYS." },
    { 3, 0, 32, 12, 4, "Random Padding (4..255 B, 16B Block)", "Random Cipher Padding", VN_BLUE,
      "4..255 random bytes from VibeOS HMAC-SHA256 DRBG hiding exact payload length and aligning to 16B AES block boundary." },
    { 4, 0, 32, 16, 4, "MAC: HMAC-SHA2-256 (32 Bytes / 256b)", "HMAC-SHA2-256 Auth Tag", VN_GREEN,
      "32-byte MAC = HMAC-SHA2-256(mac_key, uint32(seq_no) || unencrypted_packet). Omitted before NEWKEYS; mandatory after." }
};
#define SSH2_FIELD_COUNT ((int)(sizeof(SSH2_FIELDS) / sizeof(SSH2_FIELDS[0])))

/* =========================================================================
 * Application State
 * ========================================================================= */
typedef struct {
    int active_tab;
    int dirty;

    /* Lab 1: IPv4 CIDR Calculator */
    vu_u8 oct[4];
    int   cidr;
    int   sel_oct; /* 0..3 */
    CidrResult cidr_res;
    vu_u32 rng_state;

    /* Lab 2: Animated Protocol Sequence Lab */
    int proto_idx;
    int proto_step;
    int proto_playing;
    int proto_fast;          /* 0 = 1x (1800ms), 1 = 2x (900ms) */
    unsigned long proto_step_start_ms;
    int proto_anim_pct;      /* 0..100 */

    /* Lab 3: Header Bit-Layout Inspector */
    int hdr_layer;           /* HDR_ETH..HDR_SSH2 */
    int hdr_field[HDR_COUNT];
    int ipv4_preset;         /* 0 = RFC 1071 (0xB861), 1 = QEMU SSH */
    int eth_type_preset;     /* 0 = IPv4 0x0800, 1 = ARP 0x0806, 2 = VLAN 0x8100 */
    int ssh2_msg_preset;     /* 0 = KEXINIT(20), 1 = ECDH_INIT(30), 2 = CHANNEL_DATA(94) */

    vu_u8 eth_frame[64];     /* 14B Eth II + 46B payload + 4B CRC-32 FCS */
    vu_u8 ipv4_hdr[20];      /* 20B live IPv4 header */
    vu_u8 tcp_hdr[20];       /* 20B live TCP header */
    vu_u8 tcp_src_ip[4];
    vu_u8 tcp_dst_ip[4];
    vu_u8 ssh2_hdr[20];      /* 20B visual sample bytes for SSH-2 hex panel */
    Ssh2FrameInfo ssh2_info;

    /* Toast status bar */
    char toast[96];
    unsigned toast_color;
    unsigned long toast_until_ms;
} VibeNetState;

static VibeNetState vn;
static char *vn_report_buf = (char *)0;

static void vn_toast(const char *msg, unsigned color, unsigned long now_ms) {
    ag_scpy(vn.toast, msg, (int)sizeof(vn.toast));
    vn.toast_color = color;
    vn.toast_until_ms = now_ms + 3200ul;
}

static int vn_alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!vn_report_buf) {
        vn_report_buf = (char *)vibe_alloc(REPORT_CAP);
        if (!vn_report_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

/* =========================================================================
 * State Helpers & Recalculators
 * ========================================================================= */
static vu_u32 vn_current_ip(void) {
    return ((vu_u32)vn.oct[0] << 24) | ((vu_u32)vn.oct[1] << 16) |
           ((vu_u32)vn.oct[2] << 8)  | (vu_u32)vn.oct[3];
}

static void vn_set_ip(vu_u32 ip) {
    vn.oct[0] = (vu_u8)((ip >> 24) & 0xffu);
    vn.oct[1] = (vu_u8)((ip >> 16) & 0xffu);
    vn.oct[2] = (vu_u8)((ip >> 8)  & 0xffu);
    vn.oct[3] = (vu_u8)(ip & 0xffu);
    cidr_compute(ip, vn.cidr, &vn.cidr_res);
}

static void vn_recompute_cidr(void) {
    vn.cidr = ag_clamp(vn.cidr, 0, 32);
    cidr_compute(vn_current_ip(), vn.cidr, &vn.cidr_res);
}

static void vn_load_cidr_preset(int idx) {
    if (idx < 0 || idx >= 5) idx = 0;
    vn.oct[0] = CIDR_PRESETS[idx].o0;
    vn.oct[1] = CIDR_PRESETS[idx].o1;
    vn.oct[2] = CIDR_PRESETS[idx].o2;
    vn.oct[3] = CIDR_PRESETS[idx].o3;
    vn.cidr = CIDR_PRESETS[idx].prefix;
    vn_recompute_cidr();
}

static void vn_recalc_eth_fcs(void) {
    vu_u32 crc = vu_crc32_update(0u, vn.eth_frame, 60u);
    wr_le32(vn.eth_frame + 60, crc);
}

static void vn_load_eth_preset(int etype_idx) {
    vn.eth_type_preset = etype_idx % 3;
    /* Dst MAC: QEMU SLIRP gateway 52:55:0A:00:02:02, Src MAC: VibeOS 52:54:00:12:34:56 */
    static const vu_u8 dst_mac[6] = { 0x52, 0x55, 0x0a, 0x00, 0x02, 0x02 };
    static const vu_u8 src_mac[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
    vu_memset(vn.eth_frame, 0, sizeof(vn.eth_frame));
    vu_memcpy(vn.eth_frame, dst_mac, 6);
    vu_memcpy(vn.eth_frame + 6, src_mac, 6);
    if (vn.eth_type_preset == 0) {
        wr_be16(vn.eth_frame + 12, 0x0800u); /* IPv4 */
        vn.eth_frame[14] = 0x45u; vn.eth_frame[15] = 0x00u;
        vn.eth_frame[16] = 0x00u; vn.eth_frame[17] = 0x2eu;
    } else if (vn.eth_type_preset == 1) {
        vu_memset(vn.eth_frame, 0xff, 6); /* Broadcast MAC for ARP */
        wr_be16(vn.eth_frame + 12, 0x0806u); /* ARP */
        vn.eth_frame[14] = 0x00u; vn.eth_frame[15] = 0x01u;
        vn.eth_frame[16] = 0x08u; vn.eth_frame[17] = 0x00u;
    } else {
        wr_be16(vn.eth_frame + 12, 0x8100u); /* 802.1Q VLAN */
        vn.eth_frame[14] = 0x00u; vn.eth_frame[15] = 0x64u; /* VLAN ID 100 */
        vn.eth_frame[16] = 0x08u; vn.eth_frame[17] = 0x00u;
    }
    vn_recalc_eth_fcs();
}

static void vn_recalc_ipv4_cksum(void) {
    vu_u16 cksum = rfc1071_ipv4_calc(vn.ipv4_hdr, 1, (vu_u32 *)0, (vu_u16 *)0);
    wr_be16(vn.ipv4_hdr + 10, cksum);
}

static void vn_load_ipv4_preset(int preset_idx) {
    vn.ipv4_preset = preset_idx & 1;
    if (vn.ipv4_preset == 0) {
        /* Classic RFC 1071 textbook IPv4 header: exact checksum 0xB861 */
        static const vu_u8 rfc_vec[20] = {
            0x45, 0x00, 0x00, 0x73,
            0x00, 0x00, 0x40, 0x00,
            0x40, 0x11, 0xb8, 0x61,
            0xc0, 0xa8, 0x00, 0x01,
            0xc0, 0xa8, 0x00, 0xc7
        };
        vu_memcpy(vn.ipv4_hdr, rfc_vec, 20);
    } else {
        /* Live VibeOS QEMU SSH-2 TCP packet header: 10.0.2.15 -> 10.0.2.2 */
        static const vu_u8 qemu_vec[20] = {
            0x45, 0x00, 0x00, 0x3c,
            0x1a, 0x2b, 0x40, 0x00,
            0x40, 0x06, 0x00, 0x00,
            0x0a, 0x00, 0x02, 0x0f,
            0x0a, 0x00, 0x02, 0x02
        };
        vu_memcpy(vn.ipv4_hdr, qemu_vec, 20);
        vn_recalc_ipv4_cksum();
    }
}

static void vn_recalc_tcp_cksum(void) {
    vu_u16 ck = rfc1071_tcp_calc(vn.tcp_src_ip, vn.tcp_dst_ip, vn.tcp_hdr, 20, 1);
    wr_be16(vn.tcp_hdr + 16, ck);
}

static void vn_load_tcp_default(void) {
    /* 10.0.2.15:51420 -> 10.0.2.2:22 (SSH-2 PSH+ACK) */
    vn.tcp_src_ip[0] = 10; vn.tcp_src_ip[1] = 0; vn.tcp_src_ip[2] = 2; vn.tcp_src_ip[3] = 15;
    vn.tcp_dst_ip[0] = 10; vn.tcp_dst_ip[1] = 0; vn.tcp_dst_ip[2] = 2; vn.tcp_dst_ip[3] = 2;
    vu_memset(vn.tcp_hdr, 0, 20);
    wr_be16(vn.tcp_hdr + 0, 51420u);      /* Src Port */
    wr_be16(vn.tcp_hdr + 2, 22u);         /* Dst Port (SSH-2) */
    wr_be32(vn.tcp_hdr + 4, 0x000003e9u); /* Seq = 1001 */
    wr_be32(vn.tcp_hdr + 8, 0x00001389u); /* Ack = 5001 */
    vn.tcp_hdr[12] = 0x50u;               /* DataOffset = 5 (20 B), Rsv = 0 */
    vn.tcp_hdr[13] = 0x18u;               /* PSH | ACK */
    wr_be16(vn.tcp_hdr + 14, 32768u);     /* Window = 32768 */
    wr_be16(vn.tcp_hdr + 18, 0u);         /* Urgent Ptr = 0 */
    vn_recalc_tcp_cksum();
}

static void vn_load_ssh2_preset(int preset_idx) {
    vn.ssh2_msg_preset = preset_idx % 3;
    vu_memset(vn.ssh2_hdr, 0, 20);
    if (vn.ssh2_msg_preset == 0) {
        /* MSG 20 KEXINIT (pre-NEWKEYS, 8B align, no MAC) */
        ssh2_calc_framing(20u, 236u, 0, &vn.ssh2_info);
        wr_be32(vn.ssh2_hdr + 0, vn.ssh2_info.packet_len);
        vn.ssh2_hdr[4] = (vu_u8)vn.ssh2_info.pad_len;
        vn.ssh2_hdr[5] = 20u; /* SSH_MSG_KEXINIT */
        vn.ssh2_hdr[6] = 0xa1u; vn.ssh2_hdr[7] = 0x4cu;
        vn.ssh2_hdr[8] = 0x99u; vn.ssh2_hdr[9] = 0x08u;
        vn.ssh2_hdr[10] = 0x5eu; vn.ssh2_hdr[11] = 0x21u;
        vn.ssh2_hdr[12] = 0x77u; vn.ssh2_hdr[13] = 0x3fu;
        vn.ssh2_hdr[14] = 0xbcu; vn.ssh2_hdr[15] = 0x10u;
    } else if (vn.ssh2_msg_preset == 1) {
        /* MSG 30 KEX_ECDH_INIT (37B payload: 1B id + 4B len + 32B X25519 Q_C) */
        ssh2_calc_framing(30u, 37u, 0, &vn.ssh2_info);
        wr_be32(vn.ssh2_hdr + 0, vn.ssh2_info.packet_len);
        vn.ssh2_hdr[4] = (vu_u8)vn.ssh2_info.pad_len;
        vn.ssh2_hdr[5] = 30u; /* SSH_MSG_KEX_ECDH_INIT */
        vn.ssh2_hdr[6] = 0x00u; vn.ssh2_hdr[7] = 0x00u;
        vn.ssh2_hdr[8] = 0x00u; vn.ssh2_hdr[9] = 0x20u; /* string len = 32 */
        vn.ssh2_hdr[10] = 0x8fu; vn.ssh2_hdr[11] = 0x3au;
        vn.ssh2_hdr[12] = 0x42u; vn.ssh2_hdr[13] = 0x91u;
        vn.ssh2_hdr[14] = 0x55u; vn.ssh2_hdr[15] = 0xe7u;
    } else {
        /* MSG 94 CHANNEL_DATA (post-NEWKEYS, AES-128-CTR 16B align + 32B HMAC-SHA2-256) */
        ssh2_calc_framing(94u, 73u, 1, &vn.ssh2_info);
        wr_be32(vn.ssh2_hdr + 0, vn.ssh2_info.packet_len);
        vn.ssh2_hdr[4] = (vu_u8)vn.ssh2_info.pad_len;
        vn.ssh2_hdr[5] = 94u; /* SSH_MSG_CHANNEL_DATA */
        vn.ssh2_hdr[6] = 0x00u; vn.ssh2_hdr[7] = 0x00u;
        vn.ssh2_hdr[8] = 0x00u; vn.ssh2_hdr[9] = 0x00u; /* Channel 0 */
        vn.ssh2_hdr[10] = 0x00u; vn.ssh2_hdr[11] = 0x40u; /* 64 B data */
        vn.ssh2_hdr[12] = 0x9eu; vn.ssh2_hdr[13] = 0x13u; /* Random pad preview */
        vn.ssh2_hdr[14] = 0x7cu; vn.ssh2_hdr[15] = 0xd5u;
        vn.ssh2_hdr[16] = 0x4bu; vn.ssh2_hdr[17] = 0x2au; /* HMAC-SHA2-256 prefix */
        vn.ssh2_hdr[18] = 0xf8u; vn.ssh2_hdr[19] = 0x1du;
    }
}

/* =========================================================================
 * Versioned File Export (/home/user/vibenet.txt & /home/user/vibenet.bmp)
 * ========================================================================= */
static void make_versioned_path(char *out, int cap, const char *base,
                                const char *ext, int num) {
    int p = 0;
    p = buf_str(out, p, cap, base);
    if (num > 1) {
        p = buf_ch(out, p, cap, '-');
        p = buf_u64(out, p, cap, (vu_u64)num);
    }
    buf_str(out, p, cap, ext);
}

static long save_versioned_file(const char *base, const char *ext,
                                const void *data, unsigned len,
                                char *saved_path, int path_cap) {
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_versioned_path(saved_path, path_cap, base, ext, n);
        rc = vibe_save_file(saved_path, data, len);
        if (rc != -VIBE_EEXIST) break;
    }
    return rc;
}

static int render_frame(int clicked, int mx, int my, unsigned long now_ms);

static void export_report_txt(unsigned long now_ms) {
    if (!vn_report_buf) return;
    char *b = vn_report_buf;
    int cap = REPORT_CAP;
    int p = 0;

    p = buf_str(b, p, cap, "============================================================\n");
    p = buf_str(b, p, cap, "  VibeNet - VibeOS Networking & Protocol Lab Report\n");
    p = buf_str(b, p, cap, "============================================================\n\n");

    /* Section 1: IPv4 CIDR Subnet Calculation */
    const CidrResult *r = &vn.cidr_res;
    p = buf_str(b, p, cap, "[1] IPv4 CIDR SUBNET CALCULATOR\n");
    p = buf_str(b, p, cap, "  Input Address  : ");
    p = buf_ipv4(b, p, cap, r->ip);
    p = buf_ch(b, p, cap, '/');
    p = buf_u64(b, p, cap, (vu_u64)r->prefix);
    p = buf_str(b, p, cap, "  (0x");
    p = buf_hex32(b, p, cap, r->ip);
    p = buf_str(b, p, cap, ")\n  Network Addr   : ");
    p = buf_ipv4(b, p, cap, r->network);
    p = buf_ch(b, p, cap, '/');
    p = buf_u64(b, p, cap, (vu_u64)r->prefix);
    p = buf_str(b, p, cap, "\n  Broadcast Addr : ");
    p = buf_ipv4(b, p, cap, r->broadcast);
    p = buf_str(b, p, cap, "\n  Subnet Mask    : ");
    p = buf_ipv4(b, p, cap, r->mask);
    p = buf_str(b, p, cap, "\n  Wildcard Mask  : ");
    p = buf_ipv4(b, p, cap, r->wildcard);
    p = buf_str(b, p, cap, "\n  First Usable   : ");
    p = buf_ipv4(b, p, cap, r->first_host);
    p = buf_str(b, p, cap, "\n  Last Usable    : ");
    p = buf_ipv4(b, p, cap, r->last_host);
    p = buf_str(b, p, cap, "\n  Total Addrs    : ");
    p = buf_u64_commas(b, p, cap, r->total_addrs);
    p = buf_str(b, p, cap, "\n  Usable Hosts   : ");
    p = buf_u64_commas(b, p, cap, r->usable_hosts);
    p = buf_str(b, p, cap, "\n  IP Class/Scope : Class ");
    p = buf_ch(b, p, cap, r->ip_class);
    p = buf_str(b, p, cap, " | ");
    p = buf_str(b, p, cap, r->scope_name);
    p = buf_str(b, p, cap, " (");
    p = buf_str(b, p, cap, r->scope_rfc);
    p = buf_str(b, p, cap, ")\n  Binary IPv4    : ");
    for (int bit = 0; bit < 32; ++bit) {
        if (bit > 0 && (bit & 7) == 0) p = buf_ch(b, p, cap, '.');
        if (bit == r->prefix) p = buf_ch(b, p, cap, '|');
        p = buf_ch(b, p, cap, ((r->ip >> (31 - bit)) & 1u) ? '1' : '0');
    }
    if (r->prefix == 32) p = buf_ch(b, p, cap, '|');
    p = buf_str(b, p, cap, "\n  Binary Mask    : ");
    for (int bit = 0; bit < 32; ++bit) {
        if (bit > 0 && (bit & 7) == 0) p = buf_ch(b, p, cap, '.');
        p = buf_ch(b, p, cap, ((r->mask >> (31 - bit)) & 1u) ? '1' : '0');
    }
    p = buf_str(b, p, cap, "\n\n");

    /* Section 2: Active Protocol Sequence */
    const ProtoScenario *sc = &PROTO_SCENARIOS[vn.proto_idx];
    p = buf_str(b, p, cap, "[2] PROTOCOL SEQUENCE: ");
    p = buf_str(b, p, cap, sc->title);
    p = buf_str(b, p, cap, " (");
    p = buf_str(b, p, cap, sc->rfc_tag);
    p = buf_str(b, p, cap, ")\n");
    for (int i = 0; i < sc->step_count; ++i) {
        const ProtoStep *st = &sc->steps[i];
        p = buf_str(b, p, cap, "  #");
        p = buf_u64(b, p, cap, (vu_u64)(i + 1));
        p = buf_str(b, p, cap, st->dir == 0 ? " [C->S] " : " [S->C] ");
        p = buf_str(b, p, cap, st->short_lbl);
        p = buf_str(b, p, cap, "  (");
        p = buf_u64(b, p, cap, st->wire_len);
        p = buf_str(b, p, cap, "B)\n");
    }
    p = buf_str(b, p, cap, "\n");

    /* Section 3: IPv4 Header & RFC 1071 Checksum Verification */
    vu_u32 raw_sum = 0u, ver_sum = 0u;
    vu_u16 fold = 0u, ver_fold = 0u;
    vu_u16 expected = rfc1071_ipv4_calc(vn.ipv4_hdr, 1, &raw_sum, &fold);
    vu_u16 stored = rd_be16(vn.ipv4_hdr + 10);
    vu_u16 verify = rfc1071_ipv4_calc(vn.ipv4_hdr, 0, &ver_sum, &ver_fold);

    p = buf_str(b, p, cap, "[3] IPv4 HEADER & RFC 1071 CHECKSUM VERIFICATION\n");
    p = buf_str(b, p, cap, "  Raw 20B Header : ");
    for (int i = 0; i < 20; ++i) {
        if (i > 0) p = buf_ch(b, p, cap, ' ');
        p = buf_hex8(b, p, cap, vn.ipv4_hdr[i]);
    }
    p = buf_str(b, p, cap, "\n  Stored Cksum   : 0x");
    p = buf_hex16(b, p, cap, stored);
    p = buf_str(b, p, cap, "\n  Computed Cksum : 0x");
    p = buf_hex16(b, p, cap, expected);
    p = buf_str(b, p, cap, "\n  Verify Result  : 0x");
    p = buf_hex16(b, p, cap, verify);
    p = buf_str(b, p, cap, verify == 0u ? " (VALID - RFC 1071 PASS)\n" : " (CORRUPT - CHECKSUM MISMATCH)\n");

    /* Ethernet FCS & SSH-2 framing summary */
    vu_u32 eth_stored = rd_le32(vn.eth_frame + 60);
    vu_u32 eth_calc = vu_crc32_update(0u, vn.eth_frame, 60u);
    p = buf_str(b, p, cap, "  Eth II CRC-32  : 0x");
    p = buf_hex32(b, p, cap, eth_calc);
    p = buf_str(b, p, cap, eth_stored == eth_calc ? " (VALID)\n" : " (CORRUPT)\n");
    p = buf_str(b, p, cap, "  SSH-2 Framing  : pkt_len=");
    p = buf_u64(b, p, cap, vn.ssh2_info.packet_len);
    p = buf_str(b, p, cap, " pad=");
    p = buf_u64(b, p, cap, vn.ssh2_info.pad_len);
    p = buf_str(b, p, cap, " mac=");
    p = buf_u64(b, p, cap, vn.ssh2_info.mac_bytes);
    p = buf_str(b, p, cap, " total=");
    p = buf_u64(b, p, cap, vn.ssh2_info.total_wire);
    p = buf_str(b, p, cap, "B\n");

    char path[96];
    long rc = save_versioned_file("/home/user/vibenet", ".txt", b, (unsigned)p,
                                  path, (int)sizeof(path));
    if (rc > 0) {
        char msg[96];
        int mp = 0;
        mp = buf_str(msg, mp, (int)sizeof(msg), "Saved ");
        mp = buf_str(msg, mp, (int)sizeof(msg), path);
        mp = buf_str(msg, mp, (int)sizeof(msg), " (");
        mp = buf_u64(msg, mp, (int)sizeof(msg), (vu_u64)rc);
        buf_str(msg, mp, (int)sizeof(msg), "B)");
        vn_toast(msg, AG_OK, now_ms);
    } else {
        vn_toast("Export report failed (VibeFS)", AG_DANGER, now_ms);
    }
}

static void export_screenshot_bmp(unsigned long now_ms) {
    render_frame(0, -1, -1, now_ms);
    char path[96];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_versioned_path(path, (int)sizeof(path), "/home/user/vibenet", ".bmp", n);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc > 54) {
        char msg[96];
        int mp = 0;
        mp = buf_str(msg, mp, (int)sizeof(msg), "Saved ");
        mp = buf_str(msg, mp, (int)sizeof(msg), path);
        mp = buf_str(msg, mp, (int)sizeof(msg), " (");
        mp = buf_u64(msg, mp, (int)sizeof(msg), (vu_u64)rc);
        buf_str(msg, mp, (int)sizeof(msg), "B)");
        vn_toast(msg, AG_OK, now_ms);
    } else {
        vn_toast("BMP export failed (VibeFS)", AG_DANGER, now_ms);
    }
}

/* =========================================================================
 * LAB 1 RENDERER: IPv4 CIDR Subnet Calculator & 32-Bit Binary Visualizer
 * ========================================================================= */
static void render_lab_cidr(int clicked, int mx, int my, unsigned long now_ms) {
    /* 1. Preset Strip (y=28..46) */
    ag_text(10, 33, "Presets:", AG_MUTED);
    int px = 62;
    const int pw[5] = { 104, 114, 102, 106, 86 };
    for (int i = 0; i < 5; ++i) {
        int active = (vn.oct[0] == CIDR_PRESETS[i].o0 &&
                      vn.oct[1] == CIDR_PRESETS[i].o1 &&
                      vn.oct[2] == CIDR_PRESETS[i].o2 &&
                      vn.oct[3] == CIDR_PRESETS[i].o3 &&
                      vn.cidr   == CIDR_PRESETS[i].prefix);
        if (ag_button(px, 28, pw[i], 18, CIDR_PRESETS[i].label,
                      active, VN_CYAN, clicked, mx, my)) {
            vn_load_cidr_preset(i);
        }
        px += pw[i] + 4;
    }
    if (ag_button(594, 28, 38, 18, "Rnd", 0, VN_PURP, clicked, mx, my)) {
        vn.rng_state = vn.rng_state * 1664525u + 1013904223u + (vu_u32)now_ms;
        vu_u32 r = vn.rng_state;
        int kind = (int)(r & 3u);
        if (kind == 0) { vn.oct[0] = 10; vn.oct[1] = (vu_u8)((r >> 8) & 255u); }
        else if (kind == 1) { vn.oct[0] = 192; vn.oct[1] = 168; }
        else if (kind == 2) { vn.oct[0] = 172; vn.oct[1] = (vu_u8)(16u + ((r >> 8) & 15u)); }
        else { vn.oct[0] = (vu_u8)(11u + ((r >> 4) % 210u)); vn.oct[1] = (vu_u8)((r >> 8) & 255u); }
        vn.oct[2] = (vu_u8)((r >> 16) & 255u);
        vn.oct[3] = (vu_u8)((r >> 24) & 255u);
        vn.cidr = 8 + (int)((r >> 2) % 24u);
        vn_recompute_cidr();
    }

    /* 2. Interactive IPv4 Octets & CIDR Control Strip (y=50..112) */
    ag_panel(8, 50, 624, 62, AG_PANEL, AG_BORDER);

    for (int i = 0; i < 4; ++i) {
        int bx = 16 + i * 88;
        int sel = (vn.sel_oct == i);

        /* -1 button */
        if (ag_button(bx, 56, 16, 16, "-", 0, VN_CYAN, clicked, mx, my)) {
            vn.sel_oct = i;
            vn.oct[i] = (vu_u8)((vn.oct[i] + 255u) & 0xffu);
            vn_recompute_cidr();
        }
        /* Clickable Octet Value Box */
        char obuf[8];
        buf_u64(obuf, 0, (int)sizeof(obuf), vn.oct[i]);
        unsigned obg = sel ? VN_CYAN_DIM : AG_WELL;
        unsigned obd = sel ? VN_CYAN : AG_BORDER2;
        ag_panel(bx + 17, 56, 44, 16, obg, obd);
        if (sel) ag_rect(bx + 18, 57, 42, 1, VN_CYAN);
        int ow = ag_slen(obuf) * 6;
        ag_text(bx + 17 + (44 - ow) / 2, 60, obuf, sel ? 0xffffffu : AG_TEXT);
        if (clicked && ag_hit(mx, my, bx + 17, 56, 44, 16)) {
            vn.sel_oct = i;
        }
        /* +1 button */
        if (ag_button(bx + 62, 56, 16, 16, "+", 0, VN_CYAN, clicked, mx, my)) {
            vn.sel_oct = i;
            vn.oct[i] = (vu_u8)((vn.oct[i] + 1u) & 0xffu);
            vn_recompute_cidr();
        }
        /* -10 / +10 quick nudge row */
        if (ag_button(bx, 74, 38, 13, "-10", 0, AG_ACCENT, clicked, mx, my)) {
            vn.sel_oct = i;
            vn.oct[i] = (vu_u8)((vn.oct[i] + 246u) & 0xffu);
            vn_recompute_cidr();
        }
        if (ag_button(bx + 40, 74, 38, 13, "+10", 0, AG_ACCENT, clicked, mx, my)) {
            vn.sel_oct = i;
            vn.oct[i] = (vu_u8)((vn.oct[i] + 10u) & 0xffu);
            vn_recompute_cidr();
        }
        /* IPv4 dot separator */
        if (i < 3) {
            ag_rect(bx + 81, 67, 3, 3, VN_CYAN);
        }
    }

    /* Slash divider between IPv4 and CIDR */
    ag_text_s(369, 57, "/", VN_AMBER, 2);

    /* Fine slider for currently selected octet */
    char slbl[24];
    int sp = 0;
    sp = buf_str(slbl, sp, (int)sizeof(slbl), "Octet ");
    buf_u64(slbl, sp, (int)sizeof(slbl), (vu_u64)(vn.sel_oct + 1));
    int oct_val = (int)vn.oct[vn.sel_oct];
    if (ag_slider(16, 91, 346, 16, slbl, &oct_val, 0, 255, clicked, mx, my)) {
        vn.oct[vn.sel_oct] = (vu_u8)oct_val;
        vn_recompute_cidr();
    }

    /* Right Half: CIDR Prefix Controls */
    if (ag_button(386, 56, 20, 17, "-", 0, VN_AMBER, clicked, mx, my)) {
        if (vn.cidr > 0) --vn.cidr;
        vn_recompute_cidr();
    }
    char cpill[36];
    int cp = 0;
    cp = buf_ch(cpill, cp, (int)sizeof(cpill), '/');
    cp = buf_u64(cpill, cp, (int)sizeof(cpill), (vu_u64)vn.cidr);
    cp = buf_str(cpill, cp, (int)sizeof(cpill), "  (");
    cp = buf_ipv4(cpill, cp, (int)sizeof(cpill), vn.cidr_res.mask);
    buf_ch(cpill, cp, (int)sizeof(cpill), ')');
    vn_pill(409, 56, 192, 17, cpill, VN_WELL2, VN_AMBER_BDR, VN_AMBER);
    if (ag_button(604, 56, 20, 17, "+", 0, VN_AMBER, clicked, mx, my)) {
        if (vn.cidr < 32) ++vn.cidr;
        vn_recompute_cidr();
    }

    /* Quick CIDR buttons */
    static const int qcidrs[7] = { 8, 16, 24, 26, 27, 30, 32 };
    static const char *qclbls[7] = { "/8", "/16", "/24", "/26", "/27", "/30", "/32" };
    for (int i = 0; i < 7; ++i) {
        if (ag_button(386 + i * 34, 75, 32, 14, qclbls[i],
                      vn.cidr == qcidrs[i], VN_AMBER, clicked, mx, my)) {
            vn.cidr = qcidrs[i];
            vn_recompute_cidr();
        }
    }

    /* CIDR /0..32 Slider */
    int cval = vn.cidr;
    if (ag_slider(386, 92, 238, 15, "CIDR Prefix", &cval, 0, 32, clicked, mx, my)) {
        vn.cidr = cval;
        vn_recompute_cidr();
    }

    /* 3. Computed Subnet Cards (y=116..218) */
    const CidrResult *r = &vn.cidr_res;
    char tmp[64];

    /* Left Card: Addressing & Subnet Boundaries */
    ag_panel(8, 116, 322, 102, AG_PANEL, AG_BORDER);
    ag_rect(9, 117, 320, 14, VN_WELL2);
    ag_text(14, 120, "SUBNET ADDRESSING", VN_CYAN);
    int tp = buf_str(tmp, 0, (int)sizeof(tmp), "HEX 0x");
    buf_hex32(tmp, tp, (int)sizeof(tmp), r->ip);
    ag_text(228, 120, tmp, AG_MUTED);

    /* Row 0: Network Address */
    ag_text(14, 136, "Network Addr  :", AG_MUTED);
    tp = buf_ipv4(tmp, 0, (int)sizeof(tmp), r->network);
    tp = buf_ch(tmp, tp, (int)sizeof(tmp), '/');
    buf_u64(tmp, tp, (int)sizeof(tmp), (vu_u64)r->prefix);
    ag_text(110, 136, tmp, VN_CYAN);
    if (r->is_network_id) vn_pill(260, 133, 62, 12, "IS NET ID", VN_CYAN_DIM, VN_CYAN, VN_CYAN);

    /* Row 1: Broadcast Address */
    ag_text(14, 150, "Broadcast Addr:", AG_MUTED);
    buf_ipv4(tmp, 0, (int)sizeof(tmp), r->broadcast);
    ag_text(110, 150, tmp, VN_AMBER);
    if (r->is_broadcast_id) vn_pill(256, 147, 66, 12, "IS BCAST", VN_AMBER_DIM, VN_AMBER, VN_AMBER);

    /* Row 2: Subnet Mask */
    ag_text(14, 164, "Subnet Mask   :", AG_MUTED);
    buf_ipv4(tmp, 0, (int)sizeof(tmp), r->mask);
    ag_text(110, 164, tmp, VN_BLUE);

    /* Row 3: Wildcard Mask */
    ag_text(14, 178, "Wildcard Mask :", AG_MUTED);
    buf_ipv4(tmp, 0, (int)sizeof(tmp), r->wildcard);
    ag_text(110, 178, tmp, VN_PURP);

    /* Row 4: First Usable Host */
    ag_text(14, 192, "First Usable  :", AG_MUTED);
    buf_ipv4(tmp, 0, (int)sizeof(tmp), r->first_host);
    ag_text(110, 192, tmp, VN_GREEN);
    if (r->is_rfc3021) ag_text(224, 192, "(RFC3021 PtP)", VN_TEAL);
    else if (r->is_host_route) ag_text(224, 192, "(Host Route)", VN_TEAL);

    /* Row 5: Last Usable Host */
    ag_text(14, 206, "Last Usable   :", AG_MUTED);
    buf_ipv4(tmp, 0, (int)sizeof(tmp), r->last_host);
    ag_text(110, 206, tmp, VN_GREEN);

    /* Right Card: Capacity, IP Class & RFC Scope */
    ag_panel(336, 116, 296, 102, AG_PANEL, AG_BORDER);
    ag_rect(337, 117, 294, 14, VN_WELL2);
    ag_text(342, 120, "CAPACITY, CLASS & RFC SCOPE", VN_AMBER);

    /* Row 0: Total Addresses */
    ag_text(342, 136, "Total Addrs :", AG_MUTED);
    buf_u64_commas(tmp, 0, (int)sizeof(tmp), r->total_addrs);
    ag_text(426, 136, tmp, AG_TEXT);

    /* Row 1: Usable Hosts */
    ag_text(342, 150, "Usable Hosts:", AG_MUTED);
    buf_u64_commas(tmp, 0, (int)sizeof(tmp), r->usable_hosts);
    ag_text(426, 150, tmp, VN_GREEN);

    /* Row 2: IP Class */
    ag_text(342, 164, "IPv4 Class  :", AG_MUTED);
    tp = buf_str(tmp, 0, (int)sizeof(tmp), "Class ");
    tp = buf_ch(tmp, tp, (int)sizeof(tmp), r->ip_class);
    tp = buf_str(tmp, tp, (int)sizeof(tmp), "  (");
    tp = buf_str(tmp, tp, (int)sizeof(tmp), r->class_bits);
    buf_ch(tmp, tp, (int)sizeof(tmp), ')');
    ag_text(426, 164, tmp, VN_BLUE);

    /* Row 3: RFC Scope */
    ag_text(342, 178, "IP Scope    :", AG_MUTED);
    ag_text_clip(426, 178, 110, r->scope_name, r->scope_color);
    ag_text_clip(538, 178, 90, r->scope_rfc, AG_MUTED);

    /* Row 4: Host Offset / Role */
    ag_text(342, 192, "Host Role   :", AG_MUTED);
    if (r->is_host_route) {
        ag_text(426, 192, "Single Host Route (/32)", VN_TEAL);
    } else if (r->is_rfc3021) {
        tp = buf_str(tmp, 0, (int)sizeof(tmp), "PtP Peer #");
        buf_u64(tmp, tp, (int)sizeof(tmp), (vu_u64)((r->ip - r->network) + 1u));
        ag_text(426, 192, tmp, VN_TEAL);
    } else if (r->is_network_id) {
        ag_text(426, 192, "Network ID (Non-Host)", VN_CYAN);
    } else if (r->is_broadcast_id) {
        ag_text(426, 192, "Subnet Broadcast Addr", VN_AMBER);
    } else {
        tp = buf_str(tmp, 0, (int)sizeof(tmp), "Usable Host #");
        buf_u64_commas(tmp, tp, (int)sizeof(tmp), (vu_u64)(r->ip - r->network));
        ag_text_clip(426, 192, 200, tmp, VN_GREEN);
    }

    /* Row 5: Next Adjacent Subnet */
    ag_text(342, 206, "Next Subnet :", AG_MUTED);
    if (r->has_next_subnet) {
        tp = buf_ipv4(tmp, 0, (int)sizeof(tmp), r->next_subnet);
        tp = buf_ch(tmp, tp, (int)sizeof(tmp), '/');
        buf_u64(tmp, tp, (int)sizeof(tmp), (vu_u64)r->prefix);
        ag_text(426, 206, tmp, AG_TEXT);
    } else {
        ag_text(426, 206, "(End of IPv4 space)", AG_MUTED);
    }

    /* 4. Color-Coded 32-Bit Binary Network vs Host Bit Visualizer (y=222..338) */
    ag_panel(8, 222, 624, 116, AG_PANEL, AG_BORDER);
    ag_rect(9, 223, 622, 14, VN_WELL2);
    ag_text(14, 226, "32-BIT BINARY BITMASK  (Click bit to flip | Click ruler to set /CIDR)", AG_TEXT);

    /* Legend pills on top-right of binary panel */
    char nleg[20], hleg[20];
    tp = buf_str(nleg, 0, (int)sizeof(nleg), "NET:");
    tp = buf_u64(nleg, tp, (int)sizeof(nleg), (vu_u64)r->prefix);
    buf_ch(nleg, tp, (int)sizeof(nleg), 'b');
    tp = buf_str(hleg, 0, (int)sizeof(hleg), "HOST:");
    tp = buf_u64(hleg, tp, (int)sizeof(hleg), (vu_u64)(32 - r->prefix));
    buf_ch(hleg, tp, (int)sizeof(hleg), 'b');
    vn_pill(496, 224, 62, 12, nleg, VN_CYAN_DIM, VN_CYAN, VN_CYAN);
    vn_pill(562, 224, 64, 12, hleg, VN_AMBER_DIM, VN_AMBER, VN_AMBER);

    /* Octet header labels (y=240) */
    for (int oc = 0; oc < 4; ++oc) {
        int ox = 84 + oc * (8 * 16 + 6);
        char oh[20];
        tp = buf_str(oh, 0, (int)sizeof(oh), "Oct");
        tp = buf_u64(oh, tp, (int)sizeof(oh), (vu_u64)(oc + 1));
        tp = buf_str(oh, tp, (int)sizeof(oh), " (");
        tp = buf_u64(oh, tp, (int)sizeof(oh), vn.oct[oc]);
        buf_ch(oh, tp, (int)sizeof(oh), ')');
        ag_text(ox + 26, 240, oh, (vn.sel_oct == oc) ? VN_CYAN : AG_MUTED);
    }

    /* Clickable /0 button on left of ruler */
    if (ag_button(14, 250, 62, 12, "Set /0", vn.cidr == 0, VN_AMBER, clicked, mx, my)) {
        vn.cidr = 0;
        vn_recompute_cidr();
    }

    /* Row labels on left */
    ag_text(14, 270, "IPv4 Bit", VN_CYAN);
    ag_text(14, 293, "Net Mask", VN_BLUE);
    ag_text(14, 314, "Net (&)",  VN_GREEN);

    /* 32 bit columns */
    for (int b = 0; b < 32; ++b) {
        int oc = b >> 3;
        int bx = 84 + b * 16 + oc * 6;
        int is_net = (b < r->prefix);
        int ip_bit  = (int)((r->ip >> (31 - b)) & 1u);
        int msk_bit = (int)((r->mask >> (31 - b)) & 1u);
        int net_bit = (int)((r->network >> (31 - b)) & 1u);

        /* Ruler strip (y=250..261): click sets CIDR = b + 1 */
        unsigned rbg = is_net ? VN_CYAN_DIM : VN_AMBER_DIM;
        unsigned rbd = is_net ? VN_CYAN_BDR : VN_AMBER_BDR;
        ag_rect(bx, 251, 14, 10, rbg);
        ag_rect(bx, 260, 14, 1, rbd);
        if (b == 0 || b == 7 || b == 15 || b == 23 || b == 31) {
            char rb[4];
            buf_u64(rb, 0, (int)sizeof(rb), (vu_u64)(b + 1));
            ag_text(bx + (b >= 9 ? 1 : 4), 252, rb, is_net ? VN_CYAN : VN_AMBER);
        } else {
            ag_rect(bx + 6, 255, 2, 2, rbd);
        }
        if (clicked && ag_hit(mx, my, bx, 249, 15, 13)) {
            vn.cidr = b + 1;
            vn_recompute_cidr();
        }

        /* Row 1: Interactive IPv4 Address Bit Cell (y=264..284, h=20) */
        unsigned cbg, cbd, cfg;
        if (is_net) {
            cbg = ip_bit ? VN_CYAN : VN_CYAN_DIM;
            cbd = ip_bit ? 0x99f6ffu : VN_CYAN_BDR;
            cfg = ip_bit ? 0x061520u : 0x4b7f98u;
        } else {
            cbg = ip_bit ? VN_AMBER : VN_AMBER_DIM;
            cbd = ip_bit ? 0xfde68au : VN_AMBER_BDR;
            cfg = ip_bit ? 0x1f1404u : 0x8f7136u;
        }
        ag_panel(bx, 264, 14, 20, cbg, cbd);
        ag_char(bx + 4, 270, ip_bit ? '1' : '0', cfg, 1);
        if (clicked && ag_hit(mx, my, bx, 264, 14, 20)) {
            vn_set_ip(vn_current_ip() ^ (1u << (31 - b)));
        }

        /* Row 2: Subnet Mask Bit Cell (y=288..304, h=16) */
        unsigned mbg = msk_bit ? VN_BLUE_DIM : VN_WELL2;
        unsigned mbd = msk_bit ? VN_BLUE : AG_BORDER;
        unsigned mfg = msk_bit ? VN_BLUE : 0x3a4860u;
        ag_panel(bx, 288, 14, 16, mbg, mbd);
        ag_char(bx + 4, 293, msk_bit ? '1' : '0', mfg, 1);

        /* Row 3: Resulting Network ID Bit (IP & Mask) (y=308..324, h=16) */
        unsigned nbg = is_net ? (net_bit ? VN_GREEN_DIM : VN_WELL2) : 0x0a0d12u;
        unsigned nbd = is_net ? (net_bit ? VN_GREEN : AG_BORDER) : 0x1d2534u;
        unsigned nfg = is_net ? (net_bit ? VN_GREEN : 0x4b6378u) : 0x2d3748u;
        ag_panel(bx, 308, 14, 16, nbg, nbd);
        ag_char(bx + 4, 313, net_bit ? '1' : '0', nfg, 1);
    }

    /* Glowing Vertical CIDR Boundary Line */
    int div_x;
    if (r->prefix == 0) {
        div_x = 81;
    } else if (r->prefix == 32) {
        div_x = 84 + 31 * 16 + 3 * 6 + 15;
    } else {
        int b = r->prefix;
        int oc = b >> 3;
        div_x = 84 + b * 16 + oc * 6 - ((b & 7) == 0 ? 4 : 1);
    }
    ag_rect(div_x, 249, 2, 79, 0xffffffu);
    ag_rect(div_x - 1, 249, 1, 79, VN_CYAN);
    ag_rect(div_x + 2, 249, 1, 79, VN_AMBER);

    /* Prefix marker badge beneath boundary line */
    char mkr[8];
    tp = buf_ch(mkr, 0, (int)sizeof(mkr), '/');
    buf_u64(mkr, tp, (int)sizeof(mkr), (vu_u64)r->prefix);
    int mx_lbl = ag_clamp(div_x - 10, 82, 594);
    ag_text(mx_lbl, 329, mkr, 0xffffffu);
}

/* =========================================================================
 * LAB 2 RENDERER: Animated Protocol Sequence Lab
 * ========================================================================= */
static void vn_select_proto(int idx, unsigned long now_ms) {
    vn.proto_idx = idx % PROTO_COUNT;
    vn.proto_step = 0;
    vn.proto_anim_pct = 0;
    vn.proto_step_start_ms = now_ms;
}

static void vn_jump_step(int step, unsigned long now_ms) {
    const ProtoScenario *sc = &PROTO_SCENARIOS[vn.proto_idx];
    if (step < 0) step = sc->step_count - 1;
    if (step >= sc->step_count) step = 0;
    vn.proto_step = step;
    vn.proto_anim_pct = 0;
    vn.proto_step_start_ms = now_ms;
}

static void render_lab_proto(int clicked, int mx, int my, unsigned long now_ms) {
    /* 1. Protocol Selector & Transport Bar (y=28..46) */
    const int ptab_x[4] = { 8, 102, 198, 294 };
    const int ptab_w[4] = { 90, 92, 92, 78 };
    for (int i = 0; i < PROTO_COUNT; ++i) {
        if (ag_button(ptab_x[i], 28, ptab_w[i], 18, PROTO_SCENARIOS[i].tab_label,
                      vn.proto_idx == i, PROTO_SCENARIOS[i].accent, clicked, mx, my)) {
            vn_select_proto(i, now_ms);
        }
    }

    const ProtoScenario *sc = &PROTO_SCENARIOS[vn.proto_idx];
    if (vn.proto_step >= sc->step_count) vn.proto_step = 0;

    /* Transport Controls */
    if (ag_button(378, 28, 22, 18, "|<", 0, AG_ACCENT, clicked, mx, my)) {
        vn_jump_step(0, now_ms);
    }
    if (ag_button(403, 28, 22, 18, "<", 0, AG_ACCENT, clicked, mx, my)) {
        vn_jump_step(vn.proto_step - 1, now_ms);
    }
    if (ag_button(428, 28, 52, 18, vn.proto_playing ? "Pause" : "Play",
                  vn.proto_playing, VN_GREEN, clicked, mx, my)) {
        vn.proto_playing ^= 1;
        vn.proto_step_start_ms = now_ms;
    }
    if (ag_button(483, 28, 22, 18, ">", 0, AG_ACCENT, clicked, mx, my)) {
        vn_jump_step(vn.proto_step + 1, now_ms);
    }
    if (ag_button(508, 28, 28, 18, vn.proto_fast ? "2x" : "1x",
                  vn.proto_fast, VN_AMBER, clicked, mx, my)) {
        vn.proto_fast ^= 1;
        vn.proto_step_start_ms = now_ms;
    }

    char step_pill[20];
    int sp = buf_str(step_pill, 0, (int)sizeof(step_pill), "Pkt ");
    sp = buf_u64(step_pill, sp, (int)sizeof(step_pill), (vu_u64)(vn.proto_step + 1));
    sp = buf_ch(step_pill, sp, (int)sizeof(step_pill), '/');
    buf_u64(step_pill, sp, (int)sizeof(step_pill), (vu_u64)sc->step_count);
    vn_pill(540, 28, 92, 18, step_pill, VN_WELL2, sc->accent, sc->accent);

    const ProtoStep *cur = &sc->steps[vn.proto_step];

    /* 2. Left Pane: Live Animated Sequence Diagram (x=8, y=52, w=374, h=286) */
    ag_panel(8, 52, 374, 286, AG_PANEL, AG_BORDER);

    /* Endpoint Header Cards */
    ag_panel(16, 58, 124, 30, VN_WELL2, VN_CYAN_BDR);
    ag_rect(17, 59, 122, 2, VN_CYAN);
    ag_text_clip(22, 64, 112, sc->cli_name, VN_CYAN);
    ag_text_clip(22, 76, 112, sc->cli_addr, AG_MUTED);

    /* Center RFC Badge */
    vn_pill(146, 61, 98, 14, sc->rfc_tag, VN_WELL2, AG_BORDER2, AG_TEXT);
    ag_text(152, 78, "Click pkt row", AG_MUTED);

    ag_panel(250, 58, 124, 30, VN_WELL2, sc->accent);
    ag_rect(251, 59, 122, 2, sc->accent);
    ag_text_clip(256, 64, 112, sc->srv_name, sc->accent);
    ag_text_clip(256, 76, 112, sc->srv_addr, AG_MUTED);

    /* Vertical Lifelines */
    const int lx = 78;
    const int rx = 312;
    vn_vline_dashed(lx, 90, 332, 4, 3, AG_BORDER2);
    vn_vline_dashed(rx, 90, 332, 4, 3, AG_BORDER2);

    /* Packet Rows */
    int row_h = (sc->step_count <= 6) ? 38 : 29;
    int y0 = 96;

    for (int i = 0; i < sc->step_count; ++i) {
        const ProtoStep *st = &sc->steps[i];
        int ry = y0 + i * row_h;
        int is_cur = (i == vn.proto_step);
        int is_done = (i < vn.proto_step);

        /* Clickable Row Band */
        if (clicked && ag_hit(mx, my, 12, ry - 2, 366, row_h - 1)) {
            vn_jump_step(i, now_ms);
            cur = &sc->steps[vn.proto_step];
            is_cur = 1;
            is_done = 0;
        }

        if (is_cur) {
            ag_rect_a(12, ry - 2, 366, row_h - 2, sc->accent, 34);
            ag_rect(12, ry - 2, 3, row_h - 2, sc->accent);
        }

        /* Step index badge */
        char idx_s[4];
        buf_u64(idx_s, 0, (int)sizeof(idx_s), (vu_u64)(i + 1));
        ag_panel(19, ry + (row_h - 15) / 2, 15, 13,
                 is_cur ? sc->accent : (is_done ? AG_PANEL2 : VN_WELL2),
                 is_cur ? 0xffffffu : AG_BORDER);
        ag_text(24, ry + (row_h - 15) / 2 + 3, idx_s,
                is_cur ? 0x060b14u : (is_done ? AG_TEXT : AG_MUTED));

        /* Arrow geometry */
        int ay = ry + (row_h / 2) + 4;
        unsigned base_col = st->broadcast ? VN_AMBER :
                            (st->encrypted ? VN_GREEN :
                            (st->dir == 0 ? VN_CYAN : sc->accent));
        unsigned line_col = is_cur ? base_col :
                            (is_done ? ag_blend(AG_PANEL, base_col, 165) :
                                       ag_blend(AG_PANEL, base_col, 72));
        unsigned txt_col  = is_cur ? 0xffffffu :
                            (is_done ? AG_TEXT : AG_MUTED);

        /* Horizontal arrow line */
        if (st->broadcast) {
            vn_hline_dashed(lx + 4, rx - 4, ay, 5, 3, line_col);
            if (is_cur) vn_hline_dashed(lx + 4, rx - 4, ay + 1, 5, 3, line_col);
        } else {
            ag_rect(lx + 4, ay, (rx - lx) - 8, is_cur ? 2 : 1, line_col);
        }

        /* Endpoint lifeline nodes */
        ag_fill_circle(lx, ay, is_cur ? 3 : 2, line_col);
        ag_fill_circle(rx, ay, is_cur ? 3 : 2, line_col);

        /* Arrowhead */
        if (st->dir == 0) {
            ag_tri(rx - 4, ay, rx - 11, ay - 4, rx - 11, ay + 4, line_col);
        } else {
            ag_tri(lx + 4, ay, lx + 11, ay - 4, lx + 11, ay + 4, line_col);
        }

        /* Encrypted padlock badge */
        if (st->encrypted) {
            vn_draw_lock(st->dir == 0 ? (rx + 8) : (lx - 15), ay - 4,
                         is_cur ? VN_GREEN : line_col);
        }

        /* Packet label centered above arrow */
        int lw = ag_slen(st->short_lbl) * 6;
        int tx = lx + ((rx - lx) - lw) / 2;
        if (tx < lx + 6) tx = lx + 6;
        ag_text_clip(tx, ay - 11, (rx - lx) - 10, st->short_lbl, txt_col);

        /* Animated glowing flying packet capsule on the active step! */
        if (is_cur) {
            int pct = vn.proto_anim_pct;
            int sx = (st->dir == 0) ? (lx + 6) : (rx - 6);
            int dx = (st->dir == 0) ? (rx - 10) : (lx + 10);
            int cx = sx + ((dx - sx) * pct) / 100;
            /* Glowing trail */
            int trail_x0 = ag_min(sx, cx);
            int trail_w  = ag_abs(cx - sx);
            if (trail_w > 1) {
                ag_rect_a(trail_x0, ay - 1, trail_w, 4, 0xffffffu, 70);
            }
            /* Flying packet capsule */
            ag_rect(cx - 7, ay - 4, 14, 9, base_col);
            ag_frame(cx - 7, ay - 4, 14, 9, 0xffffffu);
            ag_rect(cx - 3, ay - 1, 6, 3, 0xffffffu);
        }
    }

    /* 3. Right Pane: Clickable Packet Inspector (x=388, y=52, w=244, h=286) */
    ag_panel(388, 52, 244, 286, AG_PANEL, AG_BORDER);

    /* Packet Header Box */
    ag_panel(394, 58, 232, 36, VN_WELL2, sc->accent);
    ag_rect(395, 59, 230, 2, sc->accent);
    ag_text_clip(400, 64, 220, cur->name, 0xffffffu);

    char meta[44];
    int mp = 0;
    mp = buf_str(meta, mp, (int)sizeof(meta), cur->dir == 0 ? "C->S  " : "S->C  ");
    mp = buf_str(meta, mp, (int)sizeof(meta), cur->transport);
    mp = buf_str(meta, mp, (int)sizeof(meta), "  ");
    mp = buf_u64(meta, mp, (int)sizeof(meta), cur->wire_len);
    buf_ch(meta, mp, (int)sizeof(meta), 'B');
    ag_text_clip(400, 79, 220, meta, sc->accent);

    /* State Transition Bar */
    ag_panel(394, 98, 232, 22, VN_WELL2, AG_BORDER);
    ag_text(400, 105, "Cli:", AG_MUTED);
    ag_text_clip(424, 105, 82, cur->cli_state, VN_CYAN);
    ag_rect(509, 101, 1, 16, AG_BORDER);
    ag_text(514, 105, "Srv:", AG_MUTED);
    ag_text_clip(538, 105, 84, cur->srv_state, sc->accent);

    /* 6 Protocol Flag Pills (y=124..141) */
    for (int f = 0; f < 6; ++f) {
        int on = (cur->flag_mask & (1u << f)) != 0u;
        int fx = 394 + f * 39;
        unsigned fc = (f == 3 && vn.proto_idx == PROTO_SSH2) ? VN_GREEN :
                      (f == 4 && vn.proto_idx == PROTO_TLS)  ? VN_GREEN : sc->accent;
        vn_pill(fx, 124, 36, 17, sc->flag_names[f],
                on ? ag_blend(AG_PANEL2, fc, 110) : VN_WELL2,
                on ? fc : AG_BORDER,
                on ? 0xffffffu : 0x4b5b76u);
    }

    /* Decoded Protocol Fields Box (y=145..242) */
    ag_panel(394, 145, 232, 97, VN_WELL2, AG_BORDER);
    ag_text(400, 149, "DECODED FIELDS & PARAMETERS", AG_MUTED);
    ag_rect(395, 159, 230, 1, AG_BORDER);
    for (int k = 0; k < PROTO_MAX_FIELDS; ++k) {
        int fy = 163 + k * 13;
        ag_text_clip(400, fy, 64, cur->fields[k].k, AG_MUTED);
        ag_text_clip(466, fy, 156, cur->fields[k].v,
                     (k == 0) ? sc->accent : AG_TEXT);
    }

    /* Wire Hex Preview (y=246..284) */
    ag_panel(394, 246, 232, 38, VN_WELL2, AG_BORDER);
    ag_text(400, 250, "WIRE BYTES (HEX PREVIEW)", AG_MUTED);
    for (int row = 0; row < 2; ++row) {
        char hx[40];
        int hp = 0;
        for (int j = 0; j < 8; ++j) {
            int bi = row * 8 + j;
            if (bi >= cur->hex_len) break;
            if (j > 0) hp = buf_ch(hx, hp, (int)sizeof(hx), ' ');
            hp = buf_hex8(hx, hp, (int)sizeof(hx), cur->hex_bytes[bi]);
        }
        ag_text(402, 261 + row * 10, hx, cur->encrypted ? VN_GREEN : VN_CYAN);
    }

    /* RFC Note Box (y=288..332) */
    ag_panel(394, 288, 232, 44, VN_WELL2, AG_BORDER);
    vn_draw_wrapped(400, 293, 220, 4, 9, cur->rfc_note, AG_TEXT);
}

/* =========================================================================
 * LAB 3 RENDERER: Ethernet + IPv4 + TCP + SSH-2 Bit-Layout Header Inspector
 * ========================================================================= */
static const HdrField *hdr_table_for(int layer, int *count_out) {
    if (layer == HDR_ETH)  { *count_out = ETH_FIELD_COUNT;  return ETH_FIELDS; }
    if (layer == HDR_IPV4) { *count_out = IPV4_FIELD_COUNT; return IPV4_FIELDS; }
    if (layer == HDR_TCP)  { *count_out = TCP_FIELD_COUNT;  return TCP_FIELDS; }
    *count_out = SSH2_FIELD_COUNT;
    return SSH2_FIELDS;
}

static void hdr_format_field_live(int layer, int fidx,
                                  char *short_val, int sv_cap,
                                  char *hex_val, int hv_cap,
                                  char *dec_val, int dv_cap,
                                  char *bin_val, int bv_cap,
                                  char *meaning, int mn_cap) {
    short_val[0] = hex_val[0] = dec_val[0] = bin_val[0] = meaning[0] = 0;
    int p;
    if (layer == HDR_ETH) {
        if (fidx == 0) {
            vu_u32 v = rd_be32(vn.eth_frame);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex32(hex_val, p, hv_cap, v);
            buf_mac(meaning, 0, mn_cap, vn.eth_frame);
            buf_str(short_val, 0, sv_cap, meaning);
            buf_str(dec_val, 0, dv_cap, "48-bit L2 Dst");
            buf_bits(bin_val, 0, bv_cap, v >> 16, 16);
        } else if (fidx == 1) {
            vu_u16 v = rd_be16(vn.eth_frame + 4);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_str(short_val, 0, sv_cap, hex_val);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 16);
            buf_mac(meaning, 0, mn_cap, vn.eth_frame);
        } else if (fidx == 2) {
            vu_u16 v = rd_be16(vn.eth_frame + 6);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_str(short_val, 0, sv_cap, hex_val);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 16);
            buf_str(meaning, 0, mn_cap, "QEMU NIC OUI 52:54");
        } else if (fidx == 3) {
            vu_u32 v = rd_be32(vn.eth_frame + 8);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex32(hex_val, p, hv_cap, v);
            buf_mac(meaning, 0, mn_cap, vn.eth_frame + 6);
            buf_str(short_val, 0, sv_cap, meaning);
            buf_str(dec_val, 0, dv_cap, "48-bit L2 Src");
            buf_bits(bin_val, 0, bv_cap, v & 0xffffu, 16);
        } else if (fidx == 4) {
            vu_u16 et = rd_be16(vn.eth_frame + 12);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, et);
            buf_str(short_val, 0, sv_cap, hex_val);
            buf_u64(dec_val, 0, dv_cap, et);
            buf_bits(bin_val, 0, bv_cap, et, 16);
            if (et == 0x0800u) buf_str(meaning, 0, mn_cap, "IPv4 Datagram");
            else if (et == 0x0806u) buf_str(meaning, 0, mn_cap, "ARP Request/Reply");
            else if (et == 0x8100u) buf_str(meaning, 0, mn_cap, "802.1Q VLAN Tag");
            else buf_str(meaning, 0, mn_cap, "Custom EtherType");
        } else if (fidx == 5) {
            vu_u16 v = rd_be16(vn.eth_frame + 14);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_str(short_val, 0, sv_cap, "46..1500 B");
            buf_str(dec_val, 0, dv_cap, "46 B min");
            buf_bits(bin_val, 0, bv_cap, v, 16);
            buf_str(meaning, 0, mn_cap, "Encapsulated L3 Packet");
        } else {
            vu_u32 fcs = rd_le32(vn.eth_frame + 60);
            vu_u32 exp = vu_crc32_update(0u, vn.eth_frame, 60u);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex32(hex_val, p, hv_cap, fcs);
            buf_str(short_val, 0, sv_cap, hex_val);
            buf_u64(dec_val, 0, dv_cap, fcs);
            buf_bits(bin_val, 0, bv_cap, fcs & 0xffffu, 16);
            buf_str(meaning, 0, mn_cap, (fcs == exp) ? "IEEE CRC-32 VALID" : "CORRUPT FCS!");
        }
        return;
    }

    if (layer == HDR_IPV4) {
        const vu_u8 *h = vn.ipv4_hdr;
        switch (fidx) {
        case 0: {
            vu_u8 v = (vu_u8)(h[0] >> 4);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_ch(hex_val, p, hv_cap, VN_HEX_HI[v & 15u]);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_u64(short_val, 0, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 4);
            buf_str(meaning, 0, mn_cap, v == 4 ? "IPv4 (RFC 791)" : "Non-IPv4");
            break;
        }
        case 1: {
            vu_u8 v = (vu_u8)(h[0] & 0x0fu);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_ch(hex_val, p, hv_cap, VN_HEX_HI[v & 15u]);
            p = buf_u64(dec_val, 0, dv_cap, v);
            p = buf_str(dec_val, p, dv_cap, " (");
            p = buf_u64(dec_val, p, dv_cap, (vu_u64)v * 4ULL);
            buf_str(dec_val, p, dv_cap, "B)");
            p = buf_u64(short_val, 0, sv_cap, (vu_u64)v * 4ULL);
            buf_ch(short_val, p, sv_cap, 'B');
            buf_bits(bin_val, 0, bv_cap, v, 4);
            buf_str(meaning, 0, mn_cap, "20 bytes (no options)");
            break;
        }
        case 2: {
            vu_u8 v = (vu_u8)(h[1] >> 2);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex8(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_u64(short_val, 0, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 6);
            buf_str(meaning, 0, mn_cap, v == 0 ? "CS0 Best Effort" : "QoS Priority");
            break;
        }
        case 3: {
            vu_u8 v = (vu_u8)(h[1] & 3u);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_ch(hex_val, p, hv_cap, VN_HEX_HI[v]);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_u64(short_val, 0, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 2);
            buf_str(meaning, 0, mn_cap, v == 0 ? "Not-ECT" : "ECN Capable");
            break;
        }
        case 4: {
            vu_u16 v = rd_be16(h + 2);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            p = buf_u64(short_val, 0, sv_cap, v); buf_str(short_val, p, sv_cap, " B");
            buf_bits(bin_val, 0, bv_cap, v, 16);
            p = buf_str(meaning, 0, mn_cap, "20B hdr + ");
            p = buf_u64(meaning, p, mn_cap, v >= 20u ? (vu_u64)(v - 20u) : 0ULL);
            buf_str(meaning, p, mn_cap, "B payload");
            break;
        }
        case 5: {
            vu_u16 v = rd_be16(h + 4);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_str(short_val, 0, sv_cap, hex_val);
            buf_bits(bin_val, 0, bv_cap, v, 16);
            buf_str(meaning, 0, mn_cap, "Datagram Fragment ID");
            break;
        }
        case 6: {
            vu_u8 v = (vu_u8)(h[6] >> 5);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_ch(hex_val, p, hv_cap, VN_HEX_HI[v]);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_str(short_val, 0, sv_cap, (v & 2u) ? "DF" : "0");
            buf_bits(bin_val, 0, bv_cap, v, 3);
            buf_str(meaning, 0, mn_cap, (v & 2u) ? "DF=1 (Don't Frag)" : "Fragmentation Allowed");
            break;
        }
        case 7: {
            vu_u16 v = (vu_u16)(rd_be16(h + 6) & 0x1fffu);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_u64(short_val, 0, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 13);
            buf_str(meaning, 0, mn_cap, v == 0 ? "Unfragmented (0)" : "Fragment offset x8B");
            break;
        }
        case 8: {
            vu_u8 v = h[8];
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex8(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_u64(short_val, 0, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 8);
            p = buf_u64(meaning, 0, mn_cap, v);
            buf_str(meaning, p, mn_cap, " router hops left");
            break;
        }
        case 9: {
            vu_u8 v = h[9];
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex8(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 8);
            if (v == 6u)       { buf_str(short_val, 0, sv_cap, "6 TCP");  buf_str(meaning, 0, mn_cap, "6 = TCP (RFC 9293)"); }
            else if (v == 17u) { buf_str(short_val, 0, sv_cap, "17 UDP"); buf_str(meaning, 0, mn_cap, "17 = UDP (RFC 768)"); }
            else if (v == 1u)  { buf_str(short_val, 0, sv_cap, "1 ICMP"); buf_str(meaning, 0, mn_cap, "1 = ICMP (RFC 792)"); }
            else { buf_u64(short_val, 0, sv_cap, v); buf_str(meaning, 0, mn_cap, "IP Protocol ID"); }
            break;
        }
        case 10: {
            vu_u16 stored = rd_be16(h + 10);
            vu_u16 ver = rfc1071_ipv4_calc(h, 0, (vu_u32 *)0, (vu_u16 *)0);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, stored);
            buf_u64(dec_val, 0, dv_cap, stored);
            buf_str(short_val, 0, sv_cap, hex_val);
            buf_bits(bin_val, 0, bv_cap, stored, 16);
            buf_str(meaning, 0, mn_cap, ver == 0u ? "VALID (RFC 1071 PASS)" : "MISMATCH! Click Recalc");
            break;
        }
        case 11: {
            vu_u32 ip = rd_be32(h + 12);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex32(hex_val, p, hv_cap, ip);
            buf_ipv4(meaning, 0, mn_cap, ip);
            buf_str(short_val, 0, sv_cap, meaning);
            buf_str(dec_val, 0, dv_cap, meaning);
            buf_bits(bin_val, 0, bv_cap, ip >> 16, 16);
            break;
        }
        default: {
            vu_u32 ip = rd_be32(h + 16);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex32(hex_val, p, hv_cap, ip);
            buf_ipv4(meaning, 0, mn_cap, ip);
            buf_str(short_val, 0, sv_cap, meaning);
            buf_str(dec_val, 0, dv_cap, meaning);
            buf_bits(bin_val, 0, bv_cap, ip >> 16, 16);
            break;
        }
        }
        return;
    }

    if (layer == HDR_TCP) {
        const vu_u8 *h = vn.tcp_hdr;
        switch (fidx) {
        case 0: {
            vu_u16 v = rd_be16(h + 0);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_u64(short_val, 0, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 16);
            buf_str(meaning, 0, mn_cap, "Ephemeral Client Port");
            break;
        }
        case 1: {
            vu_u16 v = rd_be16(h + 2);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            p = buf_u64(short_val, 0, sv_cap, v); buf_str(short_val, p, sv_cap, " (SSH)");
            buf_bits(bin_val, 0, bv_cap, v, 16);
            buf_str(meaning, 0, mn_cap, "Port 22 = VibeOS SSH-2");
            break;
        }
        case 2: {
            vu_u32 v = rd_be32(h + 4);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex32(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            p = buf_str(short_val, 0, sv_cap, "Seq="); buf_u64(short_val, p, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v & 0xffffu, 16);
            buf_str(meaning, 0, mn_cap, "First byte stream offset");
            break;
        }
        case 3: {
            vu_u32 v = rd_be32(h + 8);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex32(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            p = buf_str(short_val, 0, sv_cap, "Ack="); buf_u64(short_val, p, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v & 0xffffu, 16);
            buf_str(meaning, 0, mn_cap, "Next expected peer byte");
            break;
        }
        case 4: {
            vu_u8 v = (vu_u8)(h[12] >> 4);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_ch(hex_val, p, hv_cap, VN_HEX_HI[v]);
            buf_u64(dec_val, 0, dv_cap, v);
            p = buf_u64(short_val, 0, sv_cap, (vu_u64)v * 4ULL); buf_ch(short_val, p, sv_cap, 'B');
            buf_bits(bin_val, 0, bv_cap, v, 4);
            buf_str(meaning, 0, mn_cap, "5 words = 20B TCP hdr");
            break;
        }
        case 5: {
            vu_u8 v = (vu_u8)(h[12] & 0x0fu);
            buf_str(hex_val, 0, hv_cap, "0x0");
            buf_u64(dec_val, 0, dv_cap, v);
            buf_str(short_val, 0, sv_cap, "0");
            buf_bits(bin_val, 0, bv_cap, v, 4);
            buf_str(meaning, 0, mn_cap, "Must be zero (RFC 9293)");
            break;
        }
        case 6: {
            vu_u8 f = h[13];
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex8(hex_val, p, hv_cap, f);
            buf_u64(dec_val, 0, dv_cap, f);
            buf_str(short_val, 0, sv_cap, hex_val);
            buf_bits(bin_val, 0, bv_cap, f, 8);
            p = 0;
            if (f & 0x10u) p = buf_str(meaning, p, mn_cap, "ACK ");
            if (f & 0x08u) p = buf_str(meaning, p, mn_cap, "PSH ");
            if (f & 0x04u) p = buf_str(meaning, p, mn_cap, "RST ");
            if (f & 0x02u) p = buf_str(meaning, p, mn_cap, "SYN ");
            if (f & 0x01u) p = buf_str(meaning, p, mn_cap, "FIN ");
            if (p == 0) buf_str(meaning, 0, mn_cap, "(No flags set)");
            break;
        }
        case 7: {
            vu_u16 v = rd_be16(h + 14);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_u64(short_val, 0, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 16);
            buf_str(meaning, 0, mn_cap, "32 KiB RX flow window");
            break;
        }
        case 8: {
            vu_u16 stored = rd_be16(h + 16);
            vu_u16 ver = rfc1071_tcp_calc(vn.tcp_src_ip, vn.tcp_dst_ip, h, 20, 0);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, stored);
            buf_u64(dec_val, 0, dv_cap, stored);
            buf_str(short_val, 0, sv_cap, hex_val);
            buf_bits(bin_val, 0, bv_cap, stored, 16);
            buf_str(meaning, 0, mn_cap, ver == 0u ? "VALID Pseudo-Hdr Cksum" : "MISMATCH! Click Recalc");
            break;
        }
        default: {
            vu_u16 v = rd_be16(h + 18);
            p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, v);
            buf_u64(dec_val, 0, dv_cap, v);
            buf_u64(short_val, 0, sv_cap, v);
            buf_bits(bin_val, 0, bv_cap, v, 16);
            buf_str(meaning, 0, mn_cap, "Unused (URG=0)");
            break;
        }
        }
        return;
    }

    /* HDR_SSH2 */
    const Ssh2FrameInfo *si = &vn.ssh2_info;
    switch (fidx) {
    case 0:
        p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex32(hex_val, p, hv_cap, si->packet_len);
        buf_u64(dec_val, 0, dv_cap, si->packet_len);
        p = buf_u64(short_val, 0, sv_cap, si->packet_len); buf_str(short_val, p, sv_cap, " bytes");
        buf_bits(bin_val, 0, bv_cap, si->packet_len & 0xffffu, 16);
        buf_str(meaning, 0, mn_cap, "1 + Payload + PadLen");
        break;
    case 1:
        p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex8(hex_val, p, hv_cap, (vu_u8)si->pad_len);
        buf_u64(dec_val, 0, dv_cap, si->pad_len);
        p = buf_u64(short_val, 0, sv_cap, si->pad_len); buf_ch(short_val, p, sv_cap, 'B');
        buf_bits(bin_val, 0, bv_cap, si->pad_len, 8);
        buf_str(meaning, 0, mn_cap, si->encrypted ? "16B AES-CTR aligned" : "8B pre-NEWKEYS align");
        break;
    case 2:
        p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex8(hex_val, p, hv_cap, si->msg_type);
        buf_u64(dec_val, 0, dv_cap, si->msg_type);
        buf_u64(short_val, 0, sv_cap, si->msg_type);
        buf_bits(bin_val, 0, bv_cap, si->msg_type, 8);
        if (si->msg_type == 20u) buf_str(meaning, 0, mn_cap, "SSH_MSG_KEXINIT");
        else if (si->msg_type == 30u) buf_str(meaning, 0, mn_cap, "SSH_MSG_KEX_ECDH_INIT");
        else buf_str(meaning, 0, mn_cap, "SSH_MSG_CHANNEL_DATA");
        break;
    case 3:
        p = buf_str(hex_val, 0, hv_cap, "0x"); buf_hex16(hex_val, p, hv_cap, rd_be16(vn.ssh2_hdr + 6));
        buf_u64(dec_val, 0, dv_cap, rd_be16(vn.ssh2_hdr + 6));
        buf_str(short_val, 0, sv_cap, hex_val);
        buf_bits(bin_val, 0, bv_cap, rd_be16(vn.ssh2_hdr + 6), 16);
        buf_str(meaning, 0, mn_cap, "RFC 4251 payload head");
        break;
    case 4:
        p = buf_u64(short_val, 0, sv_cap, si->payload_len); buf_str(short_val, p, sv_cap, " B payload");
        buf_str(hex_val, 0, hv_cap, "Variable");
        p = buf_u64(dec_val, 0, dv_cap, si->payload_len); buf_str(dec_val, p, dv_cap, " bytes");
        buf_bits(bin_val, 0, bv_cap, rd_be16(vn.ssh2_hdr + 8), 16);
        buf_str(meaning, 0, mn_cap, si->encrypted ? "AES-128-CTR encrypted" : "Cleartext KEX payload");
        break;
    case 5:
        p = buf_u64(short_val, 0, sv_cap, si->pad_len); buf_str(short_val, p, sv_cap, " B random");
        buf_str(hex_val, 0, hv_cap, "DRBG Pad");
        p = buf_u64(dec_val, 0, dv_cap, si->pad_len); buf_str(dec_val, p, dv_cap, " bytes");
        buf_bits(bin_val, 0, bv_cap, rd_be16(vn.ssh2_hdr + 12), 16);
        buf_str(meaning, 0, mn_cap, "4..255 B random pad");
        break;
    default:
        p = buf_u64(short_val, 0, sv_cap, si->mac_bytes); buf_str(short_val, p, sv_cap, " B HMAC");
        buf_str(hex_val, 0, hv_cap, si->encrypted ? "256-bit" : "None");
        p = buf_u64(dec_val, 0, dv_cap, si->mac_bytes); buf_str(dec_val, p, dv_cap, " bytes");
        buf_bits(bin_val, 0, bv_cap, rd_be16(vn.ssh2_hdr + 16), 16);
        buf_str(meaning, 0, mn_cap, si->encrypted ? "HMAC-SHA2-256 Active" : "Disabled pre-NEWKEYS");
        break;
    }
}

static void render_lab_headers(int clicked, int mx, int my, unsigned long now_ms) {
    /* 1. Layer Tabs & Context Controls (y=28..46) */
    const char *lnames[4] = { "Ethernet II", "IPv4 (20B)", "TCP (20B)", "SSH-2 Pkt" };
    const int lx[4] = { 8, 98, 178, 252 };
    const int lw[4] = { 86, 76, 70, 74 };
    const unsigned lc[4] = { VN_AMBER, VN_CYAN, VN_GREEN, VN_PURP };

    for (int i = 0; i < HDR_COUNT; ++i) {
        if (ag_button(lx[i], 28, lw[i], 18, lnames[i],
                      vn.hdr_layer == i, lc[i], clicked, mx, my)) {
            vn.hdr_layer = i;
        }
    }

    /* Layer-specific interactive controls (x=332..632) */
    if (vn.hdr_layer == HDR_IPV4) {
        if (ag_button(332, 28, 56, 18, "RFC1071", vn.ipv4_preset == 0, VN_CYAN, clicked, mx, my)) {
            vn_load_ipv4_preset(0);
            vn_toast("Loaded RFC 1071 IPv4 vector (expected 0xB861)", VN_CYAN, now_ms);
        }
        if (ag_button(391, 28, 44, 18, "QEMU", vn.ipv4_preset == 1, VN_CYAN, clicked, mx, my)) {
            vn_load_ipv4_preset(1);
            vn_toast("Loaded QEMU SSH IPv4 header (10.0.2.15->10.0.2.2)", VN_CYAN, now_ms);
        }
        if (ag_button(438, 28, 42, 18, "TTL-1", 0, VN_AMBER, clicked, mx, my)) {
            vn.ipv4_hdr[8] = (vn.ipv4_hdr[8] > 1u) ? (vu_u8)(vn.ipv4_hdr[8] - 1u) : 64u;
            vn_toast("Router hop: TTL decremented (checksum now stale!)", VN_AMBER, now_ms);
        }
        if (ag_button(483, 28, 44, 18, "Proto", 0, VN_TEAL, clicked, mx, my)) {
            if (vn.ipv4_hdr[9] == 17u) vn.ipv4_hdr[9] = 6u;
            else if (vn.ipv4_hdr[9] == 6u) vn.ipv4_hdr[9] = 1u;
            else vn.ipv4_hdr[9] = 17u;
            vn_recalc_ipv4_cksum();
        }
        if (ag_button(530, 28, 50, 18, "Corrupt", 0, VN_PINK, clicked, mx, my)) {
            vn.ipv4_hdr[3] ^= 0x01u; /* flip 1 bit in Total Length */
            vn_toast("Flipped 1 bit in byte +03 -> Checksum FAIL!", VN_PINK, now_ms);
        }
        if (ag_button(583, 28, 49, 18, "Recalc", 0, VN_GREEN, clicked, mx, my)) {
            vn_recalc_ipv4_cksum();
            vn_toast("RFC 1071 IPv4 checksum recomputed & verified!", VN_GREEN, now_ms);
        }
    } else if (vn.hdr_layer == HDR_ETH) {
        if (ag_button(340, 28, 54, 18, "IPv4", vn.eth_type_preset == 0, VN_AMBER, clicked, mx, my))
            vn_load_eth_preset(0);
        if (ag_button(398, 28, 48, 18, "ARP", vn.eth_type_preset == 1, VN_AMBER, clicked, mx, my))
            vn_load_eth_preset(1);
        if (ag_button(450, 28, 52, 18, "VLAN", vn.eth_type_preset == 2, VN_AMBER, clicked, mx, my))
            vn_load_eth_preset(2);
        if (ag_button(508, 28, 60, 18, "Corrupt", 0, VN_PINK, clicked, mx, my)) {
            vn.eth_frame[14] ^= 0x80u;
            vn_toast("Flipped bit in Ethernet payload -> CRC-32 FAIL!", VN_PINK, now_ms);
        }
        if (ag_button(572, 28, 60, 18, "Fix FCS", 0, VN_GREEN, clicked, mx, my)) {
            vn_recalc_eth_fcs();
            vn_toast("IEEE 802.3 CRC-32 FCS recomputed!", VN_GREEN, now_ms);
        }
    } else if (vn.hdr_layer == HDR_TCP) {
        static const char *tfl[5] = { "SYN", "ACK", "PSH", "FIN", "RST" };
        static const vu_u8 tfb[5] = { 0x02u, 0x10u, 0x08u, 0x01u, 0x04u };
        for (int i = 0; i < 5; ++i) {
            int on = (vn.tcp_hdr[13] & tfb[i]) != 0u;
            if (ag_button(340 + i * 38, 28, 35, 18, tfl[i], on, VN_PINK, clicked, mx, my)) {
                vn.tcp_hdr[13] ^= tfb[i];
                vn_recalc_tcp_cksum();
            }
        }
        if (ag_button(533, 28, 48, 18, "Corrupt", 0, VN_PINK, clicked, mx, my)) {
            vn.tcp_hdr[15] ^= 0x01u;
            vn_toast("Flipped 1 bit in TCP Window -> Checksum FAIL!", VN_PINK, now_ms);
        }
        if (ag_button(584, 28, 48, 18, "Recalc", 0, VN_GREEN, clicked, mx, my)) {
            vn_recalc_tcp_cksum();
            vn_toast("TCP Pseudo-Header checksum recomputed!", VN_GREEN, now_ms);
        }
    } else {
        if (ag_button(342, 28, 92, 18, "KEXINIT(20)", vn.ssh2_msg_preset == 0, VN_PURP, clicked, mx, my))
            vn_load_ssh2_preset(0);
        if (ag_button(438, 28, 90, 18, "ECDH(30)", vn.ssh2_msg_preset == 1, VN_PURP, clicked, mx, my))
            vn_load_ssh2_preset(1);
        if (ag_button(532, 28, 100, 18, "CHAN_DATA(94)", vn.ssh2_msg_preset == 2, VN_GREEN, clicked, mx, my))
            vn_load_ssh2_preset(2);
    }

    int fcount = 0;
    const HdrField *fields = hdr_table_for(vn.hdr_layer, &fcount);
    int sel = vn.hdr_field[vn.hdr_layer];
    if (sel < 0 || sel >= fcount) sel = 0;

    /* 2. Left Pane: RFC 32-Bit Ruler & Field Grid (x=8, y=52, w=382, h=286) */
    ag_panel(8, 52, 382, 286, AG_PANEL, AG_BORDER);

    const char *hdr_titles[4] = {
        "ETHERNET II FRAME (14 B HDR + PAYLOAD + 4 B CRC-32)",
        "RFC 791 IPv4 HEADER (20 BYTES = 160 BITS)",
        "RFC 9293 TCP HEADER (20 BYTES = 160 BITS)",
        "RFC 4253 SSH-2 BINARY PACKET FRAMING (VIBEOS SSHD)"
    };
    ag_text(16, 57, hdr_titles[vn.hdr_layer], lc[vn.hdr_layer]);

    /* 32-Bit Ruler (x0=50, 10px per bit -> x=50..370) */
    const int gx = 50;
    const int gw = 10;
    const int gy = 90;
    const int gh = 33;

    ag_text(14, 71, "Off", AG_MUTED);
    ag_rect(gx, 85, 320, 1, AG_BORDER2);
    for (int b = 0; b <= 32; ++b) {
        int tx = gx + b * gw;
        int major = ((b & 7) == 0);
        int mid   = ((b & 3) == 0);
        ag_rect(tx, major ? 79 : (mid ? 81 : 83), 1, major ? 7 : (mid ? 5 : 3),
                major ? VN_CYAN : AG_BORDER2);
        if (b == 0 || b == 4 || b == 8 || b == 12 || b == 16 || b == 20 || b == 24 || b == 28) {
            char bl[4];
            buf_u64(bl, 0, (int)sizeof(bl), (vu_u64)b);
            ag_text(tx - (b >= 10 ? 5 : 2), 70, bl, major ? VN_CYAN : AG_MUTED);
        }
    }
    ag_text(gx + 31 * gw + 1, 70, "31", VN_CYAN);

    /* Byte-offset markers on left (+0, +4, +8, +12, +16) */
    const char *row_offs_std[5]  = { "+0", "+4", "+8", "+12", "+16" };
    const char *row_offs_eth[5]  = { "+0", "+4", "+8", "+12", "FCS" };
    const char *row_offs_ssh[5]  = { "+0", "+4", "Pay", "Pad", "MAC" };
    for (int r = 0; r < 5; ++r) {
        const char *ol = (vn.hdr_layer == HDR_ETH) ? row_offs_eth[r] :
                         (vn.hdr_layer == HDR_SSH2) ? row_offs_ssh[r] : row_offs_std[r];
        ag_text(16, gy + r * gh + 11, ol, AG_MUTED);
    }

    /* Draw clickable field boxes */
    char sv[32], hv[24], dv[24], bv[44], mn[40];
    for (int i = 0; i < fcount; ++i) {
        const HdrField *f = &fields[i];
        int fx = gx + f->bit_start * gw;
        int fw = f->bit_len * gw;
        int fy = gy + f->row * gh;
        int fh = 30;
        int is_sel = (i == sel);

        if (clicked && ag_hit(mx, my, fx, fy, fw, fh)) {
            vn.hdr_field[vn.hdr_layer] = i;
            sel = i;
            is_sel = 1;
        }

        hdr_format_field_live(vn.hdr_layer, i,
                              sv, (int)sizeof(sv), hv, (int)sizeof(hv),
                              dv, (int)sizeof(dv), bv, (int)sizeof(bv),
                              mn, (int)sizeof(mn));

        /* Special red tint on IPv4/TCP/Eth checksum field if currently corrupt */
        unsigned fcol = f->color;
        if (vn.hdr_layer == HDR_IPV4 && i == 10 &&
            rfc1071_ipv4_calc(vn.ipv4_hdr, 0, (vu_u32 *)0, (vu_u16 *)0) != 0u) {
            fcol = VN_PINK;
        } else if (vn.hdr_layer == HDR_TCP && i == 8 &&
            rfc1071_tcp_calc(vn.tcp_src_ip, vn.tcp_dst_ip, vn.tcp_hdr, 20, 0) != 0u) {
            fcol = VN_PINK;
        } else if (vn.hdr_layer == HDR_ETH && i == 6 &&
            rd_le32(vn.eth_frame + 60) != vu_crc32_update(0u, vn.eth_frame, 60u)) {
            fcol = VN_PINK;
        }

        unsigned bg = is_sel ? ag_blend(AG_WELL, fcol, 95) : ag_blend(VN_WELL2, fcol, 28);
        unsigned bd = is_sel ? 0xffffffu : ag_blend(AG_BORDER, fcol, 140);
        ag_panel(fx, fy, fw, fh, bg, bd);
        if (is_sel) ag_rect(fx + 1, fy + 1, fw - 2, 2, fcol);

        /* Centered field name (line 1) & live short value (line 2) */
        int nw = ag_slen(f->short_name) * 6;
        int nx = fx + (fw - nw) / 2;
        if (nx < fx + 2) nx = fx + 2;
        ag_text_clip(nx, fy + 5, fw - 4, f->short_name, is_sel ? 0xffffffu : fcol);

        int sw = ag_slen(sv) * 6;
        int sx = fx + (fw - sw) / 2;
        if (sx < fx + 2) sx = fx + 2;
        ag_text_clip(sx, fy + 17, fw - 4, sv, is_sel ? 0xffffffu : AG_TEXT);
    }

    /* 3. Bottom Verification Engine Box inside Left Pane (x=14, y=260, w=370, h=72) */
    ag_panel(14, 260, 370, 72, VN_WELL2, AG_BORDER);

    if (vn.hdr_layer == HDR_IPV4) {
        vu_u32 raw_sum = 0u, ver_sum = 0u;
        vu_u16 fold = 0u, ver_fold = 0u;
        vu_u16 expected = rfc1071_ipv4_calc(vn.ipv4_hdr, 1, &raw_sum, &fold);
        vu_u16 stored   = rd_be16(vn.ipv4_hdr + 10);
        vu_u16 ver      = rfc1071_ipv4_calc(vn.ipv4_hdr, 0, &ver_sum, &ver_fold);
        int ok = (ver == 0u);

        ag_text(20, 265, "LIVE RFC 1071 IPv4 CHECKSUM", ok ? VN_GREEN : VN_PINK);
        vn_pill(226, 263, 152, 13, ok ? "VALID (VERIFY 0x0000)" : "CORRUPT (MISMATCH!)",
                ok ? VN_GREEN_DIM : VN_PINK_DIM, ok ? VN_GREEN : VN_PINK,
                ok ? VN_GREEN : VN_PINK);

        /* Print all 10 16-bit big-endian words */
        char line[72];
        int p = buf_str(line, 0, (int)sizeof(line), "W0..4: ");
        for (int w = 0; w < 5; ++w) {
            if (w > 0) p = buf_str(line, p, (int)sizeof(line), " + ");
            p = buf_hex16(line, p, (int)sizeof(line), rd_be16(vn.ipv4_hdr + w * 2));
        }
        ag_text(20, 280, line, AG_TEXT);

        p = buf_str(line, 0, (int)sizeof(line), "W5..9: [");
        p = buf_hex16(line, p, (int)sizeof(line), stored);
        p = buf_ch(line, p, (int)sizeof(line), ']');
        for (int w = 6; w < 10; ++w) {
            p = buf_str(line, p, (int)sizeof(line), " + ");
            p = buf_hex16(line, p, (int)sizeof(line), rd_be16(vn.ipv4_hdr + w * 2));
        }
        ag_text(20, 292, line, AG_TEXT);

        p = buf_str(line, 0, (int)sizeof(line), "Calc : Sum=0x");
        p = buf_hex32(line, p, (int)sizeof(line), raw_sum);
        p = buf_str(line, p, (int)sizeof(line), " Fold=0x");
        p = buf_hex16(line, p, (int)sizeof(line), fold);
        p = buf_str(line, p, (int)sizeof(line), " ~Fold=0x");
        buf_hex16(line, p, (int)sizeof(line), expected);
        ag_text(20, 305, line, VN_CYAN);

        p = buf_str(line, 0, (int)sizeof(line), "Check: Stored=0x");
        p = buf_hex16(line, p, (int)sizeof(line), stored);
        p = buf_str(line, p, (int)sizeof(line), " VerFold=0x");
        p = buf_hex16(line, p, (int)sizeof(line), ver_fold);
        p = buf_str(line, p, (int)sizeof(line), " -> ~0x");
        p = buf_hex16(line, p, (int)sizeof(line), ver_fold);
        p = buf_str(line, p, (int)sizeof(line), "=0x");
        buf_hex16(line, p, (int)sizeof(line), ver);
        ag_text(20, 318, line, ok ? VN_GREEN : VN_PINK);

    } else if (vn.hdr_layer == HDR_ETH) {
        vu_u32 stored = rd_le32(vn.eth_frame + 60);
        vu_u32 calc = vu_crc32_update(0u, vn.eth_frame, 60u);
        int ok = (stored == calc);
        ag_text(20, 265, "IEEE 802.3 CRC-32 FCS VERIFIER", ok ? VN_GREEN : VN_PINK);
        vn_pill(242, 263, 136, 13, ok ? "FCS VALID (PASS)" : "FCS ERROR (DROP!)",
                ok ? VN_GREEN_DIM : VN_PINK_DIM, ok ? VN_GREEN : VN_PINK,
                ok ? VN_GREEN : VN_PINK);
        char line[72];
        int p = buf_str(line, 0, (int)sizeof(line), "Dst MAC: ");
        p = buf_mac(line, p, (int)sizeof(line), vn.eth_frame);
        p = buf_str(line, p, (int)sizeof(line), "  Src: ");
        buf_mac(line, p, (int)sizeof(line), vn.eth_frame + 6);
        ag_text_clip(20, 282, 358, line, AG_TEXT);

        p = buf_str(line, 0, (int)sizeof(line), "Stored FCS : 0x");
        p = buf_hex32(line, p, (int)sizeof(line), stored);
        p = buf_str(line, p, (int)sizeof(line), "   Computed: 0x");
        buf_hex32(line, p, (int)sizeof(line), calc);
        ag_text(20, 297, line, ok ? VN_CYAN : VN_PINK);

        ag_text(20, 314, "Wire Frame: 14B Eth II + 46B Payload + 4B FCS = 64B min", AG_MUTED);

    } else if (vn.hdr_layer == HDR_TCP) {
        vu_u16 stored = rd_be16(vn.tcp_hdr + 16);
        vu_u16 exp = rfc1071_tcp_calc(vn.tcp_src_ip, vn.tcp_dst_ip, vn.tcp_hdr, 20, 1);
        vu_u16 ver = rfc1071_tcp_calc(vn.tcp_src_ip, vn.tcp_dst_ip, vn.tcp_hdr, 20, 0);
        int ok = (ver == 0u);
        ag_text(20, 265, "TCP PSEUDO-HEADER CHECKSUM", ok ? VN_GREEN : VN_PINK);
        vn_pill(226, 263, 152, 13, ok ? "VALID (VERIFY 0x0000)" : "CORRUPT (MISMATCH!)",
                ok ? VN_GREEN_DIM : VN_PINK_DIM, ok ? VN_GREEN : VN_PINK,
                ok ? VN_GREEN : VN_PINK);

        char line[72];
        int p = buf_str(line, 0, (int)sizeof(line), "Pseudo-Hdr: ");
        p = buf_ipv4(line, p, (int)sizeof(line), rd_be32(vn.tcp_src_ip));
        p = buf_str(line, p, (int)sizeof(line), " -> ");
        p = buf_ipv4(line, p, (int)sizeof(line), rd_be32(vn.tcp_dst_ip));
        buf_str(line, p, (int)sizeof(line), " Proto=6 Len=20");
        ag_text(20, 282, line, AG_TEXT);

        p = buf_str(line, 0, (int)sizeof(line), "Stored: 0x");
        p = buf_hex16(line, p, (int)sizeof(line), stored);
        p = buf_str(line, p, (int)sizeof(line), "  Computed: 0x");
        p = buf_hex16(line, p, (int)sizeof(line), exp);
        p = buf_str(line, p, (int)sizeof(line), "  Verify: 0x");
        buf_hex16(line, p, (int)sizeof(line), ver);
        ag_text(20, 297, line, ok ? VN_CYAN : VN_PINK);

        ag_text(20, 314, "Toggle SYN/ACK/PSH/FIN/RST above to watch checksum live!", AG_MUTED);

    } else {
        const Ssh2FrameInfo *si = &vn.ssh2_info;
        vu_u32 blk = si->encrypted ? 16u : 8u;
        int aligned = ((si->enc_bytes % blk) == 0u && si->pad_len >= 4u);
        ag_text(20, 265, "SSH-2 BLOCK ALIGNMENT & MAC", VN_PURP);
        vn_pill(224, 263, 154, 13,
                si->encrypted ? "AES-128-CTR + HMAC256" : "CLEARTEXT KEX (8B)",
                si->encrypted ? VN_GREEN_DIM : VN_PURP_DIM,
                si->encrypted ? VN_GREEN : VN_PURP,
                si->encrypted ? VN_GREEN : VN_PURP);

        char line[72];
        int p = buf_str(line, 0, (int)sizeof(line), "4B Len + 1B PadLen + ");
        p = buf_u64(line, p, (int)sizeof(line), si->payload_len);
        p = buf_str(line, p, (int)sizeof(line), "B Pay + ");
        p = buf_u64(line, p, (int)sizeof(line), si->pad_len);
        p = buf_str(line, p, (int)sizeof(line), "B Pad = ");
        p = buf_u64(line, p, (int)sizeof(line), si->enc_bytes);
        buf_ch(line, p, (int)sizeof(line), 'B');
        ag_text(20, 282, line, AG_TEXT);

        p = buf_str(line, 0, (int)sizeof(line), "Cipher Align: ");
        p = buf_u64(line, p, (int)sizeof(line), si->enc_bytes);
        p = buf_str(line, p, (int)sizeof(line), " % ");
        p = buf_u64(line, p, (int)sizeof(line), blk);
        p = buf_str(line, p, (int)sizeof(line), " == 0 (");
        p = buf_str(line, p, (int)sizeof(line), aligned ? "RFC4253 OK" : "BAD");
        buf_ch(line, p, (int)sizeof(line), ')');
        ag_text(20, 297, line, VN_CYAN);

        p = buf_str(line, 0, (int)sizeof(line), "Total Wire: ");
        p = buf_u64(line, p, (int)sizeof(line), si->enc_bytes);
        p = buf_str(line, p, (int)sizeof(line), "B + ");
        p = buf_u64(line, p, (int)sizeof(line), si->mac_bytes);
        p = buf_str(line, p, (int)sizeof(line), "B MAC = ");
        p = buf_u64(line, p, (int)sizeof(line), si->total_wire);
        buf_str(line, p, (int)sizeof(line), " bytes");
        ag_text(20, 314, line, VN_GREEN);
    }

    /* 4. Right Pane: Selected Field Inspector & Raw Hex Dump (x=396, y=52, w=236, h=286) */
    const HdrField *sf = &fields[sel];
    hdr_format_field_live(vn.hdr_layer, sel,
                          sv, (int)sizeof(sv), hv, (int)sizeof(hv),
                          dv, (int)sizeof(dv), bv, (int)sizeof(bv),
                          mn, (int)sizeof(mn));

    ag_panel(396, 52, 236, 286, AG_PANEL, AG_BORDER);

    /* Selected Field Header */
    ag_panel(402, 58, 224, 36, VN_WELL2, sf->color);
    ag_rect(403, 59, 222, 2, sf->color);
    ag_text_clip(408, 64, 212, sf->full_name, 0xffffffu);

    char pos_s[40];
    int pp = buf_str(pos_s, 0, (int)sizeof(pos_s), "Bits ");
    pp = buf_u64(pos_s, pp, (int)sizeof(pos_s), (vu_u64)sf->bit_start);
    pp = buf_str(pos_s, pp, (int)sizeof(pos_s), "..");
    pp = buf_u64(pos_s, pp, (int)sizeof(pos_s), (vu_u64)(sf->bit_start + sf->bit_len - 1));
    pp = buf_str(pos_s, pp, (int)sizeof(pos_s), " (");
    pp = buf_u64(pos_s, pp, (int)sizeof(pos_s), (vu_u64)sf->bit_len);
    pp = buf_str(pos_s, pp, (int)sizeof(pos_s), "b)  Off +");
    buf_u64(pos_s, pp, (int)sizeof(pos_s), (vu_u64)sf->byte_off);
    ag_text_clip(408, 79, 212, pos_s, sf->color);

    /* Live Value Card (y=98..148) */
    ag_panel(402, 98, 224, 50, VN_WELL2, AG_BORDER);
    ag_text(408, 103, "Hex:", AG_MUTED);
    ag_text_clip(434, 103, 74, hv, VN_CYAN);
    ag_text(512, 103, "Dec:", AG_MUTED);
    ag_text_clip(538, 103, 82, dv, AG_TEXT);

    ag_text(408, 117, "Val:", AG_MUTED);
    ag_text_clip(434, 117, 186, mn, sf->color);

    ag_text(408, 131, "Bin:", AG_MUTED);
    ag_text_clip(434, 131, 186, bv, AG_MUTED);

    /* RFC Specification Card (y=152..238) */
    ag_panel(402, 152, 224, 86, VN_WELL2, AG_BORDER);
    ag_text(408, 156, "RFC SPECIFICATION", AG_MUTED);
    ag_rect(403, 166, 222, 1, AG_BORDER);
    vn_draw_wrapped(408, 171, 212, 6, 10, sf->rfc_desc, AG_TEXT);

    /* Raw Header Hex Dump with Selected Field Bytes Highlighted (y=242..332) */
    ag_panel(402, 242, 224, 90, VN_WELL2, AG_BORDER);
    ag_text(408, 246, "RAW BYTES (FIELD HIGHLIGHTED)", AG_MUTED);
    ag_rect(403, 256, 222, 1, AG_BORDER);

    const vu_u8 *raw_buf = (vn.hdr_layer == HDR_IPV4) ? vn.ipv4_hdr :
                           (vn.hdr_layer == HDR_TCP)  ? vn.tcp_hdr  :
                           (vn.hdr_layer == HDR_SSH2) ? vn.ssh2_hdr : vn.eth_frame;
    for (int row = 0; row < 5; ++row) {
        int ry = 261 + row * 13;
        int base_off = (vn.hdr_layer == HDR_ETH && row == 4) ? 60 : (row * 4);
        char off_lbl[8];
        if (vn.hdr_layer == HDR_ETH && row == 4) {
            buf_str(off_lbl, 0, (int)sizeof(off_lbl), "+60:");
        } else {
            int op = buf_ch(off_lbl, 0, (int)sizeof(off_lbl), '+');
            if (base_off < 10) op = buf_ch(off_lbl, op, (int)sizeof(off_lbl), '0');
            op = buf_u64(off_lbl, op, (int)sizeof(off_lbl), (vu_u64)base_off);
            buf_ch(off_lbl, op, (int)sizeof(off_lbl), ':');
        }
        ag_text(408, ry, off_lbl, AG_MUTED);

        for (int b = 0; b < 4; ++b) {
            int bi = base_off + b;
            int lit = (bi >= sf->byte_off && bi < sf->byte_off + sf->byte_len);
            int bx = 438 + b * 24;
            if (lit) {
                ag_rect(bx - 2, ry - 2, 18, 11, ag_blend(VN_WELL2, sf->color, 85));
                ag_frame(bx - 2, ry - 2, 18, 11, sf->color);
            }
            char h2[4];
            buf_hex8(h2, 0, (int)sizeof(h2), raw_buf[bi]);
            ag_text(bx + 1, ry, h2, lit ? 0xffffffu : AG_TEXT);
        }

        /* Mini ASCII preview on right of each 4-byte row */
        for (int b = 0; b < 4; ++b) {
            vu_u8 c = raw_buf[base_off + b];
            char ch = (c >= 32u && c <= 126u) ? (char)c : '.';
            ag_char(544 + b * 7, ry, ch, AG_MUTED, 1);
        }
        /* Highlight 16-bit word tag for IPv4 */
        if (vn.hdr_layer == HDR_IPV4) {
            char wtag[8];
            int wp = buf_ch(wtag, 0, (int)sizeof(wtag), 'W');
            wp = buf_u64(wtag, wp, (int)sizeof(wtag), (vu_u64)(row * 2));
            wp = buf_ch(wtag, wp, (int)sizeof(wtag), '/');
            buf_u64(wtag, wp, (int)sizeof(wtag), (vu_u64)(row * 2 + 1));
            ag_text(582, ry, wtag, AG_BORDER2);
        }
    }
}

/* =========================================================================
 * Master Frame Renderer (returns 1 if Quit button clicked)
 * ========================================================================= */
static int render_frame(int clicked, int mx, int my, unsigned long now_ms) {
    int want_quit = 0;
    ag_clear(AG_BG);

    /* Top Chrome Bar (y=0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x0f1726u, 0x1a2640u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, VN_CYAN);
    ag_text(14, 8, "VibeNet", AG_TEXT);

    /* 3 Interactive Lab Tabs */
    const char *tab_names[3] = { "1:CIDR Lab", "2:Protocols", "3:Headers" };
    const int tab_x[3] = { 66, 162, 260 };
    const int tab_w[3] = { 92, 94, 88 };
    const unsigned tab_c[3] = { VN_CYAN, VN_PURP, VN_GREEN };
    for (int t = 0; t < 3; ++t) {
        if (ag_button(tab_x[t], 3, tab_w[t], 18, tab_names[t],
                      vn.active_tab == t, tab_c[t], clicked, mx, my)) {
            vn.active_tab = t;
            if (t == TAB_PROTO) vn.proto_step_start_ms = now_ms;
        }
    }

    /* Live Contextual Telemetry Pill in Topbar (x=354..456) */
    char badge[24];
    if (vn.active_tab == TAB_CIDR) {
        int bp = buf_ipv4(badge, 0, (int)sizeof(badge), vn.cidr_res.ip);
        bp = buf_ch(badge, bp, (int)sizeof(badge), '/');
        buf_u64(badge, bp, (int)sizeof(badge), (vu_u64)vn.cidr_res.prefix);
        vn_pill(354, 4, 102, 16, badge, VN_WELL2, AG_BORDER, VN_CYAN);
    } else if (vn.active_tab == TAB_PROTO) {
        vn_pill(354, 4, 102, 16, PROTO_SCENARIOS[vn.proto_idx].rfc_tag,
                VN_WELL2, AG_BORDER, PROTO_SCENARIOS[vn.proto_idx].accent);
    } else {
        int ip_ok = (rfc1071_ipv4_calc(vn.ipv4_hdr, 0, (vu_u32 *)0, (vu_u16 *)0) == 0u);
        vn_pill(354, 4, 102, 16,
                (vn.hdr_layer == HDR_IPV4) ? (ip_ok ? "IPv4 CKSUM OK" : "IPv4 BAD SUM") : "RFC 32b VIEW",
                VN_WELL2, AG_BORDER,
                (vn.hdr_layer == HDR_IPV4 && !ip_ok) ? VN_PINK : VN_GREEN);
    }

    /* Export & Quit Buttons */
    if (ag_button(462, 3, 54, 18, "e:Txt", 0, AG_ACCENT, clicked, mx, my)) {
        export_report_txt(now_ms);
    }
    if (ag_button(519, 3, 54, 18, "s:Bmp", 0, AG_OK, clicked, mx, my)) {
        export_screenshot_bmp(now_ms);
    }
    if (ag_button(576, 3, 56, 18, "q:Quit", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
    }

    /* Active Lab Workspace (y=24..341) */
    if (vn.active_tab == TAB_CIDR) {
        render_lab_cidr(clicked, mx, my, now_ms);
    } else if (vn.active_tab == TAB_PROTO) {
        render_lab_proto(clicked, mx, my, now_ms);
    } else {
        render_lab_headers(clicked, mx, my, now_ms);
    }

    /* Bottom Status Bar (y=342..359) */
    ag_rect(0, AG_H - 18, AG_W, 18, 0x0b1019u);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);

    int show_toast = (vn.toast[0] != 0 && now_ms < vn.toast_until_ms);
    if (show_toast) {
        ag_text_clip(8, AG_H - 12, 505, vn.toast, vn.toast_color);
    } else {
        const char *hint = "1-3:Labs  [/]:CIDR  +/-:Octet  Tab:NextOct  e:Txt  s:Bmp  q/Esc:Quit";
        if (vn.active_tab == TAB_PROTO)
            hint = "1-3:Labs  Space:Play/Pause  [/]:Step  Tab:Proto  f:1x/2x  e:Txt  q:Quit";
        else if (vn.active_tab == TAB_HEADER)
            hint = "1-3:Labs  Tab:Layer  [/]:Field  c:Corrupt  v:Recalc  t:Hop  e:Txt  q:Quit";
        ag_text_clip(8, AG_H - 12, 510, hint, AG_MUTED);
    }

    const char *rbadge = "VibeNet 640x360";
    int rw = ag_slen(rbadge) * 6;
    ag_text(AG_W - rw - 8, AG_H - 12, rbadge, AG_TEXT);

    return want_quit;
}

/* =========================================================================
 * Keyboard Input Handler (returns 1 to exit cleanly)
 * ========================================================================= */
static int handle_key(int k, unsigned long now_ms) {
    if (k == 27 || k == 'q' || k == 'Q') return 1;

    if (k == '1') { vn.active_tab = TAB_CIDR; return 0; }
    if (k == '2') { vn.active_tab = TAB_PROTO; vn.proto_step_start_ms = now_ms; return 0; }
    if (k == '3') { vn.active_tab = TAB_HEADER; return 0; }

    if (k == 'e' || k == 'E' || k == 5)  { export_report_txt(now_ms); return 0; }
    if (k == 's' || k == 'S' || k == 19) { export_screenshot_bmp(now_ms); return 0; }

    if (vn.active_tab == TAB_CIDR) {
        if (k == '\t' || k == '.' || k == 'd') {
            vn.sel_oct = (vn.sel_oct + 1) & 3;
        } else if (k == ',' || k == 'a') {
            vn.sel_oct = (vn.sel_oct + 3) & 3;
        } else if (k == '+' || k == '=' || k == 'w' || k == 'k') {
            vn.oct[vn.sel_oct] = (vu_u8)((vn.oct[vn.sel_oct] + 1u) & 0xffu);
            vn_recompute_cidr();
        } else if (k == 'W' || k == 'K') {
            vn.oct[vn.sel_oct] = (vu_u8)((vn.oct[vn.sel_oct] + 10u) & 0xffu);
            vn_recompute_cidr();
        } else if (k == '-' || k == '_' || k == 'x' || k == 'j') {
            vn.oct[vn.sel_oct] = (vu_u8)((vn.oct[vn.sel_oct] + 255u) & 0xffu);
            vn_recompute_cidr();
        } else if (k == 'X' || k == 'J') {
            vn.oct[vn.sel_oct] = (vu_u8)((vn.oct[vn.sel_oct] + 246u) & 0xffu);
            vn_recompute_cidr();
        } else if (k == '[' && vn.cidr > 0) {
            --vn.cidr;
            vn_recompute_cidr();
        } else if (k == ']' && vn.cidr < 32) {
            ++vn.cidr;
            vn_recompute_cidr();
        } else if (k == 'p' || k == 'P') {
            int next_p = 0;
            for (int i = 0; i < 5; ++i) {
                if (vn.oct[0] == CIDR_PRESETS[i].o0 && vn.oct[3] == CIDR_PRESETS[i].o3 &&
                    vn.cidr == CIDR_PRESETS[i].prefix) {
                    next_p = (i + 1) % 5;
                    break;
                }
            }
            vn_load_cidr_preset(next_p);
        } else if (k == 'r' || k == 'R') {
            vn.rng_state = vn.rng_state * 1664525u + 1013904223u + (vu_u32)now_ms;
            vn_set_ip(vn.rng_state);
            vn.cidr = 8 + (int)((vn.rng_state >> 3) % 24u);
            vn_recompute_cidr();
        }
    } else if (vn.active_tab == TAB_PROTO) {
        if (k == ' ') {
            vn.proto_playing ^= 1;
            vn.proto_step_start_ms = now_ms;
        } else if (k == '\t' || k == 'p' || k == 'P') {
            vn_select_proto((vn.proto_idx + 1) % PROTO_COUNT, now_ms);
        } else if (k == '[' || k == ',') {
            vn_jump_step(vn.proto_step - 1, now_ms);
        } else if (k == ']' || k == '.') {
            vn_jump_step(vn.proto_step + 1, now_ms);
        } else if (k == 'r' || k == 'R') {
            vn_jump_step(0, now_ms);
        } else if (k == 'f' || k == 'F') {
            vn.proto_fast ^= 1;
            vn.proto_step_start_ms = now_ms;
        }
    } else if (vn.active_tab == TAB_HEADER) {
        int fc = 0;
        hdr_table_for(vn.hdr_layer, &fc);
        if (k == '\t') {
            vn.hdr_layer = (vn.hdr_layer + 1) % HDR_COUNT;
        } else if (k == '[' || k == ',') {
            vn.hdr_field[vn.hdr_layer] = (vn.hdr_field[vn.hdr_layer] + fc - 1) % fc;
        } else if (k == ']' || k == '.') {
            vn.hdr_field[vn.hdr_layer] = (vn.hdr_field[vn.hdr_layer] + 1) % fc;
        } else if (k == 'c' || k == 'C') {
            if (vn.hdr_layer == HDR_IPV4) {
                vn.ipv4_hdr[3] ^= 0x01u;
                vn_toast("Corrupted IPv4 byte +03 -> Checksum FAIL!", VN_PINK, now_ms);
            } else if (vn.hdr_layer == HDR_ETH) {
                vn.eth_frame[14] ^= 0x80u;
                vn_toast("Corrupted Ethernet payload -> CRC-32 FAIL!", VN_PINK, now_ms);
            } else if (vn.hdr_layer == HDR_TCP) {
                vn.tcp_hdr[15] ^= 0x01u;
                vn_toast("Corrupted TCP window -> Checksum FAIL!", VN_PINK, now_ms);
            }
        } else if (k == 'v' || k == 'V' || k == 'r' || k == 'R') {
            if (vn.hdr_layer == HDR_IPV4) {
                vn_recalc_ipv4_cksum();
                vn_toast("RFC 1071 IPv4 checksum verified OK!", VN_GREEN, now_ms);
            } else if (vn.hdr_layer == HDR_ETH) {
                vn_recalc_eth_fcs();
                vn_toast("IEEE 802.3 CRC-32 FCS repaired!", VN_GREEN, now_ms);
            } else if (vn.hdr_layer == HDR_TCP) {
                vn_recalc_tcp_cksum();
                vn_toast("TCP Pseudo-Header checksum repaired!", VN_GREEN, now_ms);
            }
        } else if (k == 't' || k == 'T') {
            if (vn.hdr_layer == HDR_IPV4) {
                vn.ipv4_hdr[8] = (vn.ipv4_hdr[8] > 1u) ? (vu_u8)(vn.ipv4_hdr[8] - 1u) : 64u;
                vn_toast("TTL decremented (router hop)!", VN_AMBER, now_ms);
            } else if (vn.hdr_layer == HDR_ETH) {
                vn_load_eth_preset((vn.eth_type_preset + 1) % 3);
            } else if (vn.hdr_layer == HDR_TCP) {
                vn.tcp_hdr[13] ^= 0x02u;
                vn_recalc_tcp_cksum();
            } else {
                vn_load_ssh2_preset((vn.ssh2_msg_preset + 1) % 3);
            }
        } else if (k == 'p' || k == 'P') {
            if (vn.hdr_layer == HDR_IPV4) vn_load_ipv4_preset(vn.ipv4_preset ^ 1);
            else if (vn.hdr_layer == HDR_SSH2) vn_load_ssh2_preset((vn.ssh2_msg_preset + 1) % 3);
            else if (vn.hdr_layer == HDR_ETH) vn_load_eth_preset((vn.eth_type_preset + 1) % 3);
        }
    }
    return 0;
}

/* =========================================================================
 * Default Init, Usage & Comprehensive --self-test
 * ========================================================================= */
static void init_default_state(unsigned long now_ms) {
    vu_memset(&vn, 0, sizeof(vn));
    vn.active_tab = TAB_CIDR;
    vn.dirty = 1;
    vn.sel_oct = 3;
    vn.rng_state = 0x56494245u;

    /* Lab 1 default: QEMU 10.0.2.15/24 */
    vn_load_cidr_preset(0);

    /* Lab 2 default: TCP Handshake playing live */
    vn.proto_idx = PROTO_TCP;
    vn.proto_step = 0;
    vn.proto_playing = 1;
    vn.proto_fast = 0;
    vn.proto_step_start_ms = now_ms;
    vn.proto_anim_pct = 0;

    /* Lab 3 default: IPv4 Header (RFC 1071 0xB861 vector), checksum field selected */
    vn.hdr_layer = HDR_IPV4;
    vn.hdr_field[HDR_ETH]  = 4;  /* EtherType */
    vn.hdr_field[HDR_IPV4] = 10; /* Header Checksum */
    vn.hdr_field[HDR_TCP]  = 6;  /* Flags */
    vn.hdr_field[HDR_SSH2] = 0;  /* Packet Length */
    vn_load_eth_preset(0);
    vn_load_ipv4_preset(0);
    vn_load_tcp_default();
    vn_load_ssh2_preset(2); /* CHANNEL_DATA post-NEWKEYS */
}

static void print_usage(void) {
    vibe_print(
        "VibeNet - Interactive Networking & Protocol Visual Lab (640x360)\n"
        "Usage: vibenet [options]\n"
        "  (no args)     Launch 640x360 interactive networking studio\n"
        "  --self-test   Verify CIDR math (10.0.2.15/24, 192.168.10.77/26) &\n"
        "                RFC 1071 IPv4 checksum; export /home/user/vibenet-test.bmp\n"
        "                and exit 0\n"
        "  --help, -h    Show this help message\n"
        "\n"
        "Interactive Labs & Shortcuts:\n"
        "  1: IPv4 CIDR Subnet Calculator & 32-Bit Binary Bit Visualizer\n"
        "  2: Animated Protocol Sequence Lab (TCP, VibeOS SSH-2, TLS 1.2, DHCP)\n"
        "  3: Ethernet II / IPv4 / TCP / SSH-2 Header Bit-Layout Inspector\n"
        "  e: Export /home/user/vibenet.txt   s: Export /home/user/vibenet.bmp\n"
        "  q / Esc: Exit cleanly\n"
    );
}

static int run_self_test(void) {
    if (vn_alloc_buffers() < 0) {
        vibe_print("vibenet: FAIL (vibe_alloc)\n");
        return 1;
    }

    init_default_state(0ul);

    /* 1. Verify exact CIDR math for 10.0.2.15/24 (QEMU SLIRP) */
    CidrResult r;
    cidr_compute(0x0a00020fu, 24, &r);
    if (r.network != 0x0a000200u ||
        r.broadcast != 0x0a0002ffu ||
        r.mask != 0xffffff00u ||
        r.wildcard != 0x000000ffu ||
        r.first_host != 0x0a000201u ||
        r.last_host != 0x0a0002feu ||
        r.total_addrs != 256ULL ||
        r.usable_hosts != 254ULL ||
        r.ip_class != 'A') {
        vibe_print("vibenet: FAIL (CIDR 10.0.2.15/24 mismatch)\n");
        return 1;
    }

    /* 2. Verify exact CIDR math for 192.168.10.77/26 */
    cidr_compute(0xc0a80a4du, 26, &r);
    if (r.network != 0xc0a80a40u ||
        r.broadcast != 0xc0a80a7fu ||
        r.mask != 0xffffffc0u ||
        r.wildcard != 0x0000003fu ||
        r.first_host != 0xc0a80a41u ||
        r.last_host != 0xc0a80a7eu ||
        r.total_addrs != 64ULL ||
        r.usable_hosts != 62ULL ||
        r.ip_class != 'C') {
        vibe_print("vibenet: FAIL (CIDR 192.168.10.77/26 mismatch)\n");
        return 1;
    }

    /* 3. Verify CIDR edge cases: /27, /0 (64-bit), /31 (RFC 3021), /32 (host) */
    cidr_compute(0x0a0a0563u, 27, &r); /* 10.10.5.99/27 */
    if (r.network != 0x0a0a0560u || r.broadcast != 0x0a0a057fu || r.usable_hosts != 30ULL) {
        vibe_print("vibenet: FAIL (CIDR 10.10.5.99/27 mismatch)\n");
        return 1;
    }
    cidr_compute(0x00000000u, 0, &r);
    if (r.mask != 0u || r.wildcard != 0xffffffffu || r.total_addrs != 4294967296ULL ||
        r.usable_hosts != 4294967294ULL) {
        vibe_print("vibenet: FAIL (CIDR /0 mismatch)\n");
        return 1;
    }
    cidr_compute(0x0a000001u, 31, &r);
    if (!r.is_rfc3021 || r.usable_hosts != 2ULL || r.first_host != 0x0a000000u ||
        r.last_host != 0x0a000001u) {
        vibe_print("vibenet: FAIL (CIDR /31 RFC3021 mismatch)\n");
        return 1;
    }
    cidr_compute(0x0a00020fu, 32, &r);
    if (!r.is_host_route || r.usable_hosts != 1ULL || r.first_host != 0x0a00020fu) {
        vibe_print("vibenet: FAIL (CIDR /32 mismatch)\n");
        return 1;
    }

    /* 4. Verify RFC 1071 IPv4 Header Checksum exact vector (0xB861) + corruption check */
    vu_u8 ip_vec[20] = {
        0x45, 0x00, 0x00, 0x73,
        0x00, 0x00, 0x40, 0x00,
        0x40, 0x11, 0x00, 0x00,
        0xc0, 0xa8, 0x00, 0x01,
        0xc0, 0xa8, 0x00, 0xc7
    };
    vu_u32 raw_sum = 0u;
    vu_u16 fold = 0u;
    vu_u16 cksum = rfc1071_ipv4_calc(ip_vec, 1, &raw_sum, &fold);
    if (cksum != 0xb861u || raw_sum != 0x0002479cu || fold != 0x479eu) {
        vibe_print("vibenet: FAIL (RFC 1071 IPv4 checksum != 0xB861)\n");
        return 1;
    }
    wr_be16(ip_vec + 10, cksum);
    if (rfc1071_ipv4_calc(ip_vec, 0, (vu_u32 *)0, (vu_u16 *)0) != 0u) {
        vibe_print("vibenet: FAIL (RFC 1071 verify pass check)\n");
        return 1;
    }
    ip_vec[8] ^= 0x01u; /* flip 1 bit in TTL */
    if (rfc1071_ipv4_calc(ip_vec, 0, (vu_u32 *)0, (vu_u16 *)0) == 0u) {
        vibe_print("vibenet: FAIL (RFC 1071 corruption detection)\n");
        return 1;
    }

    /* 5. Verify TCP Pseudo-Header Checksum, Ethernet CRC-32, and SSH-2 Framing */
    if (rfc1071_tcp_calc(vn.tcp_src_ip, vn.tcp_dst_ip, vn.tcp_hdr, 20, 0) != 0u) {
        vibe_print("vibenet: FAIL (TCP pseudo-header checksum)\n");
        return 1;
    }
    if (rd_le32(vn.eth_frame + 60) != vu_crc32_update(0u, vn.eth_frame, 60u)) {
        vibe_print("vibenet: FAIL (Ethernet CRC-32 FCS)\n");
        return 1;
    }
    Ssh2FrameInfo si;
    ssh2_calc_framing(94u, 73u, 1, &si);
    if ((si.enc_bytes % 16u) != 0u || si.pad_len < 4u || si.mac_bytes != 32u ||
        si.total_wire != si.enc_bytes + 32u) {
        vibe_print("vibenet: FAIL (SSH-2 AES-128-CTR alignment)\n");
        return 1;
    }

    /* 6. Render all 3 labs offscreen (verify zero crash) and export test BMP */
    vn.active_tab = TAB_PROTO;
    render_frame(0, -1, -1, 500ul);
    vn.active_tab = TAB_HEADER;
    render_frame(0, -1, -1, 500ul);
    vn.active_tab = TAB_CIDR;
    render_frame(0, -1, -1, 500ul);

    const char *test_bmp = "/home/user/vibenet-test.bmp";
    long saved = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (saved == -VIBE_EEXIST) {
        saved = vibe_file_size(test_bmp);
    }
    if (saved <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
        vibe_print("vibenet: FAIL (save bmp)\n");
        return 1;
    }

    vibe_print("vibenet: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */
int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibenet: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (vn_alloc_buffers() < 0) {
        vibe_print("vibenet: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibenet: failed to open 640x360 canvas\n");
        return 1;
    }

    unsigned long start_ms = (unsigned long)vibe_clock_ms();
    init_default_state(start_ms);

    int running = 1;
    int had_toast = 0;

    while (running) {
        unsigned long now_ms = (unsigned long)vibe_clock_ms();

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (handle_key((int)k, now_ms)) { running = 0; break; }
            vn.dirty = 1;
        }
        if (!running) break;

        /* Process next mouse click */
        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            vn.dirty = 1;
        }

        /* Advance live animated packet glide in Lab 2 */
        if (vn.active_tab == TAB_PROTO) {
            unsigned long step_ms = vn.proto_fast ? 950ul : 1850ul;
            unsigned long fly_ms  = vn.proto_fast ? 700ul : 1350ul;
            unsigned long elapsed = now_ms - vn.proto_step_start_ms;
            if (vn.proto_playing) {
                if (elapsed >= step_ms) {
                    const ProtoScenario *sc = &PROTO_SCENARIOS[vn.proto_idx];
                    vn.proto_step = (vn.proto_step + 1) % sc->step_count;
                    vn.proto_step_start_ms = now_ms;
                    vn.proto_anim_pct = 0;
                } else {
                    int pct = (elapsed >= fly_ms) ? 100 : (int)((elapsed * 100ul) / fly_ms);
                    vn.proto_anim_pct = ag_clamp(pct, 0, 100);
                }
                vn.dirty = 1;
            } else if (vn.proto_anim_pct < 100) {
                /* Even when paused, finish gliding the clicked packet cleanly */
                int pct = (elapsed >= 600ul) ? 100 : (int)((elapsed * 100ul) / 600ul);
                if (pct != vn.proto_anim_pct) {
                    vn.proto_anim_pct = ag_clamp(pct, 0, 100);
                    vn.dirty = 1;
                }
            }
        }

        /* Toast expiry refresh */
        int cur_toast = (vn.toast[0] != 0 && now_ms < vn.toast_until_ms);
        if (cur_toast != had_toast) {
            had_toast = cur_toast;
            vn.dirty = 1;
        }

        if (vn.dirty || clicked) {
            int want_quit = render_frame(clicked, mx, my, now_ms);
            if (want_quit) break;
            if (clicked) {
                /* Re-render post-click state cleanly so updated widgets appear immediately */
                render_frame(0, -1, -1, now_ms);
            }
            vn.dirty = 0;
            if (ag_present() < 0) break;
        }

        vibe_sleep(25);
    }

    return 0;
}
