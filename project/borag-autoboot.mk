# Borag autoboot variant: same hardware/config as borag, but without
# kernel power-off charging (KPOC). For units whose physical buttons
# (flex) are failing: plugging the charger boots straight through
# instead of landing in off-mode charging, and the undervoltage
# guard suspends its screen instead of ever shutting down (one tap
# or a charger insertion wakes it).
include project/borag.mk

MTK_KERNEL_POWER_OFF_CHARGING :=
DEFINES := $(filter-out MTK_KERNEL_POWER_OFF_CHARGING,$(DEFINES))
DEFINES += NOVALK_AUTOBOOT_NO_KPOC
