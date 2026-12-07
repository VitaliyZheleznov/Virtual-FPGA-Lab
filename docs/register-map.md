# vf-pcie register map

Source of truth: [`hw/vf_pcie_hw.h`](../hw/vf_pcie_hw.h).

PCI ID `1234:2026`, class "other". One MSI vector. BAR0: 4 KiB MMIO,
32-bit accesses only, little-endian.

| Offset | Name           | Access | Description                                   |
|--------|----------------|--------|-----------------------------------------------|
| 0x000  | VERSION        | RO     | `0x00010000`                                  |
| 0x004  | SCRATCH        | RW     | Free scratch register (liveness check)        |
| 0x100  | RING_BASE_LO   | RW     | Descriptor ring DMA address, bits 31:0        |
| 0x104  | RING_BASE_HI   | RW     | Descriptor ring DMA address, bits 63:32       |
| 0x108  | RING_SIZE      | RW     | Entries in the ring; must be 8                |
| 0x10C  | RING_TAIL      | RW     | Producer index (driver). Write = doorbell     |
| 0x110  | RING_HEAD      | RO     | Consumer index (device)                       |
| 0x114  | IRQ_STATUS     | RW1C   | bit 0 `DMA_DONE`                              |
| 0x118  | CONTROL        | WO     | bit 0 `STOP`, bit 1 `RESET` (only if STOPPED) |
| 0x11C  | DMA_STATE      | RO     | 0 IDLE, 1 RUNNING, 2 STOPPED                  |

## Descriptor (32 bytes, little-endian)

| Offset | Size | Field         | Notes                                     |
|--------|------|---------------|-------------------------------------------|
| 0      | 8    | host_addr     | DMA address of the host buffer            |
| 8      | 4    | device_offset | Offset in 4 KiB device memory             |
| 12     | 4    | length        | Bytes; `offset + length <= 4096`          |
| 16     | 4    | flags         | 0 TO_DEVICE, 1 FROM_DEVICE                |
| 20     | 4    | status        | 0 PENDING, 1 DONE, 2 ERROR (device writes)|
| 24     | 4    | request_id    | Opaque, set by the driver                 |
| 28     | 4    | reserved      |                                           |

## Flow

1. Driver writes descriptors at `RING_TAIL`, `dma_wmb()`, advances `RING_TAIL`.
2. Device processes entries `RING_HEAD..RING_TAIL`, writes `status = DONE`,
   advances `RING_HEAD`.
3. Device sets `IRQ_STATUS.DMA_DONE` and raises MSI; driver clears it with RW1C.
