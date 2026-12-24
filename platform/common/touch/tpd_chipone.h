#ifndef __TPD_CHIPONE_H
#define __TPD_CHIPONE_H

#include <platform/mt_typedefs.h>
#include <dev/tpd.h>

/*
 * Chipone ICNL9911C (TDDI) SPI transport for LK, Motorola Moto E22 / borag.
 * Protocol from the Motorola kernel driver (drivers/input/touchscreen/
 * mediatek/chipone-tddi).
 */

int chipone_spi_tpd_probe(u32 *product_id);
int chipone_spi_tpd_load_firmware(void);
/* 1: finger down at *x,*y; 0: no finger; -1: read error */
int chipone_spi_tpd_read_event(int *x, int *y);
int chipone_spi_tpd_dump_raw(u8 *buf, u32 len);
int chipone_spi_tpd_reg_read(u16 reg, u8 *buf, u32 len);
int chipone_spi_tpd_reg_write(u16 reg, const u8 *buf, u32 len);
int chipone_spi_tpd_tcs_read(u16 cmd, u8 *data, u32 len, int one_cs);
void chipone_spi_tpd_tcs_status(u8 *ecode, u16 *cmd_recv,
				u16 *crc_recv, u16 *crc_calc);

extern struct tpd_diag g_tpd_diag;

#endif /* __TPD_CHIPONE_H */
