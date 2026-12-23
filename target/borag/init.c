/*
 * Copyright (c) 2009, Google Inc.
 * All rights reserved.
 * Copyright (c) 2009-2012, Code Aurora Forum. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *  * Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 *  * Neither the name of Google, Inc. nor the names of its contributors
 *    may be used to endorse or promote products derived from this
 *    software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
 * COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
 * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS
 * OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
 * AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT
 * OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <debug.h>
#include <reg.h>
#include <target.h>
#include <platform/mt_reg_base.h>
#include <platform/boot_mode.h>
#include <target/cust_key.h>
#include <platform/mt_gpt.h>
#include <platform/mt_rtc.h>
#include <platform/mtk_key.h>
#include <platform/mt_gpio.h>
#include <boot_menu.h>

extern void dmb(void);

void target_early_init(void)
{
}

void target_init(void)
{
}

unsigned board_machtype(void)
{
  return MACH_TYPE;
}

/* Do any target specific intialization needed before entering fastboot mode */
void target_fastboot_init(void)
{
  /*
   * Draw the CosmicLK fastboot screen.  Without this the panel keeps
   * whatever boot_menu_select() cleared to (black) until the phone
   * reboots, which is what the stock LK does.
   */
  novalk_fastboot_ui_show();
}

extern BOOTMODE g_boot_mode;

/*
 * Motorola Moto E22 / borag key detection.
 *
 * Pressing VOLUME DOWN (kpd matrix bit 1, the download key) while the
 * LK starts requests fastboot.  VOLUME UP (PMIC home / recovery key 17)
 * is handled by boot_mode_select() as the recovery button and opens the
 * boot menu.
 */
BOOL fastboot_trigger(void)
{
  ulong begin = get_timer(0);
  dprintf(INFO,"\n Check FASTBOOT\n");

/*Check Fastboot RTC bit*/
  if(Check_RTC_PDN1_bit13())
  {
    dprintf(INFO,"[FASTBOOT] reboot to boot loader\n");
    g_boot_mode = FASTBOOT;
    Set_Clr_RTC_PDN1_bit13(false);
    return TRUE;
  }

  dprintf(INFO,"Wait 500ms for special keys\n");

  while(get_timer(begin)<500)
  {
    if(mtk_detect_key(MT65XX_MENU_OK_KEY))
    {
      dprintf(INFO,"[FASTBOOT]Key Detect (vol down)\n");
      g_boot_mode = FASTBOOT;
      return TRUE;
    }
  }

  return FALSE;
}
