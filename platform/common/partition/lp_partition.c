#include <lp_partition.h>

#ifdef LP_PARTITION_SUPPORT

#include <debug.h>
#include <part_interface.h>
#include <stdlib.h>
#include <string.h>
#ifdef MTK_AB_OTA_UPDATER
#include <bootctrl.h>
#endif

/* LK's minimal <stdlib.h> does not declare qsort; libufdt provides it. */
void qsort(void *base, size_t nmemb, size_t size,
	   int (*compar)(const void *, const void *));

/*
 * ponytail: fixed caps cover stock borag and normal LP layouts in LK. Raise
 * them if a larger metadata layout is ever needed.
 */
#define LP_MAX_METADATA_SIZE    (1024U * 1024U)
#define LP_MAX_METADATA_SLOTS   32U
#define LP_MAX_PARTITIONS       256U
#define LP_MAX_EXTENTS          1024U
#define LP_MAX_GROUPS           64U
#define LP_MAX_BLOCK_DEVICES    8U
#define LP_IO_CHUNK             (1024U * 1024U)
#define LP_METADATA_BASE        (LP_PARTITION_RESERVED_BYTES + (LP_METADATA_GEOMETRY_SIZE * 2U))
#define LP_U64_MAX              (~(uint64_t)0)

typedef struct {
	uint32_t region;
	uint64_t offset;
	uint64_t size;
} lp_bdev_map_t;

typedef struct {
	lp_metadata_header header;
	lp_metadata_partition *parts;
	uint32_t n_parts;
	lp_metadata_extent *extents;
	uint32_t n_extents;
	lp_metadata_partition_group *groups;
	uint32_t n_groups;
	lp_metadata_block_device *bdevs;
	uint32_t n_bdevs;
	lp_bdev_map_t *maps;
} lp_meta_t;

typedef struct {
	int loaded;
	uint32_t super_region;
	uint64_t super_offset;
	uint64_t super_size;
	uint32_t active_slot;
	lp_metadata_geometry geo;
	lp_meta_t meta;
} lp_state_t;

typedef struct {
	uint32_t dev;
	uint64_t start;
	uint64_t end;
} lp_interval_t;

typedef struct {
	lp_metadata_extent *items;
	uint32_t count;
	uint32_t cap;
} lp_ext_vec_t;

static lp_state_t g_lp;
static const char *g_lp_error = "";

static int lp_ensure_loaded(void);

static void lp_set_error(const char *msg)
{
	g_lp_error = msg;
}

/* ------------------------------------------------------------------ */
/* SHA-256 (self contained, same implementation as lock_store.c)      */
/* ------------------------------------------------------------------ */

struct lp_sha256 {
	uint32_t h[8];
	uint8_t buf[64];
	uint32_t blen;
	uint32_t total;
};

