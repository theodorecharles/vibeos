#ifndef VIBEOS_PCI_H
#define VIBEOS_PCI_H

/* BIOS assigns bus numbers and BARs. Config mechanism 1, called from
 * initialization on the single boot CPU (no IRQ handler uses cfg ports). */
static inline unsigned pci_read32(unsigned bdf, unsigned offset)
{
    unsigned value, address = 0x80000000u | (bdf << 8) | (offset & 0xfcu);
    __asm__ volatile ("outl %0, %w1" : : "a"(address), "Nd"(0xcf8));
    __asm__ volatile ("inl %w1, %0" : "=a"(value) : "Nd"(0xcfc));
    return value;
}

static inline void pci_enable(unsigned bdf, unsigned short bits)
{
    unsigned short command = (unsigned short)pci_read32(bdf, 4) | bits;
    /* Write only command: status in the upper half contains W1C flags. */
    __asm__ volatile ("outw %0, %w1" : : "a"(command), "Nd"(0xcfc));
}

static inline int pci_find_device(int (*match)(unsigned id, unsigned class_subclass))
{
    unsigned char buses[256] = {1};
    for (unsigned bus = 0; bus < 256; bus++) {
        if (!buses[bus]) continue;
        for (unsigned slot = 0; slot < 32; slot++) {
            unsigned first = bus * 256 + slot * 8;
            if ((pci_read32(first, 0) & 0xffff) == 0xffff) continue;
            unsigned functions = pci_read32(first, 12) & 0x00800000 ? 8 : 1;
            for (unsigned f = 0; f < functions; f++) {
                unsigned bdf = first + f, id = pci_read32(bdf, 0);
                if ((id & 0xffff) == 0xffff) continue;
                unsigned class_subclass = pci_read32(bdf, 8) >> 16;
                if (match(id, class_subclass)) return (int)bdf;
                if (class_subclass == 0x0604)
                    buses[(pci_read32(bdf, 24) >> 8) & 255] = 1;
            }
        }
    }
    return -1;
}
#endif
