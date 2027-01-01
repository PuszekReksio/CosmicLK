#ifndef __LP_PARTITION_H__
#define __LP_PARTITION_H__

#include <stdint.h>

#if defined(MTK_PARTITION_COMMON) && (defined(MTK_EMMC_SUPPORT) || defined(MTK_UFS_SUPPORT))
#define LP_PARTITION_SUPPORT 1
#endif

#define LP_METADATA_GEOMETRY_MAGIC 0x616c4467U
#define LP_METADATA_GEOMETRY_SIZE 4096U
#define LP_METADATA_HEADER_MAGIC 0x414c5030U
#define LP_METADATA_MAJOR_VERSION 10U
#define LP_METADATA_MINOR_VERSION_MAX 2U
#define LP_METADATA_VERSION_FOR_UPDATED_ATTR 1U
#define LP_METADATA_VERSION_FOR_EXPANDED_HEADER 2U
#define LP_SECTOR_SIZE 512U
#define LP_PARTITION_RESERVED_BYTES 4096U
#define LP_PARTITION_ATTR_READONLY (1U << 0)
#define LP_PARTITION_ATTR_SLOT_SUFFIXED (1U << 1)
#define LP_PARTITION_ATTR_UPDATED (1U << 2)
#define LP_PARTITION_ATTR_DISABLED (1U << 3)
#define LP_PARTITION_ATTR_V0_MASK (LP_PARTITION_ATTR_READONLY | LP_PARTITION_ATTR_SLOT_SUFFIXED)
#define LP_PARTITION_ATTR_V1_MASK (LP_PARTITION_ATTR_UPDATED | LP_PARTITION_ATTR_DISABLED)
#define LP_TARGET_TYPE_LINEAR 0U
#define LP_TARGET_TYPE_ZERO 1U
#define LP_PARTITION_GROUP_SLOT_SUFFIXED (1U << 0)
#define LP_BLOCK_DEVICE_SLOT_SUFFIXED (1U << 0)
#define LP_HEADER_FLAG_VIRTUAL_AB_DEVICE 0x1U

typedef struct __attribute__((packed)) lp_metadata_geometry {
	uint32_t magic;
	uint32_t struct_size;
	uint8_t checksum[32];
	uint32_t metadata_max_size;
	uint32_t metadata_slot_count;
	uint32_t logical_block_size;
} lp_metadata_geometry;

typedef struct __attribute__((packed)) lp_metadata_table_descriptor {
	uint32_t offset;
	uint32_t num_entries;
	uint32_t entry_size;
} lp_metadata_table_descriptor;

typedef struct __attribute__((packed)) lp_metadata_header {
	uint32_t magic;
	uint16_t major_version;
	uint16_t minor_version;
	uint32_t header_size;
	uint8_t header_checksum[32];
	uint32_t tables_size;
	uint8_t tables_checksum[32];
	lp_metadata_table_descriptor partitions;
	lp_metadata_table_descriptor extents;
	lp_metadata_table_descriptor groups;
	lp_metadata_table_descriptor block_devices;
	uint32_t flags;
	uint8_t reserved[124];
} lp_metadata_header;

typedef struct __attribute__((packed)) lp_metadata_partition {
	char name[36];
	uint32_t attributes;
	uint32_t first_extent_index;
	uint32_t num_extents;
	uint32_t group_index;
} lp_metadata_partition;

typedef struct __attribute__((packed)) lp_metadata_extent {
	uint64_t num_sectors;
	uint32_t target_type;
	uint64_t target_data;
	uint32_t target_source;
} lp_metadata_extent;

typedef struct __attribute__((packed)) lp_metadata_partition_group {
	char name[36];
	uint32_t flags;
	uint64_t maximum_size;
} lp_metadata_partition_group;

typedef struct __attribute__((packed)) lp_metadata_block_device {
	uint64_t first_logical_sector;
	uint32_t alignment;
	uint32_t alignment_offset;
	uint64_t size;
	char partition_name[36];
	uint32_t flags;
} lp_metadata_block_device;

#ifdef LP_PARTITION_SUPPORT
int lp_partition_init(void);
int lp_partition_is_logical(const char *name);
int lp_partition_get_size(const char *name, uint64_t *size);
uint32_t lp_partition_count(void);
int lp_partition_get_info(uint32_t index, char *name, uint32_t name_len, uint64_t *size);
int lp_partition_read(const char *name, uint64_t offset, void *buf, uint64_t size);
int lp_partition_write(const char *name, uint64_t offset, const void *buf, uint64_t size);
int lp_partition_erase(const char *name);
int lp_partition_resize(const char *name, uint64_t requested_size, uint64_t *new_size);
const char *lp_partition_last_error(void);
#else
static inline int lp_partition_is_logical(const char *name)
{
	(void)name;
	return 0;
}
#endif

#endif /* __LP_PARTITION_H__ */
