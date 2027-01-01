/* Copyright Statement:
*
* This software/firmware and related documentation ("MediaTek Software") are
* protected under relevant copyright laws. The information contained herein
* is confidential and proprietary to MediaTek Inc. and/or its licensors.
* Without the prior written permission of MediaTek inc. and/or its licensors,
* any reproduction, modification, use or disclosure of MediaTek Software,
* and information contained herein, in whole or in part, shall be strictly prohibited.
*/
/* MediaTek Inc. (C) 2019. All rights reserved. */
#if !defined (__BOOT_MENU_H__)
#define __BOOT_MENU_H__

#define NOVALK_CREDIT_PREFIX	"Developed by "
#define NOVALK_CREDIT_NAME	"Puszek/elmendezz"

/* CosmicLK user-facing brand strings (the internal nova_ and novalk_
 * symbol names are kept for fork history compatibility). */
#define COSMICLK_BRAND_A	"Cosmic"
#define COSMICLK_BRAND_B	"LK"

#ifdef TARGET_BORAG
#define COSMICLK_DEVICE_SHORT	"MOTO E22"
#define COSMICLK_DEVICE		"MOTOROLA MOTO E22"
#define COSMICLK_DEVICE_ID	"MOTOROLA MOTO E22  -  XT2239"
#define COSMICLK_DEVICE_FULL	"Motorola Moto E22 (borag)"
#else
#define COSMICLK_DEVICE_SHORT	"REALME C21"
#define COSMICLK_DEVICE		"REALME C21  -  RMX3201"
#define COSMICLK_DEVICE_ID	"REALME C21  -  RMX3201"
#define COSMICLK_DEVICE_FULL	"Realme C21 (RMX3201)"
#endif

void boot_menu_select(void);

int novalk_combo_apply(void);
extern int novalk_combo_direct_boot;

/* Soft fastboot exit (no reset): requester sets the mode (or
 * NOVALK_FB_EXIT_MENU), the fastboot handler thread notices, signals
 * completion, and mt_boot_init continues on the main thread. */
#define NOVALK_FB_EXIT_MENU	(-1)
extern volatile int g_fastboot_exit_request;
extern volatile int g_fastboot_exit_to_menu;
extern volatile int g_fastboot_handler_done;
void novalk_fastboot_soft_exit(int boot_mode);
void novalk_fastboot_ui_hide(void);

void novalk_snake_play(int touch_ok);
void novalk_pacman_play(int touch_ok);

void novalk_lock_gate(int touch_ok);
void novalk_lock_settings(int touch_ok);

void novalk_os_run(int touch_ok);
int  novalk_os_run_ex(int touch_ok);

int novalk_consys_probe(char (*lines)[46], int max, int *count);
int novalk_consys_stage2(char (*lines)[46], int max, int *count);
int novalk_consys_stage3(char (*lines)[46], int max, int *count);
int novalk_consys_stage4(char (*lines)[46], int max, int *count);

void novalk_fastboot_ui_show(void);
void novalk_fastboot_ui_usb(int online);
void novalk_fastboot_ui_cat(void);
void novalk_fastboot_ui_busy(int busy);
int  novalk_fastboot_ui_active(void);
void novalk_fastboot_ui_transfer_begin(unsigned long long total);
void novalk_fastboot_ui_transfer_update(unsigned long long done,
					unsigned long long total);
void novalk_fastboot_ui_transfer_advance(unsigned long long bytes);
void novalk_fastboot_ui_transfer_end(int ok, const char *msg);
void novalk_fastboot_ui_flash_plan(unsigned long long total, const char *name);
void novalk_fastboot_ui_flash_finish(void);
unsigned novalk_fastboot_ui_transfer_paints(void);
unsigned novalk_fastboot_ui_transfer_events(void);
/* Refresh the status-bar clock while waiting for the next USB command. */
void novalk_fastboot_ui_tick(void);
unsigned novalk_fastboot_ui_clock_paints(void);
const char *novalk_fastboot_ui_clock_last(void);
/* Ask for the PIN/pattern, once per power-on, if a lock is set. */
void novalk_lock_check(void);
void novalk_fastboot_ui_cmd(const char *cmd);

#endif /* __BOOT_MENU_H__ */
