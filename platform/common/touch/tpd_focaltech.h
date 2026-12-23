#ifndef __TPD_FOCALTECH_H
#define __TPD_FOCALTECH_H

#include <platform/mt_typedefs.h>

/*
 * FocalTech FT8006S-AN SPI transport for LK (Motorola Moto E22 / borag).
 *
 * Protocol taken from the Motorola FocalTech kernel driver
 * (focaltech_spi.c / focaltech_core.c, FT8006S-AN configuration):
 *
 *   SPI mode 0, MSB first, 9.6 MHz, SPI2 (0x11012000, CS0)
 *   (kernel focaltech_spi.c uses SPI_MODE_0)
 *   write frame: [addr, 0x00, len_hi, len_lo, 3 dummy, data...]
 *   read frame : [addr, 0xA0, len_hi, len_lo, 3 dummy, payload..., crc_lo, crc_hi]
 *   status byte: rx[3] & 0xA0 must be 0
 *   payload CRC: Kermit (poly 0x8408, init 0xffff), little endian
 *
 *   probe: write {0x55, 0xAA}, wait 12 ms, read 2 ID bytes from 0x90
 *          (FTS_CMD_READ_ID_LEN_INCELL = 1 because FT8006S_AN is incell)
 *          FW id 0xF0 0xC6, boot/ROM id 0xF0 0xD6
 *   touch: read 62 bytes from register 0x01:
 *          buf[1] bits 7..4 = event type (0 = default), bits 3..0 = fingers
 *          point i at base = 6*i + 2:
 *            base+0: E_XH (bits 7..6 event, bits 3..0 X high)
 *            base+1: XL
 *            base+2: ID_YH (bits 7..4 id, bits 3..0 Y high)
 *            base+3: YL
 *            base+4: pressure, base+5: area
 */

int focaltech_spi_tpd_probe(u32 *product_id);
int focaltech_spi_tpd_read_event(int *x, int *y);
u32 focaltech_spi_tpd_product_id(void);

#include <dev/tpd.h>
extern struct tpd_diag g_tpd_diag;

#endif /* __TPD_FOCALTECH_H */
