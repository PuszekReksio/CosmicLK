#ifndef __CUST_KEY_H__
#define __CUST_KEY_H__

#ifndef USE_DTB_NO_DWS
#include <cust_kpd.h>
#else
extern struct keypad_dts_data kpd_dts_data;
#define MT65XX_FACTORY_KEY    (kpd_dts_data.kpd_hw_factory_key)
#define MTK_PMIC_PWR_KEY      (kpd_dts_data.kpd_hw_pwrkey)
#define MTK_PMIC_RST_KEY      (kpd_dts_data.kpd_hw_rstkey)
#endif

#define MT65XX_META_KEY		42	/* KEY_2 */
#define MT_CAMERA_KEY 		9

/*
 * Motorola Moto E22 / borag (XT2239, MT6765) key layout.
 *
 * Stock DTBO entry 0 (dtbo.img has a single entry, id = 0) sets:
 *
 *   mediatek,kpd-hw-pwrkey         = 8   PMIC power key
 *   mediatek,kpd-hw-rstkey         = 17  PMIC home key -> KEY_VOLUMEUP
 *   mediatek,kpd-hw-recovery-key   = 17  VOLUMEUP
 *   mediatek,kpd-hw-factory-key    = 1   VOLUMEDOWN
 *   mediatek,kpd-hw-init-map[0]    = 583 (assistant key, matrix bit 0)
 *   mediatek,kpd-hw-init-map[1]    = 114 (KEY_VOLUMEDOWN, matrix bit 1)
 *
 * The Borag DWS describes the same matrix: row 0 is
 * "GOOGLE, VOLUMEDOWN, ..." and the PMIC home key is VOLUMEUP.
 *
 * So: VOLUME UP enters and navigates the boot menu, VOLUME DOWN confirms.
 */
#define MT65XX_BOOT_MENU_KEY       17     /* VOLUME UP / PMIC home key */
#define MT65XX_MENU_SELECT_KEY     MT65XX_BOOT_MENU_KEY
#define MT65XX_MENU_OK_KEY         1      /* VOLUME DOWN (kpd matrix bit 1) */

/* Stock recovery key: VOLUME UP (mediatek,kpd-hw-recovery-key = 17). */
#define MT65XX_RECOVERY_KEY        (kpd_dts_data.kpd_hw_recovery_key)

#endif /* __CUST_KEY_H__ */
