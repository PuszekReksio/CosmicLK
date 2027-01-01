# CosmicLK build config for Motorola Moto E22 / borag (XT2239, MT6765).
#
# Borag is an A/B Android 12 device whose stock boot.img carries the
# recovery ramdisk (first_stage_ramdisk) - i.e. recovery-as-boot.
# Hardware facts were taken from the Motorola kernel source branch
# (MotorolaMobilityLLC/kernel-mtk, S-12-release-SOWS) and the stock images:
#   - panel:  ontim_icnl9911c_hdplus_dsi_vdo_dj / _boe (ICNL9911C) or
#             ontim_ft8006s_hdplus_dsi_vdo_jz (FT8006S), 720x1600, 90 Hz,
#             detected at boot
#   - touch:  in the panel chip, on SPI2, reset GPIO174, IRQ GPIO0
#   - bias:   NT50358A on I2C6 (0x3E), ENP GPIO172, ENN GPIO173
#   - DTBO:   single entry, id 0 (dtbo.img has one dt_table_entry)

LOCAL_DIR := $(GET_LOCAL_DIR)
TARGET := borag
MODULES += app/mt_boot \
           dev/lcm

# Borag LK main DTB (borag main FDT from the stock boot image, wrapped in
# the MTK lk_main_dtb partition header).
LK_MAIN_DTB := $(LK_TOP_DIR)/main_dtb_header.borag.bin

MTK_EMMC_SUPPORT = yes
MTK_MMC_COMBO_DRV = yes
MTK_EMMC_SUPPORT_OTP = yes
MTK_SMI_SUPPORT = yes
MTK_KERNEL_POWER_OFF_CHARGING = yes
DEFINES += MTK_NEW_COMBO_EMMC_SUPPORT
DEFINES += MTK_GPT_SCHEME_SUPPORT

MTK_CHARGER_NEW_ARCH := yes
MTK_PUMP_EXPRESS_PLUS_SUPPORT := yes
MTK_MT6370_PMU_CHARGER_SUPPORT := yes
MTK_MT6370_PMU_BLED_SUPPORT := yes
MTK_CHARGER_INTERFACE := yes

# LCM Configuration
MTK_LCM_PHYSICAL_ROTATION = 0
CUSTOM_LK_LCM = "ontim_icnl9911c_hdplus_dsi_vdo_dj ontim_icnl9911c_hdplus_dsi_vdo_boe ontim_ft8006s_hdplus_dsi_vdo_jz"
DEFINES += ONTIM_ICNL9911C_HDPLUS_DSI_VDO_DJ
DEFINES += ONTIM_ICNL9911C_HDPLUS_DSI_VDO_BOE
DEFINES += MTK_ROUND_CORNER_SUPPORT

# Touch (Chipone ICNL9911C on SPI2) support for the boot menu.
MTK_TPD_SUPPORT = yes

# Borag touch is wired to SPI2 (0x11012000), not I2C.
MTK_SPI_SUPPORT = yes

# Select the Chipone SPI transport instead of the Himax HX83102D one.
MTK_TPD_CHIPONE = yes

# Boot Logo (720x1600)
BOOT_LOGO := hdplus1600

# Backlight: ICNL9911C takes an 8-bit value in DCS 0x51 (0..255).
# The stock init table programs 0xFF as maximum; the
# generic LED API only knows 0..255, so mt65xx_backlight_on() programs the
# full value through the LCM callback instead.
DEFINES += NOVALK_BACKLIGHT_DBV_MAX=255

# Debug
DEBUG := 2
DEFINES += WITH_DEBUG_UART=1

# USB
CUSTOM_LK_USB_UNIQUE_SERIAL=yes
DEFINES += SERIAL_NUM_FROM_BARCODE=1

# SCP/SSPM
MTK_TINYSYS_SCP_SUPPORT = yes
MTK_TINYSYS_SSPM_SUPPORT = yes

# Modem Config
MTK_PROTOCOL1_RAT_CONFIG = C/Lf/Lt/W/T/G

# from stock
SYSTEM_AS_ROOT = no
MTK_DTBO_FEATURE = yes
MTK_APPENDED_DTB_SUPPORT = no
MTK_BACKLIGHT_SMOOTH_SUPPORT = yes
MTK_LCM_DEVICE_TREE_SUPPORT = no
MTK_DISPLAY_CUTOUT_POLICY = 0

# ============================================================
# Stock security / verified boot / AVB
# ============================================================
# Keep the same stock-LK security/AVB flow that works on the MT6765
# family: sec_policy, set_boot_info_to_rpmb and the Keymaster RPMB
# boot-info path stay enabled.  An unlocked device reports orange.
MTK_VERIFIED_BOOT_SUPPORT = yes
MTK_AVB20_SUPPORT := yes
MTK_SECURITY_SW_SUPPORT = yes
MTK_BUILD_DEFAULT_UNLOCK := no
MTK_DM_VERITY_OFF = no

MTK_SEC_FASTBOOT_UNLOCK_SUPPORT := yes
MTK_SEC_USBDL = no
MTK_SECURITY_ANTI_ROLLBACK = no
MTK_EFUSE_WRITER_SUPPORT = no
MTK_SMC_ID_MGMT = yes
MTK_GOOGLE_TRUSTY_SUPPORT = no
SPM_FW_USE_PARTITION = yes

# Borag is A/B: boot_a/boot_b, dtbo_a/dtbo_b, lk_a/lk_b.  Enabling the
# A/B updater also defines RECOVERY_AS_BOOT (stock boot.img ramdisk has
# first_stage_ramdisk/recovery layout).
MTK_AB_OTA_UPDATER = yes

# Other
DEVELOP_STAGE = SB
MTK_LK_ENABLE_DCM = yes
MTK_MT22_MODE := H1
MTK_ENABLE_GENIEZONE = yes
DEFINES += NO_POWER_OFF=y

# On-screen touch diagnostics in the boot menu; set to 1 for bring-up.
DEFINES += NOVALK_TOUCH_DIAG=0

# Production hides Logs/Wi-Fi/INSPECT and OEM debug commands; set to 1 to expose.
NOVALK_DEBUG ?= 0
DEFINES += NOVALK_DEBUG=$(NOVALK_DEBUG)
DEFINES += NOVALK_UNDERVOLTAGE_GUARD

# key
MT6765_USE_FCHR_ENB_KEY = yes
# Holding VOLUME DOWN at power-on enters fastboot (not factory mode).
DEFINES += BORAG_VOLDN_FASTBOOT
