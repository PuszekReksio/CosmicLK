/*
 * NovaLK boot menu lock: persistent credential storage.
 *
 * The credential (a PIN or an unlock pattern) is never stored.  Only a
 * salted, iterated SHA-256 digest is kept, together with the credential
 * type and a failed attempt counter.
 *
 * Where the data lives
 * --------------------
 * In the last two sectors of the "lk" partition, i.e. behind the end of the
 * bootloader image itself, so it survives reboots (and even LK updates that
 * do not erase the whole partition).  Two copies are written alternately,
 * each with a sequence number and a CRC, so an interrupted write can never
 * destroy the previous good record.
 *
 * Before the first write the code proves that the area is really free: the
 * image header must be valid and the last 8 KiB of the partition (outside
 * the record slots) must be blank.  If that cannot be shown the store is
 * reported as not writable and nothing is ever written.
 */
#ifndef NOVALK_LOCK_STORE_H
#define NOVALK_LOCK_STORE_H

#include <platform/mt_typedefs.h>

/* Partition that carries the records.  Change here to relocate them. */
#ifndef NOVALK_LOCK_PART
#define NOVALK_LOCK_PART	"lk"
#endif

#define LOCK_NONE	0
#define LOCK_PIN	1
#define LOCK_PATTERN	2

#define LOCK_PIN_MIN	4
#define LOCK_PIN_MAX	8
#define LOCK_PAT_MIN	4
#define LOCK_PAT_MAX	9

/* A credential is a string of digits '0'..'9' (pattern: node numbers 0..8). */

/* Load the stored state.  Never fails hard: on errors protection is off. */
void lockstore_init(void);

/* 1 when the last lockstore_init() could not read the store. */
int lockstore_read_failed(void);

/* 1 when a credential is set and protection is active. */
int lockstore_enabled(void);

/* LOCK_PIN / LOCK_PATTERN while enabled, LOCK_NONE otherwise. */
int lockstore_type(void);

/* 1 when records can be written safely on this device. */
int lockstore_writable(void);

/* 1 if the credential matches the stored one (constant time compare). */
int lockstore_verify(const char *cred);

/* Store a new credential and enable protection.  0 on success. */
int lockstore_set(int type, const char *cred);

/* Disable protection and forget the credential.  0 on success. */
int lockstore_clear(void);

/* Failed attempts since the last successful unlock (persistent). */
u32 lockstore_fail_count(void);
void lockstore_note_fail(void);
void lockstore_note_ok(void);

int lockstore_cred_valid(int type, const char *cred);

#define NOVALK_THEME_COUNT	7

/* Display time settings (applied on top of the UTC hardware RTC). */
#define NOVALK_TZ_MIN_MIN	(-720)	/* UTC-12:00 */
#define NOVALK_TZ_MAX_MIN	840	/* UTC+14:00 */
#define NOVALK_TZ_STEP_MIN	30
#define NOVALK_TZ_DEFAULT_MIN	(-480)	/* UTC-08:00 */
#define NOVALK_AUTOBOOT_SYSTEM	0
#define NOVALK_AUTOBOOT_FASTBOOT	1
#define NOVALK_AUTOBOOT_COUNT	2
#define NOVALK_KEYACT_NONE	0
#define NOVALK_KEYACT_SYSTEM	1
#define NOVALK_KEYACT_RECOVERY	2
#define NOVALK_KEYACT_FASTBOOT	3
#define NOVALK_KEYACT_MENU	4
#define NOVALK_KEYACT_COUNT	5
#define NOVALK_BOOT_VIB_ON	1
#define NOVALK_BOOT_VIB_OFF	2
#define NOVALK_CAT_ANIM_ON	1
#define NOVALK_CAT_ANIM_OFF	2
#define NOVALK_GLOW_ON	1
#define NOVALK_GLOW_OFF	2
/* boot_vib: 0 = unset (registro viejo) => ON efectivo (comportamiento stock) */

struct novalk_prefs {
	u32 magic;
	u8  theme_id;
	u8  brightness;
	u8  haptics;
	u8  boot_timeout;
	u8  touch_diag;
	u8  snake_walls;
	u16 snake_best;
	u16 game2048_best;
	u16 pacman_best;
	u8  clock_12h;
	u8  status_bar_offset;
	u8  haptic_level;
	s16 tz_offset_min;
	u8  language;
	u8  boot_slot;
	u8  esd_disable;
	u8  auto_boot_dest;
	u8  boot_vib;
	u8  boot_vib_level;
	u16 boot_vib_ms;
	u8  boot_cat_anim;
	u8  title_glow;
#define NOVALK_COINS_UNLIMITED 9999u
	u16 coins_total __attribute__((packed));
	u8  key_pwr_volup;
	u8  key_pwr_voldn;
	u8  key_pwr_both;
	u8  key_pwr;
	u8  key_pwr_dangerous;
};

#define NOVALK_BOOT_VIB_MS_DEF	90
#define NOVALK_BOOT_VIB_MS_MIN	10
#define NOVALK_BOOT_VIB_MS_MAX	300
#define NOVALK_BOOT_VIB_LEVEL_MIN	15

static inline int novalk_boot_vib_level_eff(const struct novalk_prefs *p)
{
	int v = p->boot_vib_level ? p->boot_vib_level : p->haptic_level;

	if (v <= 0)
		return 0;
	if (v < NOVALK_BOOT_VIB_LEVEL_MIN)
		v = NOVALK_BOOT_VIB_LEVEL_MIN;
	if (v > 100)
		v = 100;
	return v;
}

static inline int novalk_boot_vib_ms_eff(const struct novalk_prefs *p)
{
	int v = p->boot_vib_ms ? p->boot_vib_ms : NOVALK_BOOT_VIB_MS_DEF;

	if (v < NOVALK_BOOT_VIB_MS_MIN)
		v = NOVALK_BOOT_VIB_MS_MIN;
	if (v > NOVALK_BOOT_VIB_MS_MAX)
		v = NOVALK_BOOT_VIB_MS_MAX;
	return v;
}

static inline int novalk_cat_anim_enabled(const struct novalk_prefs *p)
{
	return p->boot_cat_anim != NOVALK_CAT_ANIM_OFF;
}

static inline int novalk_glow_enabled(const struct novalk_prefs *p)
{
	return p->title_glow != NOVALK_GLOW_OFF;
}

void lockstore_get_prefs(struct novalk_prefs *out);
int  lockstore_save_prefs(const struct novalk_prefs *in);

#endif /* NOVALK_LOCK_STORE_H */
