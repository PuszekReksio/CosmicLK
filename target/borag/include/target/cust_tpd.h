#ifndef __CUST_TPD_H__
#define __CUST_TPD_H__

/*
 * CosmicLK touch panel configuration for Motorola Moto E22 / borag
 * (XT2239, MT6765).
 *
 * This unit uses a Chipone ICNL9911C (TDDI) touch controller wired to SPI2
 * (0x11012000, chip select 0).  The stock kernel DTS (borag.dts plus
 * cust_ontim_mt6765_touch_90hz.dtsi / stock DTBO entry 0) gives:
 *
 *   spi_touch@0 compatible = "mtk,tddi-ilitek", "chipone-tddi",
 *                            "focaltech,fts"
 *   spi-max-frequency = <9600000>
 *   SPI2 pads: GPIO17 = SPI2_MO, GPIO18 = SPI2_CLK,
 *              GPIO19 = SPI2_MI, GPIO20 = SPI2_CSB (function 2)
 *   reset-gpio = GPIO174 (GPIO_CTP_RST_PIN, active low pulse)
 *   irq-gpio   = GPIO0   (GPIO_CTP_EINT_PIN, falling edge)
 *   tpd-resolution = <720 1600>
 *   tpd-max-touch-num = <10>
 *
 * The controller has no flash.  On a normal boot it already runs the
 * calibrated firmware loaded by the preloader/LCM init (which pulses
 * LCM_TP_RST_GPIO), so LK attaches to it without uploading anything;
 * uploading a firmware image here would overwrite that calibration.
 * The transport is implemented in platform/common/touch/tpd_chipone_spi.c.
 */

#define TPD_PANEL_WIDTH       720
#define TPD_PANEL_HEIGHT      1600

/* Fallback probe parameters (-1 = scan every bus / do not drive reset). */
#define TPD_I2C_BUS_DEFAULT   (-1)
#define TPD_I2C_ADDR_DEFAULT  0x48
#define TPD_RST_GPIO_DEFAULT  (-1)

/* Optional coordinate fixups, in case the panel reports swapped axes. */
#define TPD_SWAP_XY           0
#define TPD_INVERT_X          0
#define TPD_INVERT_Y          0

/*
 * No coordinate offset is needed when the ICNL9911C runs its factory
 * calibrated firmware: raw X and Y match the 720x1600 framebuffer.
 * Uploading a mismatched firmware image to SRAM shifted Y cyclically by
 * -294 px, which led to an earlier +294 workaround; with the correct
 * firmware running that workaround only shifts valid touches off target.
 * FocalTech panels report native coordinates as well.
 * Recalibrate with `fastboot oem touch-wizard`.
 */
#define TPD_X_OFFSET          0
#define TPD_X_WRAP            1
#define TPD_Y_SCALE_NUM       1
#define TPD_Y_SCALE_DEN       1
#define TPD_Y_OFFSET          0
#define TPD_Y_WRAP            1

#endif /* __CUST_TPD_H__ */
