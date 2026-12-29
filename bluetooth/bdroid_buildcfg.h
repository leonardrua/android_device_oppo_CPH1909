/*
 *
 *  Copyright (c) 2013, The Linux Foundation. All rights reserved.
 *  Not a Contribution, Apache license notifications and license are retained
 *  for attribution purposes only.
 *
 * Copyright (C) 2012 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef _BDROID_BUILDCFG_H
#define _BDROID_BUILDCFG_H

/* Default local device name shown to other Bluetooth devices. */
#define BTM_DEF_LOCAL_NAME   "OPPO A5s"

/*
 * MediaTek MT6765 connectivity subsystem (CONSYS_6765 combo chip over STP;
 * FM is MT6631_FM per a46_defconfig, MT7668 is not used on this device).
 * The stock stack is libbt-vendor from the 8.1 vendor tree, so vendor-
 * specific BLE extensions are enabled.
 */
#define BLE_VND_INCLUDED     TRUE

/* Wide-band speech (mSBC) is disabled for bring-up: the AOSP 10 HFP AG
 * stack negotiates mSBC by default (DISABLE_WBS defaults FALSE in
 * system/bt/internal_include/bt_target.h); the legacy BTIF_HF_WBS_PREFERRED
 * macro is only used by the HFP client. Force narrowband CVSD so the MTK
 * controller/firmware uses the simplest supported SCO path. */
#define DISABLE_WBS           TRUE
#define BTIF_HF_WBS_PREFERRED FALSE

/* Do not use HCI Enhanced Setup Synchronous Connection. Some MTK combo
 * firmware advertises eSCO support but rejects the Q stack's enhanced SCO
 * parameters, so SCO never opens and call audio stays on the phone speaker.
 * The default in bt_target.h is TRUE ("work around a controller bug that
 * reports supporting enhanced synchronous commands"). */
#define BTM_SCO_ENHANCED_SYNC_ENABLED FALSE

/* ACL connection limit (matches the Q stack default of 7). */
#define MAX_ACL_CONNECTIONS  7

/*
 * Delay before the stack finishes disabling, in milliseconds.  The MTK
 * firmware needs longer than the AOSP default (200 ms) to shut down
 * cleanly; coming back up too early wedges the next enable.
 */
#define BTA_DISABLE_DELAY    1000

#endif
