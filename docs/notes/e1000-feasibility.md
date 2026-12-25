# E1000.386: is a driver for Intel's gigabit cards feasible?

2026-12-25. **Yes**, as a third chip part beside `ne2000.c` and `rtl8139.c`
(ARCHITECTURE.md 12.41, 12.49): about as large as `rtl8139.c` (some 300
lines), nothing new needed in NDIS.386 or the VMM.

## Tried

A throwaway driver (`card.c`, `pci.c` and a chip part that only starts the
card and sends one frame), on w16 under QEMU, with `e1000` (82540EM, 8086:100E)
and `e1000e` (82574L, 8086:10D3). The same on both:

| Question | Result |
|---|---|
| Registers in memory above the machine's (BAR0, FEBC0000h, 128 KB) | NdisMapIoSpace maps them; reads and writes work |
| Reset, link | reset done, link up |
| Its address | from the EEPROM on the 82540EM; RAL/RAH hold it after reset on both |
| Descriptors and frames in memory from NdisAllocateSharedMemory | a frame sent, descriptor written back in under 1 ms, the frame right on the wire |
| Interrupt (IRQ 11, shared, from PCI) | came once, cause "descriptor written back", quiet after IMC |

## Different from the RTL8139

- **Receiving** is a ring of descriptors, each with a buffer of 2 KB, not one
  ring of bytes. 32 of them: 64 KB in one piece below 16 MB, or single pages.
  Not tried yet.
- **EEPROM:** the 82574L has the read register's address and "done" bits
  elsewhere than the 82540EM. Reading RAL/RAH after reset avoids it.
- **Groups:** a table of 4096 bits with another hash than the NE2000's and
  RTL8139's: `chip_filter` needs the addresses, not the 64-bit hash.
- **Reading ICR clears it:** the cause must be kept from `chip_isr` for
  `chip_work`.

## Which cards

- **First step:** 82540, 82545, 82546, 82541, 82547 (PCI and PCI-X, "e1000")
  and QEMU's, VirtualBox's and VMware's. One set of registers, small
  differences in EEPROM and PHY.
- **82574L** next: nearly the same with old-style descriptors.
- **Not:** chips in Intel chipsets (82566 on, I217 to I219): their PHY is
  shared with firmware and differs in each generation.

## Risks

- **Real cards:** link and PHY set-up are where they differ, and QEMU does not
  show it. The 82541 and 82547 are known for it. This needs a real card to try.
- **Caching:** the VMM maps registers without the page's cache-disable bit and
  relies on the BIOS's MTRRs. Right on PCs since the Pentium Pro; better to
  set PCD in `_MapPhysToLinear` for memory that is not RAM.
- **Speed:** each frame is copied, and there is one interrupt per batch. It
  will work at 1 Gbit/s, not fill it.