static const uint32_t lp_sha_k[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b,
	0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
	0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7,
	0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
	0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152,
	0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
	0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
	0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
	0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
	0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
	0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
	0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define LP_ROR(x, n)	(((x) >> (n)) | ((x) << (32 - (n))))

static void lp_sha_block(struct lp_sha256 *s, const uint8_t *p)
{
	uint32_t w[64];
	uint32_t a, b, c, d, e, f, g, h;
	uint32_t t1, t2;
	int i;

	for (i = 0; i < 16; i++) {
		w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
		       ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
	}
	for (i = 16; i < 64; i++) {
		uint32_t s0 = LP_ROR(w[i - 15], 7) ^ LP_ROR(w[i - 15], 18) ^
			      (w[i - 15] >> 3);
		uint32_t s1 = LP_ROR(w[i - 2], 17) ^ LP_ROR(w[i - 2], 19) ^
			      (w[i - 2] >> 10);

		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
	e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];

	for (i = 0; i < 64; i++) {
		t1 = h + (LP_ROR(e, 6) ^ LP_ROR(e, 11) ^ LP_ROR(e, 25)) +
		     ((e & f) ^ (~e & g)) + lp_sha_k[i] + w[i];
		t2 = (LP_ROR(a, 2) ^ LP_ROR(a, 13) ^ LP_ROR(a, 22)) +
		     ((a & b) ^ (a & c) ^ (b & c));
		h = g; g = f; f = e; e = d + t1;
		d = c; c = b; b = a; a = t1 + t2;
	}

	s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
	s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void lp_sha_init(struct lp_sha256 *s)
{
	static const uint32_t iv[8] = {
		0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
		0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
	};

	memcpy(s->h, iv, sizeof(iv));
	s->blen = 0;
	s->total = 0;
}

static void lp_sha_update(struct lp_sha256 *s, const uint8_t *p, uint32_t len)
{
	s->total += len;

	while (len) {
		uint32_t n = 64 - s->blen;

		if (n > len)
			n = len;
		memcpy(s->buf + s->blen, p, n);
		s->blen += n;
		p += n;
		len -= n;

		if (s->blen == 64) {
			lp_sha_block(s, s->buf);
			s->blen = 0;
		}
	}
}

static void lp_sha_final(struct lp_sha256 *s, uint8_t out[32])
{
	uint32_t bits_hi = s->total >> 29;
	uint32_t bits_lo = s->total << 3;
	uint8_t pad = 0x80;
	uint8_t zero = 0;
	uint8_t lenb[8];
	int i;

	lp_sha_update(s, &pad, 1);
	while (s->blen != 56)
		lp_sha_update(s, &zero, 1);

	for (i = 0; i < 4; i++) {
		lenb[i] = (uint8_t)(bits_hi >> (24 - 8 * i));
		lenb[4 + i] = (uint8_t)(bits_lo >> (24 - 8 * i));
	}
	lp_sha_update(s, lenb, 8);

	for (i = 0; i < 8; i++) {
		out[i * 4] = (uint8_t)(s->h[i] >> 24);
		out[i * 4 + 1] = (uint8_t)(s->h[i] >> 16);
		out[i * 4 + 2] = (uint8_t)(s->h[i] >> 8);
		out[i * 4 + 3] = (uint8_t)s->h[i];
	}
}

static void lp_sha256(const void *data, uint32_t len, uint8_t out[32])
{
	struct lp_sha256 s;

	lp_sha_init(&s);
	lp_sha_update(&s, (const uint8_t *)data, len);
	lp_sha_final(&s, out);
}

/* ------------------------------------------------------------------ */
/* Small checked helpers                                              */
/* ------------------------------------------------------------------ */

static int lp_add_u64(uint64_t a, uint64_t b, uint64_t *out)
{
	if (a > LP_U64_MAX - b)
		return -1;
	*out = a + b;
	return 0;
}

static int lp_mul_u64(uint64_t a, uint64_t b, uint64_t *out)
{
	if (a && b > LP_U64_MAX / a)
		return -1;
	*out = a * b;
	return 0;
}

static int lp_align_up(uint64_t value, uint64_t alignment, uint64_t *out)
{
	uint64_t q;

	if (alignment <= 1) {
		*out = value;
		return 0;
	}
	q = value / alignment + (value % alignment ? 1 : 0);
	if (lp_mul_u64(q, alignment, out) != 0)
		return -1;
	return 0;
}

static int lp_name_valid(const char *name, uint32_t len)
{
	if (!memchr(name, '\0', len))
		return 0;
	return name[0] != '\0';
}

static int lp_name_append(char *name, uint32_t len, const char *suffix)
{
	uint32_t nlen = strlen(name);
	uint32_t slen = strlen(suffix);

	if (nlen + slen >= len)
		return -1;
	memcpy(name + nlen, suffix, slen + 1);
	return 0;
}

static int lp_name_has_suffix(const char *name, const char *suffix)
{
	uint32_t nlen = strlen(name);
	uint32_t slen = strlen(suffix);

	if (nlen < slen)
		return 0;
	return memcmp(name + nlen - slen, suffix, slen) == 0;
}

static void lp_meta_free(lp_meta_t *m)
{
	if (!m)
		return;
	free(m->parts);
	free(m->extents);
	free(m->groups);
	free(m->bdevs);
	free(m->maps);
	memset(m, 0, sizeof(*m));
}

static int lp_part_size(const lp_meta_t *m, uint32_t part_idx, uint64_t *out)
{
	const lp_metadata_partition *p;
	uint64_t total = 0;
	uint32_t i;

	if (part_idx >= m->n_parts)
		return -1;
	p = &m->parts[part_idx];
	for (i = 0; i < p->num_extents; i++) {
		uint32_t idx = p->first_extent_index + i;
		uint64_t bytes;

		if (idx >= m->n_extents)
			return -1;
		if (lp_mul_u64(m->extents[idx].num_sectors, LP_SECTOR_SIZE, &bytes) != 0)
			return -1;
		if (lp_add_u64(total, bytes, &total) != 0)
			return -1;
	}
	*out = total;
	return 0;
}

static int lp_group_used(const lp_meta_t *m, uint32_t group_idx, uint64_t *out)
{
	uint64_t total = 0;
	uint32_t i, j;

	for (i = 0; i < m->n_parts; i++) {
		const lp_metadata_partition *p = &m->parts[i];

		if (p->group_index != group_idx)
			continue;
		for (j = 0; j < p->num_extents; j++) {
			uint32_t ei = p->first_extent_index + j;
			const lp_metadata_extent *e;
			uint64_t bytes;

			if (ei >= m->n_extents)
				return -1;
			e = &m->extents[ei];
			if (e->target_type != LP_TARGET_TYPE_LINEAR)
				continue;
			if (lp_mul_u64(e->num_sectors, LP_SECTOR_SIZE, &bytes) != 0)
				return -1;
			if (lp_add_u64(total, bytes, &total) != 0)
				return -1;
		}
	}
	*out = total;
	return 0;
}

static int lp_resolve_super(void)
{
	int idx = partition_get_index("super");
	uint32_t region;
	uint64_t offset, size, end;

	if (idx < 0) {
		lp_set_error("super partition not found");
		return -1;
	}
	region = partition_get_region(idx);
	offset = partition_get_offset(idx);
	size = partition_get_size(idx);
	if (region == (uint32_t)-1 || offset == LP_U64_MAX || size == LP_U64_MAX ||
	    size == 0 || lp_add_u64(offset, size, &end) != 0) {
		lp_set_error("invalid super partition geometry");
		return -1;
	}
	g_lp.super_region = region;
	g_lp.super_offset = offset;
	g_lp.super_size = size;
	return 0;
}

static int lp_super_read(uint64_t rel, void *buf, uint64_t len)
{
	uint64_t end, done = 0;

	if (lp_add_u64(rel, len, &end) != 0 || end > g_lp.super_size) {
		lp_set_error("super read out of bounds");
		return -1;
	}
	while (done < len) {
		uint64_t chunk = len - done;
		uint64_t abs;

		if (chunk > LP_IO_CHUNK)
			chunk = LP_IO_CHUNK;
		if (lp_add_u64(g_lp.super_offset, rel + done, &abs) != 0 ||
		    emmc_read(g_lp.super_region, abs, (uint8_t *)buf + done, chunk) != chunk) {
			lp_set_error("logical partition read failed");
			return -1;
		}
		done += chunk;
	}
	return 0;
}

static int lp_super_write(uint64_t rel, const void *buf, uint64_t len)
{
	uint64_t end, done = 0;

	if (lp_add_u64(rel, len, &end) != 0 || end > g_lp.super_size) {
		lp_set_error("super write out of bounds");
		return -1;
	}
	while (done < len) {
		uint64_t chunk = len - done;
		uint64_t abs;

		if (chunk > LP_IO_CHUNK)
			chunk = LP_IO_CHUNK;
		if (lp_add_u64(g_lp.super_offset, rel + done, &abs) != 0 ||
		    emmc_write(g_lp.super_region, abs, (void *)((const uint8_t *)buf + done), chunk) != chunk) {
			lp_set_error("logical partition write failed");
			return -1;
		}
		done += chunk;
	}
	return 0;
}

static void lp_meta_slot_offsets(const lp_metadata_geometry *geo, uint32_t slot,
				 uint64_t *primary, uint64_t *backup)
{
	uint64_t max = geo->metadata_max_size;
	uint64_t slots = geo->metadata_slot_count;

	*primary = LP_METADATA_BASE + max * slot;
	*backup = LP_METADATA_BASE + max * (slots + slot);
}

static int lp_parse_geometry_buf(const uint8_t *buf, lp_metadata_geometry *out)
{
	lp_metadata_geometry geo;
	lp_metadata_geometry tmp;
	uint8_t digest[32];
	uint64_t max, slots, per, inner, reserved;

	memcpy(&geo, buf, sizeof(geo));
	if (geo.magic != LP_METADATA_GEOMETRY_MAGIC ||
	    geo.struct_size != sizeof(lp_metadata_geometry)) {
		lp_set_error("invalid logical partition geometry");
		return -1;
	}
	tmp = geo;
	memset(tmp.checksum, 0, sizeof(tmp.checksum));
	lp_sha256(&tmp, sizeof(tmp), digest);
	if (memcmp(digest, geo.checksum, sizeof(digest)) != 0) {
		lp_set_error("invalid logical partition geometry checksum");
		return -1;
	}
	if (geo.metadata_slot_count == 0 ||
	    geo.metadata_slot_count > LP_MAX_METADATA_SLOTS ||
	    geo.metadata_max_size == 0 ||
	    geo.metadata_max_size > LP_MAX_METADATA_SIZE ||
	    (geo.metadata_max_size % LP_SECTOR_SIZE) != 0 ||
	    geo.logical_block_size == 0 ||
	    (geo.logical_block_size % LP_SECTOR_SIZE) != 0) {
		lp_set_error("unsupported logical partition geometry");
		return -1;
	}
	max = geo.metadata_max_size;
	slots = geo.metadata_slot_count;
	if (lp_mul_u64(max, slots, &per) != 0 ||
	    lp_add_u64(LP_METADATA_GEOMETRY_SIZE, per, &inner) != 0 ||
	    lp_mul_u64(inner, 2, &inner) != 0 ||
	    lp_add_u64(LP_PARTITION_RESERVED_BYTES, inner, &reserved) != 0 ||
	    reserved > LP_U64_MAX) {
		lp_set_error("invalid logical partition geometry size");
		return -1;
	}
	*out = geo;
	return 0;
}

static int lp_read_geometry(lp_metadata_geometry *out)
{
	uint8_t *buf = malloc(LP_METADATA_GEOMETRY_SIZE);
	int ret = -1;

	if (!buf) {
		lp_set_error("out of memory");
		return -1;
	}
	if (lp_super_read(LP_PARTITION_RESERVED_BYTES, buf, LP_METADATA_GEOMETRY_SIZE) == 0 &&
	    lp_parse_geometry_buf(buf, out) == 0) {
		ret = 0;
		goto out;
	}
	if (lp_super_read(LP_PARTITION_RESERVED_BYTES + LP_METADATA_GEOMETRY_SIZE, buf,
			  LP_METADATA_GEOMETRY_SIZE) == 0 &&
	    lp_parse_geometry_buf(buf, out) == 0) {
		ret = 0;
		goto out;
	}
	lp_set_error("invalid logical partition geometry");
out:
	free(buf);
	return ret;
}

static int lp_validate_desc(const lp_metadata_header *h,
			    const lp_metadata_table_descriptor *d,
			    uint32_t entry_size, uint32_t cap, uint32_t *count)
{
	uint64_t bytes;

	if (d->entry_size != entry_size || d->num_entries > cap)
		return -1;
	if (d->offset > h->tables_size)
		return -1;
	if (lp_mul_u64(d->num_entries, entry_size, &bytes) != 0)
		return -1;
	if (bytes > (uint64_t)h->tables_size - d->offset)
		return -1;
	*count = d->num_entries;
	return 0;
}

static int lp_adjust_meta_slot(lp_meta_t *m, uint32_t slot)
{
	const char *suffix = NULL;
	uint32_t i;

	if (slot == 0)
		suffix = "_a";
	else if (slot == 1)
		suffix = "_b";

	for (i = 0; i < m->n_parts; i++) {
		lp_metadata_partition *p = &m->parts[i];

		if (!(p->attributes & LP_PARTITION_ATTR_SLOT_SUFFIXED))
			continue;
		if (!suffix || lp_name_append(p->name, sizeof(p->name), suffix) != 0)
			return -1;
		p->attributes &= ~LP_PARTITION_ATTR_SLOT_SUFFIXED;
	}
	for (i = 0; i < m->n_bdevs; i++) {
		lp_metadata_block_device *b = &m->bdevs[i];

		if (!(b->flags & LP_BLOCK_DEVICE_SLOT_SUFFIXED))
			continue;
		if (!suffix ||
		    lp_name_append(b->partition_name, sizeof(b->partition_name), suffix) != 0)
			return -1;
		b->flags &= ~LP_BLOCK_DEVICE_SLOT_SUFFIXED;
	}
	for (i = 0; i < m->n_groups; i++) {
		lp_metadata_partition_group *grp = &m->groups[i];

		if (!(grp->flags & LP_PARTITION_GROUP_SLOT_SUFFIXED))
			continue;
		if (!suffix || lp_name_append(grp->name, sizeof(grp->name), suffix) != 0)
			return -1;
		grp->flags &= ~LP_PARTITION_GROUP_SLOT_SUFFIXED;
	}
	return 0;
}

static int lp_resolve_meta_maps(lp_meta_t *m)
{
	uint32_t i;

	m->maps = malloc(m->n_bdevs * sizeof(lp_bdev_map_t));
	if (!m->maps)
		return -1;
	memset(m->maps, 0, m->n_bdevs * sizeof(lp_bdev_map_t));

	for (i = 0; i < m->n_bdevs; i++) {
		const lp_metadata_block_device *b = &m->bdevs[i];
		int idx = partition_get_index(b->partition_name);
		uint32_t region;
		uint64_t offset, size, end;

		if (idx < 0)
			goto fail;
		region = partition_get_region(idx);
		offset = partition_get_offset(idx);
		size = partition_get_size(idx);
		if (region == (uint32_t)-1 || offset == LP_U64_MAX ||
		    size == LP_U64_MAX || size == 0 || b->size > size ||
		    lp_add_u64(offset, size, &end) != 0)
			goto fail;
		if (i == 0 && (region != g_lp.super_region || offset != g_lp.super_offset))
			goto fail;
		m->maps[i].region = region;
		m->maps[i].offset = offset;
		m->maps[i].size = size;
	}
	return 0;
fail:
	free(m->maps);
	m->maps = NULL;
	lp_set_error("logical partition block device not found");
	return -1;
}

static int lp_parse_meta_at(uint64_t rel_off, uint32_t slot,
			    const lp_metadata_geometry *geo, lp_meta_t *out)
{
	lp_meta_t m;
	lp_metadata_header h;
	uint8_t hdrbuf[sizeof(lp_metadata_header)];
	uint8_t digest[32];
	uint8_t *tables = NULL;
	uint32_t expected_hdr, n_parts, n_extents, n_groups, n_bdevs;
	uint32_t valid_attrs, i;
	uint64_t total_reserved, first_bytes, per, inner;
	uint64_t bdev_sectors;

	memset(&m, 0, sizeof(m));
	memset(&h, 0, sizeof(h));
	memset(hdrbuf, 0, sizeof(hdrbuf));

	if (lp_super_read(rel_off, hdrbuf, 128) != 0)
		goto fail;
	memcpy(&h, hdrbuf, 128);
	if (h.magic != LP_METADATA_HEADER_MAGIC ||
	    h.major_version != LP_METADATA_MAJOR_VERSION ||
	    h.minor_version > LP_METADATA_MINOR_VERSION_MAX) {
		lp_set_error("invalid logical partition metadata header");
		goto fail;
	}
	expected_hdr = (h.minor_version >= LP_METADATA_VERSION_FOR_EXPANDED_HEADER) ? 256U : 128U;
	if (h.header_size != expected_hdr || h.header_size > sizeof(h)) {
		lp_set_error("invalid logical partition metadata header size");
		goto fail;
	}
	if (h.header_size > 128 &&
	    lp_super_read(rel_off + 128, hdrbuf + 128, h.header_size - 128) != 0)
		goto fail;
	memcpy(&h, hdrbuf, h.header_size);

	{
		lp_metadata_header hc = h;

		memset(hc.header_checksum, 0, sizeof(hc.header_checksum));
		lp_sha256(&hc, h.header_size, digest);
		if (memcmp(digest, h.header_checksum, sizeof(digest)) != 0) {
			lp_set_error("invalid logical partition metadata checksum");
			goto fail;
		}
	}
	if (h.tables_size > geo->metadata_max_size ||
	    (uint64_t)h.header_size + h.tables_size > geo->metadata_max_size) {
		lp_set_error("logical partition metadata is too large");
		goto fail;
	}
	if (lp_validate_desc(&h, &h.partitions, sizeof(lp_metadata_partition),
			     LP_MAX_PARTITIONS, &n_parts) != 0 ||
	    lp_validate_desc(&h, &h.extents, sizeof(lp_metadata_extent),
			     LP_MAX_EXTENTS, &n_extents) != 0 ||
	    lp_validate_desc(&h, &h.groups, sizeof(lp_metadata_partition_group),
			     LP_MAX_GROUPS, &n_groups) != 0 ||
	    lp_validate_desc(&h, &h.block_devices, sizeof(lp_metadata_block_device),
			     LP_MAX_BLOCK_DEVICES, &n_bdevs) != 0) {
		lp_set_error("invalid logical partition metadata tables");
		goto fail;
	}
	if (n_bdevs == 0) {
		lp_set_error("logical partition metadata has no block devices");
		goto fail;
	}
	tables = malloc(h.tables_size ? h.tables_size : 1);
	if (!tables) {
		lp_set_error("out of memory");
		goto fail;
	}
	if (h.tables_size &&
	    lp_super_read(rel_off + h.header_size, tables, h.tables_size) != 0)
		goto fail;
	lp_sha256(tables, h.tables_size, digest);
	if (memcmp(digest, h.tables_checksum, sizeof(digest)) != 0) {
		lp_set_error("invalid logical partition tables checksum");
		goto fail;
	}

	m.header = h;
	m.n_parts = n_parts;
	m.n_extents = n_extents;
	m.n_groups = n_groups;
	m.n_bdevs = n_bdevs;
	if (n_parts) {
		m.parts = malloc(n_parts * sizeof(lp_metadata_partition));
		if (!m.parts)
			goto oom;
		memcpy(m.parts, tables + h.partitions.offset, n_parts * sizeof(lp_metadata_partition));
	}
	if (n_extents) {
		m.extents = malloc(n_extents * sizeof(lp_metadata_extent));
		if (!m.extents)
			goto oom;
		memcpy(m.extents, tables + h.extents.offset, n_extents * sizeof(lp_metadata_extent));
	}
	if (n_groups) {
		m.groups = malloc(n_groups * sizeof(lp_metadata_partition_group));
		if (!m.groups)
			goto oom;
		memcpy(m.groups, tables + h.groups.offset, n_groups * sizeof(lp_metadata_partition_group));
	}
	m.bdevs = malloc(n_bdevs * sizeof(lp_metadata_block_device));
	if (!m.bdevs)
		goto oom;
	memcpy(m.bdevs, tables + h.block_devices.offset, n_bdevs * sizeof(lp_metadata_block_device));
	free(tables);
	tables = NULL;

	for (i = 0; i < n_bdevs; i++) {
		if (!lp_name_valid(m.bdevs[i].partition_name, sizeof(m.bdevs[i].partition_name))) {
			lp_set_error("invalid logical partition block device name");
			goto fail;
		}
		bdev_sectors = m.bdevs[i].size / LP_SECTOR_SIZE;
		if (m.bdevs[i].first_logical_sector >= bdev_sectors) {
			lp_set_error("invalid logical partition block device geometry");
			goto fail;
		}
	}
	for (i = 0; i < n_groups; i++) {
		if (!lp_name_valid(m.groups[i].name, sizeof(m.groups[i].name))) {
			lp_set_error("invalid logical partition group name");
			goto fail;
		}
	}
	for (i = 0; i < n_extents; i++) {
		const lp_metadata_extent *e = &m.extents[i];
		uint64_t bytes;

		if (lp_mul_u64(e->num_sectors, LP_SECTOR_SIZE, &bytes) != 0) {
			lp_set_error("logical partition extent is too large");
			goto fail;
		}
		if (e->target_type == LP_TARGET_TYPE_ZERO)
			continue;
		if (e->target_type != LP_TARGET_TYPE_LINEAR ||
		    e->target_source >= n_bdevs) {
			lp_set_error("invalid logical partition extent");
			goto fail;
		}
		{
			const lp_metadata_block_device *b = &m.bdevs[e->target_source];

			bdev_sectors = b->size / LP_SECTOR_SIZE;
			if (e->target_data < b->first_logical_sector ||
			    e->target_data > bdev_sectors ||
			    e->num_sectors > bdev_sectors - e->target_data) {
				lp_set_error("logical partition extent out of bounds");
				goto fail;
			}
		}
	}
	valid_attrs = LP_PARTITION_ATTR_V0_MASK;
	if (h.minor_version >= LP_METADATA_VERSION_FOR_UPDATED_ATTR)
		valid_attrs |= LP_PARTITION_ATTR_V1_MASK;
	for (i = 0; i < n_parts; i++) {
		const lp_metadata_partition *p = &m.parts[i];
		uint64_t total = 0;
		uint32_t j;

		if (!lp_name_valid(p->name, sizeof(p->name)) ||
		    (p->attributes & ~valid_attrs) != 0 ||
		    (uint64_t)p->first_extent_index + p->num_extents > n_extents ||
		    p->group_index >= n_groups) {
			lp_set_error("invalid logical partition entry");
			goto fail;
		}
		for (j = 0; j < p->num_extents; j++) {
			uint64_t bytes;

			if (lp_mul_u64(m.extents[p->first_extent_index + j].num_sectors,
				       LP_SECTOR_SIZE, &bytes) != 0 ||
			    lp_add_u64(total, bytes, &total) != 0) {
				lp_set_error("logical partition size overflow");
				goto fail;
			}
		}
	}
	if (lp_mul_u64(geo->metadata_max_size, geo->metadata_slot_count, &per) != 0 ||
	    lp_add_u64(LP_METADATA_GEOMETRY_SIZE, per, &inner) != 0 ||
	    lp_mul_u64(inner, 2, &inner) != 0 ||
	    lp_add_u64(LP_PARTITION_RESERVED_BYTES, inner, &total_reserved) != 0) {
		lp_set_error("logical partition metadata size overflow");
		goto fail;
	}
	first_bytes = m.bdevs[0].first_logical_sector * LP_SECTOR_SIZE;
	if (total_reserved > first_bytes) {
		lp_set_error("logical partition metadata exceeds reserved area");
		goto fail;
	}
	if (lp_adjust_meta_slot(&m, slot) != 0) {
		lp_set_error("logical partition slot suffix too long");
		goto fail;
	}
	if (lp_resolve_meta_maps(&m) != 0)
		goto fail;

	*out = m;
	return 0;
oom:
	lp_set_error("out of memory");
fail:
	free(tables);
	lp_meta_free(&m);
	return -1;
}

static int lp_read_meta_slot(uint32_t slot, lp_meta_t *out)
{
	uint64_t pri, bak;

	if (g_lp.super_size == 0) {
		lp_set_error("logical partitions not initialized");
		return -1;
	}
	if (slot >= g_lp.geo.metadata_slot_count) {
		lp_set_error("invalid logical partition metadata slot");
		return -1;
	}
	lp_meta_slot_offsets(&g_lp.geo, slot, &pri, &bak);
	if (lp_parse_meta_at(pri, slot, &g_lp.geo, out) == 0)
		return 0;
	if (lp_parse_meta_at(bak, slot, &g_lp.geo, out) == 0)
		return 0;
	lp_set_error("invalid logical partition metadata");
	return -1;
}

static int lp_validate_meta_final(const lp_metadata_geometry *geo, const lp_meta_t *m)
{
	lp_metadata_header h = m->header;
	uint32_t valid_attrs, i;
	uint64_t total_reserved, per, inner, first_bytes;
	uint32_t expected_hdr;

	expected_hdr = (h.minor_version >= LP_METADATA_VERSION_FOR_EXPANDED_HEADER) ? 256U : 128U;
	if (h.magic != LP_METADATA_HEADER_MAGIC ||
	    h.major_version != LP_METADATA_MAJOR_VERSION ||
	    h.minor_version > LP_METADATA_MINOR_VERSION_MAX ||
	    h.header_size != expected_hdr ||
	    m->n_bdevs == 0 || m->n_bdevs > LP_MAX_BLOCK_DEVICES ||
	    m->n_parts > LP_MAX_PARTITIONS || m->n_extents > LP_MAX_EXTENTS ||
	    m->n_groups > LP_MAX_GROUPS) {
		lp_set_error("invalid logical partition metadata");
		return -1;
	}
	for (i = 0; i < m->n_bdevs; i++) {
		uint64_t sectors = m->bdevs[i].size / LP_SECTOR_SIZE;

		if (!lp_name_valid(m->bdevs[i].partition_name,
				   sizeof(m->bdevs[i].partition_name)) ||
		    m->bdevs[i].first_logical_sector >= sectors) {
			lp_set_error("invalid logical partition block device");
			return -1;
		}
	}
	for (i = 0; i < m->n_groups; i++) {
		if (!lp_name_valid(m->groups[i].name, sizeof(m->groups[i].name))) {
			lp_set_error("invalid logical partition group");
			return -1;
		}
	}
	for (i = 0; i < m->n_extents; i++) {
		const lp_metadata_extent *e = &m->extents[i];
		uint64_t bytes;

		if (lp_mul_u64(e->num_sectors, LP_SECTOR_SIZE, &bytes) != 0) {
			lp_set_error("logical partition extent is too large");
			return -1;
		}
		if (e->target_type == LP_TARGET_TYPE_ZERO)
			continue;
		if (e->target_type != LP_TARGET_TYPE_LINEAR ||
		    e->target_source >= m->n_bdevs) {
			lp_set_error("invalid logical partition extent");
			return -1;
		}
		{
			const lp_metadata_block_device *b = &m->bdevs[e->target_source];
			uint64_t sectors = b->size / LP_SECTOR_SIZE;

			if (e->target_data < b->first_logical_sector ||
			    e->target_data > sectors ||
			    e->num_sectors > sectors - e->target_data) {
				lp_set_error("logical partition extent out of bounds");
				return -1;
			}
		}
	}
	valid_attrs = LP_PARTITION_ATTR_V0_MASK;
	if (h.minor_version >= LP_METADATA_VERSION_FOR_UPDATED_ATTR)
		valid_attrs |= LP_PARTITION_ATTR_V1_MASK;
	for (i = 0; i < m->n_parts; i++) {
		const lp_metadata_partition *p = &m->parts[i];
		uint64_t total = 0;
		uint32_t j;

		if (!lp_name_valid(p->name, sizeof(p->name)) ||
		    (p->attributes & ~valid_attrs) != 0 ||
		    (uint64_t)p->first_extent_index + p->num_extents > m->n_extents ||
		    p->group_index >= m->n_groups) {
			lp_set_error("invalid logical partition entry");
			return -1;
		}
		for (j = 0; j < p->num_extents; j++) {
			uint64_t bytes;

			if (lp_mul_u64(m->extents[p->first_extent_index + j].num_sectors,
				       LP_SECTOR_SIZE, &bytes) != 0 ||
			    lp_add_u64(total, bytes, &total) != 0) {
				lp_set_error("logical partition size overflow");
				return -1;
			}
		}
	}
	if (lp_mul_u64(geo->metadata_max_size, geo->metadata_slot_count, &per) != 0 ||
	    lp_add_u64(LP_METADATA_GEOMETRY_SIZE, per, &inner) != 0 ||
	    lp_mul_u64(inner, 2, &inner) != 0 ||
	    lp_add_u64(LP_PARTITION_RESERVED_BYTES, inner, &total_reserved) != 0) {
		lp_set_error("logical partition metadata size overflow");
		return -1;
	}
	first_bytes = m->bdevs[0].first_logical_sector * LP_SECTOR_SIZE;
	if (total_reserved > first_bytes) {
		lp_set_error("logical partition metadata exceeds reserved area");
		return -1;
	}
	for (i = 0; i < m->n_groups; i++) {
		uint64_t used;

		if (m->groups[i].maximum_size == 0)
			continue;
		if (lp_group_used(m, i, &used) != 0 ||
		    used > m->groups[i].maximum_size) {
			lp_set_error("logical partition group exceeds maximum size");
			return -1;
		}
	}
	return 0;
}

static int lp_serialize_meta(const lp_metadata_geometry *geo, const lp_meta_t *m,
			     uint8_t **blob_out, uint32_t *len_out)
{
	lp_metadata_header h = m->header;
	uint64_t parts_bytes, ext_bytes, group_bytes, bdev_bytes;
	uint64_t tables_size, total_size;
	uint32_t header_size;
	uint8_t *blob, *tables;

	if (lp_validate_meta_final(geo, m) != 0)
		return -1;
	header_size = h.header_size;
	if (lp_mul_u64(m->n_parts, sizeof(lp_metadata_partition), &parts_bytes) != 0 ||
	    lp_mul_u64(m->n_extents, sizeof(lp_metadata_extent), &ext_bytes) != 0 ||
	    lp_mul_u64(m->n_groups, sizeof(lp_metadata_partition_group), &group_bytes) != 0 ||
	    lp_mul_u64(m->n_bdevs, sizeof(lp_metadata_block_device), &bdev_bytes) != 0)
		goto bad;
	if (parts_bytes > 0x7fffffffU || ext_bytes > 0x7fffffffU ||
	    group_bytes > 0x7fffffffU || bdev_bytes > 0x7fffffffU)
		goto bad;
	h.partitions.offset = 0;
	h.partitions.num_entries = m->n_parts;
	h.partitions.entry_size = sizeof(lp_metadata_partition);
	h.extents.offset = (uint32_t)parts_bytes;
	h.extents.num_entries = m->n_extents;
	h.extents.entry_size = sizeof(lp_metadata_extent);
	h.groups.offset = (uint32_t)(parts_bytes + ext_bytes);
	h.groups.num_entries = m->n_groups;
	h.groups.entry_size = sizeof(lp_metadata_partition_group);
	h.block_devices.offset = (uint32_t)(parts_bytes + ext_bytes + group_bytes);
	h.block_devices.num_entries = m->n_bdevs;
	h.block_devices.entry_size = sizeof(lp_metadata_block_device);
	if (lp_add_u64(parts_bytes, ext_bytes, &tables_size) != 0 ||
	    lp_add_u64(tables_size, group_bytes, &tables_size) != 0 ||
	    lp_add_u64(tables_size, bdev_bytes, &tables_size) != 0 ||
	    tables_size > 0xffffffffU ||
	    lp_add_u64(header_size, tables_size, &total_size) != 0 ||
	    total_size > geo->metadata_max_size)
		goto bad;
	h.tables_size = (uint32_t)tables_size;
	blob = malloc((uint32_t)total_size ? (uint32_t)total_size : 1);
	if (!blob) {
		lp_set_error("out of memory");
		return -1;
	}
	tables = blob + header_size;
	if (m->n_parts)
		memcpy(tables, m->parts, parts_bytes);
	tables += parts_bytes;
	if (m->n_extents)
		memcpy(tables, m->extents, ext_bytes);
	tables += ext_bytes;
	if (m->n_groups)
		memcpy(tables, m->groups, group_bytes);
	tables += group_bytes;
	if (m->n_bdevs)
		memcpy(tables, m->bdevs, bdev_bytes);
	lp_sha256(blob + header_size, h.tables_size, h.tables_checksum);
	memset(h.header_checksum, 0, sizeof(h.header_checksum));
	lp_sha256(&h, header_size, h.header_checksum);
	memcpy(blob, &h, header_size);
	*blob_out = blob;
	*len_out = (uint32_t)total_size;
	return 0;
bad:
	lp_set_error("logical partition metadata is too large");
	return -1;
}

static int lp_meta_region_ok(uint64_t off, uint32_t len, uint64_t data_start)
{
	uint64_t end;

	if (lp_add_u64(off, len, &end) != 0 || end > data_start) {
		lp_set_error("logical partition metadata overlaps data");
		return -1;
	}
	return 0;
}

static int lp_copy_meta_raw(const lp_meta_t *good, uint64_t from,
			    uint64_t to, uint64_t data_start)
{
	uint32_t len = good->header.header_size + good->header.tables_size;
	uint8_t *buf;

	if (lp_meta_region_ok(from, len, data_start) != 0 ||
	    lp_meta_region_ok(to, len, data_start) != 0)
		return -1;
	buf = malloc(len ? len : 1);
	if (!buf) {
		lp_set_error("out of memory");
		return -1;
	}
	if (lp_super_read(from, buf, len) != 0 ||
	    lp_super_write(to, buf, len) != 0) {
		free(buf);
		return -1;
	}
	free(buf);
	return 0;
}

static int lp_sync_geometry(const lp_metadata_geometry *geo)
{
	uint8_t *pri = malloc(LP_METADATA_GEOMETRY_SIZE);
	uint8_t *bak = malloc(LP_METADATA_GEOMETRY_SIZE);
	lp_metadata_geometry pgeo, bgeo;
	int pv = 0, bv = 0, ret = -1;

	if (!pri || !bak) {
		lp_set_error("out of memory");
		goto out;
	}
	if (lp_super_read(LP_PARTITION_RESERVED_BYTES, pri, LP_METADATA_GEOMETRY_SIZE) == 0)
		pv = lp_parse_geometry_buf(pri, &pgeo) == 0;
	if (lp_super_read(LP_METADATA_BASE - LP_METADATA_GEOMETRY_SIZE, bak,
			  LP_METADATA_GEOMETRY_SIZE) == 0)
		bv = lp_parse_geometry_buf(bak, &bgeo) == 0;
	if (!pv && !bv)
		goto bad;
	if (pv && (memcmp(&pgeo, geo, sizeof(*geo)) != 0))
		goto bad;
	if (bv && (memcmp(&bgeo, geo, sizeof(*geo)) != 0))
		goto bad;
	if (pv && !bv) {
		if (lp_super_write(LP_METADATA_BASE - LP_METADATA_GEOMETRY_SIZE, pri,
				   LP_METADATA_GEOMETRY_SIZE) != 0)
			goto out;
	} else if (!pv && bv) {
		if (lp_super_write(LP_PARTITION_RESERVED_BYTES, bak,
				   LP_METADATA_GEOMETRY_SIZE) != 0)
			goto out;
	}
	ret = 0;
	goto out;
bad:
	lp_set_error("invalid logical partition geometry");
out:
	free(pri);
	free(bak);
	return ret;
}

static int lp_write_meta_slot(const lp_metadata_geometry *geo, uint32_t slot,
			      uint64_t data_start, const uint8_t *blob, uint32_t blob_len)
{
	uint64_t pri, bak;
	lp_meta_t old_p, old_b;
	int pv, bv;
	int ret = -1;

	memset(&old_p, 0, sizeof(old_p));
	memset(&old_b, 0, sizeof(old_b));
	if (slot >= geo->metadata_slot_count) {
		lp_set_error("invalid logical partition metadata slot");
		return -1;
	}
	lp_meta_slot_offsets(geo, slot, &pri, &bak);
	if (lp_meta_region_ok(pri, blob_len, data_start) != 0 ||
	    lp_meta_region_ok(bak, blob_len, data_start) != 0)
		return -1;
	pv = lp_parse_meta_at(pri, slot, geo, &old_p) == 0;
	bv = lp_parse_meta_at(bak, slot, geo, &old_b) == 0;
	if (!pv && !bv) {
		lp_set_error("no valid logical partition metadata copy");
		goto out;
	}
	if (pv && (!bv || memcmp(old_p.header.header_checksum,
				 old_b.header.header_checksum, 32) != 0)) {
		if (lp_copy_meta_raw(&old_p, pri, bak, data_start) != 0)
			goto out;
	} else if (!pv && bv) {
		if (lp_copy_meta_raw(&old_b, bak, pri, data_start) != 0)
			goto out;
	}
	if (lp_super_write(pri, blob, blob_len) != 0 ||
	    lp_super_write(bak, blob, blob_len) != 0)
		goto out;
	ret = 0;
out:
	lp_meta_free(&old_p);
	lp_meta_free(&old_b);
	return ret;
}

static uint32_t lp_select_active_slot(const lp_metadata_geometry *geo)
{
	uint32_t slot = 0;

#ifdef MTK_AB_OTA_UPDATER
	{
		const char *suffix = get_suffix();

		if (suffix) {
			if (suffix[0] == '_' && suffix[1] == 'b')
				slot = 1;
			else if (suffix[0] == 'b' && suffix[1] == '\0')
				slot = 1;
		}
	}
#endif
	if (slot >= geo->metadata_slot_count)
		slot = 0;
	return slot;
}

static uint32_t lp_resize_slot(const char *name)
{
	uint32_t slot = g_lp.active_slot;

	if (lp_name_has_suffix(name, "_b"))
		slot = 1;
	else if (lp_name_has_suffix(name, "_a"))
		slot = 0;
	if (slot >= g_lp.geo.metadata_slot_count)
		slot = 0;
	return slot;
}

static int lp_find_part(const lp_meta_t *m, const char *name, uint32_t *out)
{
	uint32_t i;

	if (!name)
		return -1;
	for (i = 0; i < m->n_parts; i++) {
		if (strcmp(m->parts[i].name, name) == 0) {
			*out = i;
			return 0;
		}
	}
	return -1;
}

static int lp_align_sector(const lp_metadata_block_device *bdev, uint64_t sector,
			   uint64_t *out)
{
	uint64_t bytes;

	if (lp_mul_u64(sector, LP_SECTOR_SIZE, &bytes) != 0 ||
	    lp_align_up(bytes, bdev->alignment, &bytes) != 0 ||
	    lp_align_up(bytes, LP_SECTOR_SIZE, &bytes) != 0)
		return -1;
	*out = bytes / LP_SECTOR_SIZE;
	return 0;
}

static int lp_interval_cmp(const void *va, const void *vb)
{
	const lp_interval_t *a = (const lp_interval_t *)va;
	const lp_interval_t *b = (const lp_interval_t *)vb;

	if (a->dev < b->dev)
		return -1;
	if (a->dev > b->dev)
		return 1;
	if (a->start < b->start)
		return -1;
	if (a->start > b->start)
		return 1;
	if (a->end < b->end)
		return -1;
	if (a->end > b->end)
		return 1;
	return 0;
}

static int lp_build_free_regions(const lp_meta_t *m, lp_interval_t **out,
				 uint32_t *out_count)
{
	uint32_t raw_count = m->n_extents + 2 * m->n_bdevs;
	lp_interval_t *raw, *free_regs;
	uint32_t i, nraw = 0, nfree = 0, n_dev;

	raw = (lp_interval_t *)malloc(raw_count * sizeof(*raw));
	free_regs = (lp_interval_t *)malloc(raw_count * sizeof(*free_regs));
	if (!raw || !free_regs) {
		lp_set_error("out of memory");
		free(raw);
		free(free_regs);
		return -1;
	}
	for (i = 0; i < m->n_extents; i++) {
		const lp_metadata_extent *e = &m->extents[i];
		uint64_t end;

		if (e->target_type != LP_TARGET_TYPE_LINEAR)
			continue;
		if (lp_add_u64(e->target_data, e->num_sectors, &end) != 0) {
			lp_set_error("logical partition extent out of bounds");
			goto fail;
		}
		raw[nraw].dev = e->target_source;
		raw[nraw].start = e->target_data;
		raw[nraw].end = end;
		nraw++;
	}
	for (n_dev = 0; n_dev < m->n_bdevs; n_dev++) {
		const lp_metadata_block_device *b = &m->bdevs[n_dev];
		uint64_t last = b->size / LP_SECTOR_SIZE;

		raw[nraw].dev = n_dev;
		raw[nraw].start = b->first_logical_sector;
		raw[nraw].end = b->first_logical_sector;
		nraw++;
		raw[nraw].dev = n_dev;
		raw[nraw].start = last;
		raw[nraw].end = last;
		nraw++;
	}
	qsort(raw, nraw, sizeof(*raw), lp_interval_cmp);
	for (i = 1; i < nraw; i++) {
		const lp_interval_t *prev = &raw[i - 1];
		const lp_interval_t *cur = &raw[i];
		uint64_t aligned;

		if (prev->dev != cur->dev)
			continue;
		if (lp_align_sector(&m->bdevs[cur->dev], prev->end, &aligned) != 0)
			continue;
		if (aligned >= cur->start)
			continue;
		free_regs[nfree].dev = cur->dev;
		free_regs[nfree].start = aligned;
		free_regs[nfree].end = cur->start;
		nfree++;
	}
	free(raw);
	*out = free_regs;
	*out_count = nfree;
	return 0;
fail:
	free(raw);
	free(free_regs);
	return -1;
}

static int lp_extend_final(const lp_meta_t *m, uint32_t pidx,
			   const lp_interval_t *free_regs, uint32_t nfree,
			   uint64_t sectors_needed, lp_metadata_extent *cand)
{
	const lp_metadata_partition *p = &m->parts[pidx];
	const lp_metadata_extent *last;
	const lp_metadata_block_device *bdev;
	uint64_t end, next, num, sectors, oend, cend;
	uint32_t idx, i;

	if (p->num_extents == 0)
		return 0;
	idx = p->first_extent_index + p->num_extents - 1;
	last = &m->extents[idx];
	if (last->target_type != LP_TARGET_TYPE_LINEAR)
		return 0;
	bdev = &m->bdevs[last->target_source];
	if (lp_add_u64(last->target_data, last->num_sectors, &end) != 0)
		return -1;
	if (lp_align_sector(bdev, end, &next) != 0)
		return 0;
	if (next == end)
		return 0;
	num = next - end;
	if (num > sectors_needed)
		num = sectors_needed;
	if (num == 0)
		return 0;
	sectors = bdev->size / LP_SECTOR_SIZE;
	if (lp_add_u64(end, num, &cend) != 0 || cend > sectors)
		return 0;
	for (i = 0; i < m->n_extents; i++) {
		const lp_metadata_extent *e = &m->extents[i];

		if (e->target_type != LP_TARGET_TYPE_LINEAR || e->target_source != last->target_source)
			continue;
		if (lp_add_u64(e->target_data, e->num_sectors, &oend) != 0)
			return -1;
		if (end < oend && e->target_data < cend)
			return 0;
	}
	for (i = 0; i < nfree; i++) {
		if (free_regs[i].dev != last->target_source)
			continue;
		if (end < free_regs[i].end && free_regs[i].start < cend)
			return 0;
	}
	cand->num_sectors = num;
	cand->target_type = LP_TARGET_TYPE_LINEAR;
	cand->target_data = end;
	cand->target_source = last->target_source;
	return 1;
}

static int lp_vec_append(lp_ext_vec_t *v, const lp_metadata_extent *e)
{
	if (v->count >= LP_MAX_EXTENTS)
		return -1;
	if (v->count == v->cap) {
		uint32_t ncap = v->cap ? v->cap * 2 : 8;
		lp_metadata_extent *nitems;

		if (ncap > LP_MAX_EXTENTS)
			ncap = LP_MAX_EXTENTS;
		nitems = (lp_metadata_extent *)malloc(ncap * sizeof(*nitems));
		if (!nitems)
			return -1;
		if (v->count)
			memcpy(nitems, v->items, v->count * sizeof(*nitems));
		free(v->items);
		v->items = nitems;
		v->cap = ncap;
	}
	v->items[v->count++] = *e;
	return 0;
}

static int lp_vec_push_merged(lp_ext_vec_t *v, const lp_metadata_extent *e)
{
	if (v->count > 0) {
		lp_metadata_extent *last = &v->items[v->count - 1];
		uint64_t last_end;

		if (last->target_type == LP_TARGET_TYPE_LINEAR &&
		    e->target_type == LP_TARGET_TYPE_LINEAR &&
		    last->target_source == e->target_source &&
		    lp_add_u64(last->target_data, last->num_sectors, &last_end) == 0 &&
		    last_end == e->target_data) {
			if (lp_add_u64(last->num_sectors, e->num_sectors,
				       &last->num_sectors) != 0)
				return -1;
			return 0;
		}
	}
	return lp_vec_append(v, e);
}

static int lp_replace_part_extents(lp_meta_t *m, uint32_t pidx,
				   const lp_ext_vec_t *vec)
{
	uint32_t old_n = m->parts[pidx].num_extents;
	uint32_t total = m->n_extents - old_n + vec->count;
	lp_metadata_extent *items;
	uint32_t i, out = 0;

	if (total > LP_MAX_EXTENTS)
		return -1;
	items = (lp_metadata_extent *)malloc((total ? total : 1) * sizeof(*items));
	if (!items)
		return -1;
	for (i = 0; i < m->n_parts; i++) {
		uint32_t first = m->parts[i].first_extent_index;
		uint32_t num = m->parts[i].num_extents;

		if (i == pidx)
			num = 0;
		m->parts[i].first_extent_index = out;
		if (i == pidx) {
			m->parts[i].num_extents = vec->count;
			if (vec->count)
				memcpy(items + out, vec->items, vec->count * sizeof(*items));
			out += vec->count;
		} else {
			if (num)
				memcpy(items + out, m->extents + first, num * sizeof(*items));
			out += num;
		}
	}
	free(m->extents);
	m->extents = items;
	m->n_extents = out;
	return 0;
}

static int lp_find_part_suffixed(const lp_meta_t *m, const char *name,
				 uint32_t slot, uint32_t *out)
{
	uint32_t idx;
	char alt[40];
	const char *suf;

	if (lp_find_part(m, name, &idx) == 0) {
		*out = idx;
		return 0;
	}
	if (lp_name_has_suffix(name, "_a") || lp_name_has_suffix(name, "_b"))
		return -1;
	if (slot == 0)
		suf = "_a";
	else if (slot == 1)
		suf = "_b";
	else
		return -1;
	if (strlen(name) + strlen(suf) + 1 > sizeof(alt))
		return -1;
	strcpy(alt, name);
	strcat(alt, suf);
	if (lp_find_part(m, alt, &idx) != 0)
		return -1;
	*out = idx;
	return 0;
}

static int lp_validate_size_change(const lp_meta_t *m, uint32_t pidx,
				   uint64_t old_size, uint64_t new_size)
{
	uint32_t gi = m->parts[pidx].group_index;
	uint64_t max_size = m->groups[gi].maximum_size;
	uint64_t used, need;

	if (new_size <= old_size || max_size == 0)
		return 0;
	if (lp_group_used(m, gi, &used) != 0) {
		lp_set_error("logical partition group is invalid");
		return -1;
	}
	need = new_size - old_size;
	if (used >= max_size || max_size - used < need) {
		lp_set_error("not enough space in logical partition group");
		return -1;
	}
	return 0;
}

static int lp_vec_copy_part(const lp_meta_t *m, uint32_t pidx, lp_ext_vec_t *vec)
{
	const lp_metadata_partition *p = &m->parts[pidx];
	uint32_t i;

	memset(vec, 0, sizeof(*vec));
	for (i = 0; i < p->num_extents; i++) {
		if (lp_vec_append(vec, &m->extents[p->first_extent_index + i]) != 0) {
			free(vec->items);
			memset(vec, 0, sizeof(*vec));
			return -1;
		}
	}
	return 0;
}

static int lp_grow_partition(lp_meta_t *m, uint32_t pidx, uint64_t aligned_size)
{
	uint64_t old_size, diff, sectors_needed, spb;
	lp_interval_t *free_regs = NULL;
	uint32_t nfree = 0, i;
	lp_ext_vec_t vec;
	lp_metadata_extent cand;
	int ext, ret = -1;

	if (lp_part_size(m, pidx, &old_size) != 0 || aligned_size <= old_size) {
		lp_set_error("invalid logical partition resize");
		return -1;
	}
	diff = aligned_size - old_size;
	if ((diff % LP_SECTOR_SIZE) != 0) {
		lp_set_error("logical partition size is not sector aligned");
		return -1;
	}
	sectors_needed = diff / LP_SECTOR_SIZE;
	spb = g_lp.geo.logical_block_size / LP_SECTOR_SIZE;
	if (spb == 0 || (sectors_needed % spb) != 0) {
		lp_set_error("logical partition size is not block aligned");
		return -1;
	}
	if (lp_build_free_regions(m, &free_regs, &nfree) != 0)
		return -1;
	if (lp_vec_copy_part(m, pidx, &vec) != 0) {
		lp_set_error("out of memory");
		goto out;
	}
	ext = lp_extend_final(m, pidx, free_regs, nfree, sectors_needed, &cand);
	if (ext < 0) {
		lp_set_error("logical partition alignment overflow");
		goto out_vec;
	}
	if (ext > 0) {
		if (lp_vec_push_merged(&vec, &cand) != 0) {
			lp_set_error("out of memory");
			goto out_vec;
		}
		sectors_needed -= cand.num_sectors;
	}
	for (i = 0; i < nfree && sectors_needed > 0; i++) {
		lp_interval_t region = free_regs[i];
		uint64_t length = region.end - region.start;
		uint64_t sectors;
		lp_metadata_extent ne;

		if ((length % spb) != 0) {
			region.end = region.start + (length / spb) * spb;
			length = region.end - region.start;
			if (length == 0)
				continue;
		}
		sectors = sectors_needed < length ? sectors_needed : length;
		if ((sectors % spb) != 0) {
			lp_set_error("logical partition region is not block aligned");
			goto out_vec;
		}
		memset(&ne, 0, sizeof(ne));
		ne.num_sectors = sectors;
		ne.target_type = LP_TARGET_TYPE_LINEAR;
		ne.target_data = region.start;
		ne.target_source = region.dev;
		if (lp_vec_push_merged(&vec, &ne) != 0) {
			lp_set_error("out of memory");
			goto out_vec;
		}
		sectors_needed -= sectors;
	}
	if (sectors_needed != 0) {
		lp_set_error("not enough free space for logical partition");
		goto out_vec;
	}
	if (lp_replace_part_extents(m, pidx, &vec) != 0) {
		lp_set_error("out of memory");
		goto out_vec;
	}
	ret = 0;
out_vec:
	free(vec.items);
out:
	free(free_regs);
	return ret;
}

static int lp_shrink_partition(lp_meta_t *m, uint32_t pidx, uint64_t aligned_size)
{
	uint64_t old_size, sectors_to_remove;
	lp_ext_vec_t vec;
	int ret = -1;

	if (lp_part_size(m, pidx, &old_size) != 0 || aligned_size >= old_size) {
		lp_set_error("invalid logical partition resize");
		return -1;
	}
	if (((old_size - aligned_size) % LP_SECTOR_SIZE) != 0) {
		lp_set_error("logical partition size is not sector aligned");
		return -1;
	}
	if (lp_vec_copy_part(m, pidx, &vec) != 0) {
		lp_set_error("out of memory");
		return -1;
	}
	if (aligned_size == 0) {
		vec.count = 0;
	} else {
		sectors_to_remove = (old_size - aligned_size) / LP_SECTOR_SIZE;
		while (sectors_to_remove > 0 && vec.count > 0) {
			lp_metadata_extent *last = &vec.items[vec.count - 1];

			if (last->num_sectors > sectors_to_remove) {
				last->num_sectors -= sectors_to_remove;
				sectors_to_remove = 0;
			} else {
				sectors_to_remove -= last->num_sectors;
				vec.count--;
			}
		}
		if (sectors_to_remove != 0) {
			lp_set_error("invalid logical partition size");
			goto out;
		}
	}
	if (lp_replace_part_extents(m, pidx, &vec) != 0) {
		lp_set_error("out of memory");
		goto out;
	}
	ret = 0;
out:
	free(vec.items);
	return ret;
}

int lp_partition_resize(const char *name, uint64_t requested_size, uint64_t *new_size)
{
	lp_meta_t m;
	uint32_t slot, pidx;
	uint64_t aligned_size, old_size, actual_size, data_start;
	uint8_t *blob = NULL;
	uint32_t blob_len = 0;
	int ret = -1;

	if (!name || !name[0] || !new_size) {
		lp_set_error("invalid logical partition resize request");
		return -1;
	}
	if (lp_ensure_loaded() != 0)
		return -1;
	slot = lp_resize_slot(name);
	memset(&m, 0, sizeof(m));
	if (lp_read_meta_slot(slot, &m) != 0)
		return -1;
	if (lp_find_part_suffixed(&m, name, slot, &pidx) != 0) {
		lp_set_error("logical partition not found");
		goto out;
	}
	if (lp_align_up(requested_size, g_lp.geo.logical_block_size, &aligned_size) != 0) {
		lp_set_error("invalid logical partition size");
		goto out;
	}
	if (lp_part_size(&m, pidx, &old_size) != 0) {
		lp_set_error("invalid logical partition size");
		goto out;
	}
	if (aligned_size == old_size) {
		*new_size = aligned_size;
		ret = 0;
		goto out;
	}
	if (aligned_size > old_size) {
		if (lp_validate_size_change(&m, pidx, old_size, aligned_size) != 0)
			goto out;
		if (lp_grow_partition(&m, pidx, aligned_size) != 0)
			goto out;
	} else {
		if (lp_shrink_partition(&m, pidx, aligned_size) != 0)
			goto out;
	}
	if (lp_part_size(&m, pidx, &actual_size) != 0 || actual_size != aligned_size) {
		lp_set_error("logical partition resize failed");
		goto out;
	}
	if (lp_sync_geometry(&g_lp.geo) != 0)
		goto out;
	if (lp_serialize_meta(&g_lp.geo, &m, &blob, &blob_len) != 0)
		goto out;
	data_start = (uint64_t)m.bdevs[0].first_logical_sector * LP_SECTOR_SIZE;
	if (lp_write_meta_slot(&g_lp.geo, slot, data_start, blob, blob_len) != 0)
		goto out;
	if (slot == g_lp.active_slot) {
		lp_meta_free(&g_lp.meta);
		g_lp.meta = m;
		memset(&m, 0, sizeof(m));
	}
	*new_size = aligned_size;
	ret = 0;
out:
	free(blob);
	lp_meta_free(&m);
	return ret;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

static int lp_ensure_loaded(void)
{
	if (g_lp.loaded > 0)
		return 0;
	if (g_lp.loaded < 0)
		return -1;
	return lp_partition_init();
}

int lp_partition_init(void)
{
	lp_meta_t meta;

	if (g_lp.loaded > 0)
		return 0;
	if (g_lp.loaded < 0)
		return -1;
	lp_meta_free(&g_lp.meta);
	memset(&g_lp, 0, sizeof(g_lp));
	g_lp_error = "";

	if (lp_resolve_super() != 0)
		goto fail;
	if (lp_read_geometry(&g_lp.geo) != 0)
		goto fail;
	g_lp.active_slot = lp_select_active_slot(&g_lp.geo);
	if (lp_read_meta_slot(g_lp.active_slot, &meta) != 0)
		goto fail;
	g_lp.meta = meta;
	g_lp.loaded = 1;
	return 0;
fail:
	lp_meta_free(&g_lp.meta);
	g_lp.loaded = -1;
	return -1;
}

static int lp_get_meta_for_slot(uint32_t slot, lp_meta_t *tmp, lp_meta_t **out)
{
	if (g_lp.loaded <= 0) {
		lp_set_error("logical partitions not initialized");
		return -1;
	}
	if (slot >= g_lp.geo.metadata_slot_count)
		slot = g_lp.active_slot;
	if (slot == g_lp.active_slot) {
		*out = &g_lp.meta;
		return 0;
	}
	memset(tmp, 0, sizeof(*tmp));
	if (lp_read_meta_slot(slot, tmp) != 0)
		return -1;
	*out = tmp;
	return 0;
}

int lp_partition_is_logical(const char *name)
{
	lp_meta_t tmp, *m;
	uint32_t slot, idx;
	int found;

	if (!name || !name[0])
		return 0;
	if (lp_ensure_loaded() != 0)
		return 0;
	slot = lp_resize_slot(name);
	if (lp_get_meta_for_slot(slot, &tmp, &m) != 0)
		return 0;
	found = lp_find_part_suffixed(m, name, slot, &idx) == 0;
	if (m == &tmp)
		lp_meta_free(&tmp);
	return found;
}

int lp_partition_get_size(const char *name, uint64_t *size)
{
	lp_meta_t tmp, *m;
	uint32_t slot, idx;
	int ret;

	if (!name || !size) {
		lp_set_error("invalid logical partition size request");
		return -1;
	}
	if (lp_ensure_loaded() != 0)
		return -1;
	slot = lp_resize_slot(name);
	if (lp_get_meta_for_slot(slot, &tmp, &m) != 0)
		return -1;
	if (lp_find_part_suffixed(m, name, slot, &idx) != 0) {
		lp_set_error("logical partition not found");
		ret = -1;
	} else if (lp_part_size(m, idx, size) != 0) {
		lp_set_error("invalid logical partition size");
		ret = -1;
	} else {
		ret = 0;
	}
	if (m == &tmp)
		lp_meta_free(&tmp);
	return ret;
}

uint32_t lp_partition_count(void)
{
	if (lp_ensure_loaded() != 0)
		return 0;
	return g_lp.meta.n_parts;
}

int lp_partition_get_info(uint32_t index, char *name, uint32_t name_len, uint64_t *size)
{
	const lp_metadata_partition *p;
	uint64_t sz;
	uint32_t len;

	if (lp_ensure_loaded() != 0)
		return -1;
	if (!name || name_len == 0 || index >= g_lp.meta.n_parts) {
		lp_set_error("invalid logical partition info request");
		return -1;
	}
	p = &g_lp.meta.parts[index];
	len = strlen(p->name);
	if (len + 1 > name_len) {
		lp_set_error("logical partition name too long");
		return -1;
	}
	if (lp_part_size(&g_lp.meta, index, &sz) != 0) {
		lp_set_error("invalid logical partition size");
		return -1;
	}
	memcpy(name, p->name, len + 1);
	if (size)
		*size = sz;
	return 0;
}

static int lp_read_exact(uint32_t region, uint64_t offset, void *buf, uint64_t len)
{
	uint8_t *p = (uint8_t *)buf;
	uint64_t end;

	if (lp_add_u64(offset, len, &end) != 0)
		return -1;
	while (len) {
		uint64_t chunk = len > LP_IO_CHUNK ? LP_IO_CHUNK : len;

		if (emmc_read(region, offset, p, chunk) != chunk)
			return -1;
		p += (uint32_t)chunk;
		offset += chunk;
		len -= chunk;
	}
	return 0;
}

static int lp_write_exact(uint32_t region, uint64_t offset, const void *buf, uint64_t len)
{
	const uint8_t *p = (const uint8_t *)buf;
	uint64_t end;

	if (lp_add_u64(offset, len, &end) != 0)
		return -1;
	while (len) {
		uint64_t chunk = len > LP_IO_CHUNK ? LP_IO_CHUNK : len;

		if (emmc_write(region, offset, (void *)p, chunk) != chunk)
			return -1;
		p += (uint32_t)chunk;
		offset += chunk;
		len -= chunk;
	}
	return 0;
}

static int lp_lookup_for_io(const char *name, lp_meta_t *tmp,
			    lp_meta_t **out_m, uint32_t *out_idx)
{
	uint32_t slot, idx;

	if (!name || !name[0]) {
		lp_set_error("invalid logical partition name");
		return -1;
	}
	if (lp_ensure_loaded() != 0)
		return -1;
	slot = lp_resize_slot(name);
	if (lp_get_meta_for_slot(slot, tmp, out_m) != 0)
		return -1;
	if (lp_find_part_suffixed(*out_m, name, slot, &idx) != 0) {
		lp_set_error("logical partition not found");
		if (*out_m == tmp)
			lp_meta_free(tmp);
		*out_m = NULL;
		return -1;
	}
	*out_idx = idx;
	return 0;
}

static int lp_do_io(const lp_meta_t *m, uint32_t pidx, uint64_t offset,
		    void *buf, uint64_t size, int is_write)
{
	const lp_metadata_partition *p;
	uint64_t part_size, pos = 0, done = 0;
	uint32_t i;

	if (lp_part_size(m, pidx, &part_size) != 0) {
		lp_set_error("invalid logical partition size");
		return -1;
	}
	if (size == 0)
		return 0;
	if (!buf) {
		lp_set_error("invalid logical partition buffer");
		return -1;
	}
	if (offset > part_size || size > part_size - offset) {
		lp_set_error(is_write ? "logical partition write out of bounds" :
					 "logical partition read out of bounds");
		return -1;
	}

	p = &m->parts[pidx];
	for (i = 0; i < p->num_extents && done < size; i++) {
		const lp_metadata_extent *e = &m->extents[p->first_extent_index + i];
		uint64_t ext_bytes, ext_start = pos, ext_end, req_start;
		uint64_t ext_off, chunk, rel, abs;
		const lp_bdev_map_t *map;

		if (lp_mul_u64(e->num_sectors, LP_SECTOR_SIZE, &ext_bytes) != 0 ||
		    lp_add_u64(ext_start, ext_bytes, &ext_end) != 0) {
			lp_set_error("logical partition extent overflow");
			return -1;
		}
		pos = ext_end;
		req_start = offset + done;
		if (req_start >= ext_end)
			continue;
		if (req_start < ext_start) {
			lp_set_error("logical partition request is invalid");
			return -1;
		}
		ext_off = req_start - ext_start;
		chunk = ext_bytes - ext_off;
		if (chunk > size - done)
			chunk = size - done;
		if (e->target_type == LP_TARGET_TYPE_ZERO) {
			if (!is_write)
				memset((uint8_t *)buf + done, 0, (size_t)chunk);
		} else if (e->target_type == LP_TARGET_TYPE_LINEAR) {
			if (e->target_source >= m->n_bdevs) {
				lp_set_error("invalid logical partition extent");
				return -1;
			}
			map = &m->maps[e->target_source];
			if (lp_mul_u64(e->target_data, LP_SECTOR_SIZE, &rel) != 0 ||
			    lp_add_u64(rel, ext_off, &rel) != 0 ||
			    lp_add_u64(map->offset, rel, &abs) != 0) {
				lp_set_error("logical partition extent overflow");
				return -1;
			}
			if (is_write) {
				if (lp_write_exact(map->region, abs,
						   (const uint8_t *)buf + done, chunk) != 0) {
					lp_set_error("logical partition write failed");
					return -1;
				}
			} else {
				if (lp_read_exact(map->region, abs,
						  (uint8_t *)buf + done, chunk) != 0) {
					lp_set_error("logical partition read failed");
					return -1;
				}
			}
		} else {
			lp_set_error("invalid logical partition extent");
			return -1;
		}
		done += chunk;
	}
	if (done != size) {
		lp_set_error(is_write ? "logical partition write out of bounds" :
					 "logical partition read out of bounds");
		return -1;
	}
	return 0;
}

int lp_partition_read(const char *name, uint64_t offset, void *buf, uint64_t size)
{
	lp_meta_t tmp, *m = NULL;
	uint32_t pidx;
	int ret;

	if (lp_lookup_for_io(name, &tmp, &m, &pidx) != 0)
		return -1;
	ret = lp_do_io(m, pidx, offset, buf, size, 0);
	if (m == &tmp)
		lp_meta_free(&tmp);
	return ret;
}

int lp_partition_write(const char *name, uint64_t offset, const void *buf, uint64_t size)
{
	lp_meta_t tmp, *m = NULL;
	uint32_t pidx;
	int ret;

	if (lp_lookup_for_io(name, &tmp, &m, &pidx) != 0)
		return -1;
	ret = lp_do_io(m, pidx, offset, (void *)buf, size, 1);
	if (m == &tmp)
		lp_meta_free(&tmp);
	return ret;
}

int lp_partition_erase(const char *name)
{
	lp_meta_t tmp, *m = NULL;
	uint32_t pidx, i;
	const lp_metadata_partition *p;
	int ret = 0;

	if (lp_lookup_for_io(name, &tmp, &m, &pidx) != 0)
		return -1;
	p = &m->parts[pidx];
	for (i = 0; i < p->num_extents && ret == 0; i++) {
		const lp_metadata_extent *e = &m->extents[p->first_extent_index + i];
		const lp_bdev_map_t *map;
		uint64_t bytes, rel, abs, done = 0;

		if (e->target_type == LP_TARGET_TYPE_ZERO)
			continue;
		if (e->target_type != LP_TARGET_TYPE_LINEAR || e->target_source >= m->n_bdevs) {
			lp_set_error("invalid logical partition extent");
			ret = -1;
			break;
		}
		map = &m->maps[e->target_source];
		if (lp_mul_u64(e->num_sectors, LP_SECTOR_SIZE, &bytes) != 0 ||
		    lp_mul_u64(e->target_data, LP_SECTOR_SIZE, &rel) != 0 ||
		    lp_add_u64(map->offset, rel, &abs) != 0) {
			lp_set_error("logical partition extent overflow");
			ret = -1;
			break;
		}
		while (done < bytes) {
			uint64_t chunk = bytes - done;
			uint64_t pos;

			if (chunk > LP_IO_CHUNK)
				chunk = LP_IO_CHUNK;
			if (lp_add_u64(abs, done, &pos) != 0 ||
			    emmc_erase(map->region, pos, chunk) != 0) {
				lp_set_error("logical partition erase failed");
				ret = -1;
				break;
			}
			done += chunk;
		}
	}
	if (m == &tmp)
		lp_meta_free(&tmp);
	return ret;
}

const char *lp_partition_last_error(void)
{
	return g_lp_error;
}

#endif /* LP_PARTITION_SUPPORT */

