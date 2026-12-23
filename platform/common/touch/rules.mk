LOCAL_DIR := $(GET_LOCAL_DIR)

INCLUDES += \
	-I$(LK_TOP_DIR)/include \
	-I$(LK_TOP_DIR)/platform/$(PLATFORM)/include \
	-I$(LK_TOP_DIR)/platform/common/include

OBJS += \
	$(LOCAL_DIR)/tpd.o

# SPI transports.  Both need the generic MTK SPI controller from
# platform/common/spi.
ifeq ($(MTK_TPD_CHIPONE),yes)
DEFINES += MTK_TPD_CHIPONE
OBJS += \
	$(LOCAL_DIR)/tpd_chipone_spi.o \
	$(LOCAL_DIR)/tpd_focaltech_spi.o
else
OBJS += \
	$(LOCAL_DIR)/tpd_himax.o
ifeq ($(MTK_SPI_SUPPORT),yes)
OBJS += \
	$(LOCAL_DIR)/tpd_himax_spi.o \
	$(LOCAL_DIR)/hx83102d_fw.o
endif
endif
