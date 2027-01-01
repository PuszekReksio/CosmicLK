# Borag autoboot variant: same hardware/config as borag, but without
# kernel power-off charging (KPOC). Plugging the charger powers the
# phone on straight into the CosmicLK boot menu instead of landing in
# off-mode charging. The menu is NOT skipped: the user sees it and
# picks Normal Boot (or Recovery/Fastboot) as usual.
include project/borag.mk

MTK_KERNEL_POWER_OFF_CHARGING :=
DEFINES := $(filter-out MTK_KERNEL_POWER_OFF_CHARGING,$(DEFINES))
