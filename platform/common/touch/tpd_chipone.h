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
/* 1: finger down at *x,*y; 0: no finger; -1: read error */
int chipone_spi_tpd_read_event(int *x, int *y);

extern struct tpd_diag g_tpd_diag;

#endif /* __TPD_CHIPONE_H */
