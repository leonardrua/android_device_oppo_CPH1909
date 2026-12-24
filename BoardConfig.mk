#
# Copyright (C) 2026 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0
#

DEVICE_PATH := device/oppo/CPH1909

# Device profile
#
#   - A-only: one system/vendor slot, no slotselect in the fstab, no
#     AB_OTA_UPDATER and no A/B boot control.
#   - Non-system-as-root boot: the legacy boot image carries a ramdisk and
#     BOARD_BUILD_SYSTEM_ROOT_IMAGE is intentionally unset. Android 10 still
#     builds system.img in the system-as-root layout (root files are merged
#     into it), but first-stage init mounts that image at /system and pivots
#     the root to it.
#   - Legacy Treble: the vendor interface is O-MR1 (API 27, FCM level 2), so
#     manifest.xml declares target-level="2"; the build itself uses full VNDK
#     (BOARD_VNDK_VERSION := current, below).
#
# Architecture
TARGET_ARCH := arm64
TARGET_ARCH_VARIANT := armv8-a
TARGET_CPU_ABI := arm64-v8a
TARGET_CPU_ABI2 :=
TARGET_CPU_VARIANT := generic
TARGET_CPU_VARIANT_RUNTIME := cortex-a53

TARGET_2ND_ARCH := arm
TARGET_2ND_ARCH_VARIANT := armv8-a
TARGET_2ND_CPU_ABI := armeabi-v7a
TARGET_2ND_CPU_ABI2 := armeabi
TARGET_2ND_CPU_VARIANT := generic
TARGET_2ND_CPU_VARIANT_RUNTIME := cortex-a53

TARGET_USES_64_BIT_BINDER := true

# Bootloader / platform
TARGET_BOARD_PLATFORM := mt6765
TARGET_BOARD_PLATFORM_GPU := PowerVR-GE8320
TARGET_BOOTLOADER_BOARD_NAME := mt6765
BOARD_HAS_MTK_HARDWARE := true
BOARD_USES_MTK_HARDWARE := true
MTK_HARDWARE := true
TARGET_NO_BOOTLOADER := true
TARGET_NO_RADIOIMAGE := true

# Kernel
#
# The kernel is built from the checked-out source tree at kernel/oppo/CPH1909,
# not from a stock prebuilt payload. Keep the source and config explicit so the
# build compiles the OPPO/MediaTek 4.9 tree and the
# generated_kernel_includes step can run `make -C $(TARGET_KERNEL_SOURCE)
# headers_install` for generated_kernel_headers.
# TARGET_PREBUILT_KERNEL is deliberately never set here: the device tree carries
# no kernel image, and LineageOS clears TARGET_KERNEL_SOURCE when it is.
TARGET_KERNEL_ARCH := arm64
TARGET_KERNEL_HEADER_ARCH := arm64
BOARD_KERNEL_IMAGE_NAME := Image.gz-dtb
TARGET_KERNEL_SOURCE := kernel/oppo/CPH1909
# The kernel build uses the A.46 firmware defconfig (a46_defconfig), matching
# the A.46 baseline the kernel/oppo/CPH1909 lineageos branch carries.
TARGET_KERNEL_CONFIG := a46_defconfig
TARGET_KERNEL_CLANG_COMPILE := false
TARGET_KERNEL_CROSS_COMPILE_PREFIX := $(abspath .)/prebuilts/gcc/linux-x86/aarch64/gcc-linaro-6.3.1-2017.05/bin/aarch64-linux-gnu-
TARGET_KERNEL_ADDITIONAL_FLAGS += ODM_WT_EDIT=yes
# Stock build.sh also exports VENDOR_EDIT=1. Without it the kernel builds
# with LED_FULL=255 (include/linux/leds.h non-VENDOR_EDIT branch), capping
# lcd-backlight at 255 of the panel's 2047 range -- noticeably dimmer than
# stock. With it, LED_FULL=2047 as on stock. (No CRC-relevant branches in
# module.h/xgf headers, so shipped modules keep their modversions CRCs.)
TARGET_KERNEL_ADDITIONAL_FLAGS += VENDOR_EDIT=1

# Values decoded from the stock legacy boot image (header v0).
BOARD_KERNEL_BASE := 0x40078000
BOARD_KERNEL_OFFSET := 0x00008000
BOARD_RAMDISK_OFFSET := 0x14f88000
BOARD_KERNEL_TAGS_OFFSET := 0x13f88000
BOARD_KERNEL_PAGESIZE := 2048

# androidboot.hardware=mt6765 gives us ro.hardware=mt6765. Second-stage init
# uses it to import the stock /vendor/etc/init/hw/init.mt6765.rc:
#   import /vendor/etc/init/hw/init.${ro.hardware}.rc
# Every MediaTek service and the mount_all for this device live in that file,
# and fs_mgr uses the same property to locate /vendor/etc/fstab.mt6765.
#
# First-stage mount does not depend on it here: init prefers the kernel DT
# fstab, which is present in mt6765.dts (see fstab.mt6765 for the full path).
# Without the property, however, second-stage init has no MediaTek services and
# the device boots to an empty init and hangs.
#
# BRING-UP ONLY -- remove androidboot.selinux before shipping. Initial bring-up
# builds run SELinux in permissive mode so early boot can get past policy gaps.
# init reads androidboot.selinux from the kernel command line
# (StatusFromCmdline() in system/core/init/selinux.cpp) and switches the policy
# to permissive before any actions run, which also makes the permissive domains
# in sepolicy/vendor/device.te redundant. Only builds compiled with
# ALLOW_PERMISSIVE_SELINUX -- debuggable builds, i.e. userdebug/eng (the CI
# default is userdebug) -- honour this; user builds ignore it.
#
# The token is kept in the middle of the cmdline, not appended at the end.
# Stock OPPO LK copies only the leading tokens of the boot.img header cmdline:
# in the captured runtime cmdline the fourth token arrived as a bare
# "androidboot." and the fifth was dropped entirely, so a trailing
# androidboot.selinux=permissive never reached init.
BOARD_KERNEL_CMDLINE := bootopt=64S3,32N2,64N2 androidboot.selinux=permissive androidboot.hardware=mt6765

BOARD_MKBOOTIMG_ARGS += --kernel_offset $(BOARD_KERNEL_OFFSET)
BOARD_MKBOOTIMG_ARGS += --ramdisk_offset $(BOARD_RAMDISK_OFFSET)
BOARD_MKBOOTIMG_ARGS += --tags_offset $(BOARD_KERNEL_TAGS_OFFSET)
BOARD_MKBOOTIMG_ARGS += --header_version 0

# Partitions (bytes, from the supplied MT6765 eMMC scatter file)
BOARD_FLASH_BLOCK_SIZE := 131072
BOARD_BOOTIMAGE_PARTITION_SIZE := 33554432
BOARD_RECOVERYIMAGE_PARTITION_SIZE := 67108864
BOARD_SYSTEMIMAGE_PARTITION_SIZE := 4513071104
BOARD_VENDORIMAGE_PARTITION_SIZE := 1409286144
BOARD_ODMIMAGE_PARTITION_SIZE := 268435456
BOARD_CACHEIMAGE_PARTITION_SIZE := 268435456
BOARD_USERDATAIMAGE_PARTITION_SIZE := 3221225472

BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_ODMIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_CACHEIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := ext4

TARGET_USERIMAGES_USE_EXT4 := true
TARGET_USERIMAGES_USE_F2FS := true
TARGET_USES_MKE2FS := true
BOARD_HAS_LARGE_FILESYSTEM := true

# Separate /vendor and /odm partitions.
#
# build/make requires TARGET_COPY_OUT_VENDOR == vendor whenever
# BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE is set, and TARGET_COPY_OUT_ODM == odm
# whenever BOARD_ODMIMAGE_FILE_SYSTEM_TYPE is set; anything else is a hard error
# in core/board_config.mk.
TARGET_COPY_OUT_VENDOR := vendor
TARGET_COPY_OUT_ODM := odm

# Metadata partition: FDE key storage on this device.
BOARD_USES_METADATA_PARTITION := true

# Directories that must exist in the root of the system image so that
# second-stage init has somewhere to mount the extra MediaTek partitions
# listed in fstab.mt6765 (/opporeserve and friends live at the filesystem root,
# not under /vendor).
BOARD_ROOT_EXTRA_FOLDERS := opporeserve custom

# The stock MTK init.mt6765.rc loaded the FPSGO companion module from
# /lib/modules/fpsgo.ko. Android 10's system image root has no /lib, and rather
# than add a legacy /lib -> /system/lib alias for a single insmod line, the
# vendor rc is pointed at the real path (/system/lib/modules/fpsgo.ko) where
# device.mk installs it. See the note in the vendor tree's init.mt6765.rc.
#
# /persist is a legacy alias for the `persist` partition, which the fstab
# mounts at /vendor/persist. The stock 8.1 init.mt6765.rc creates the alias at
# `on init` (symlink /vendor/persist /persist) and the stock blobs use the
# /persist/... spelling -- camera calibration (libcamwaist / westalgo),
# mcRegistry failure records and the silead fingerprint store. Android 10's
# rootdir does not create /persist, and unlike a directory it cannot be made
# with BOARD_ROOT_EXTRA_FOLDERS, so the root symlink is declared here. Format
# is <target>:<link_name>.
BOARD_ROOT_EXTRA_SYMLINKS := /vendor/persist:persist
#
# Encryption: the device ships FDE, backed by the Trustonic Kinibi TEE, not FBE.
# Android 10 still supports FDE for legacy devices. The fstab uses
# `encryptable=` (not the stock `forceencrypt=`) so an already-encrypted /data is
# decrypted through the metadata key while an unencrypted /data is mounted as-is
# instead of being force-encrypted on first boot. Nothing here enables FBE.

# Verified boot: the bootloader is locked to OPPO's keys and this build is not
# signed by them, so neither dm-verity nor AVB can be satisfied. This is a
# non-A/B device with no vbmeta partition.
BOARD_AVB_ENABLE := false

# Vendor security patch level
#
# The stock CPH1909 system build.prop reports
# ro.build.version.security_patch=2021-04-05 and the 8.1 vendor blobs it supplies
# are frozen at that level. Declaring it makes ro.vendor.build.security_patch
# report the truth instead of the AOSP default.
VENDOR_SECURITY_PATCH := 2021-04-05

# Display
TARGET_SCREEN_DENSITY := 320

# HIDL / VINTF
#
# This is a legacy-Treble device: the vendor interface is O-MR1 (FCM level 2),
# matching PRODUCT_SHIPPING_API_LEVEL=27. manifest.xml declares
# target-level="2", so the Android 10 framework validates the vendor HALs
# against the frozen O-MR1 framework compatibility matrix. That matrix will
# otherwise be selected at runtime from ro.product.first_api_level=27, and
# assemble_vintf infers the same level at build time when the attribute is
# missing, so declaring it explicitly is the honest description.
#
# The stock 8.1 compatibility_matrix.xml (the old vendor->framework device
# matrix) is deliberately not shipped: it was written for the 8.1 framework and
# would reject Android 10. Only the device manifest is supplied.
DEVICE_MANIFEST_FILE := $(DEVICE_PATH)/manifest.xml
DEVICE_MATRIX_FILE := $(DEVICE_PATH)/compatibility_matrix.xml

# VNDK
#
# Full VNDK, matching xiaomi-lotus-devs commit a53267f. Lotus is also mt6765
# and also 8.1-launched (inherits product/product_launched_with_o_mr1.mk, same
# as lineage_CPH1909.mk), so the old "8.1 means VNDK-lite" assumption does not
# hold: Lotus runs LOS 17.1 with BOARD_VNDK_VERSION := current.
#
# The 8.1 blobs' non-VNDK dependencies are covered by LLNDK, which the vendor
# namespace can always load: libsync and libnativewindow are llndk_library in
# LOS 17.1, and libui/libgui are vndk-enabled. Vendor-local libraries stay in
# /vendor/${LIB}.
#
# Residual risk to confirm on a booted image: the vendor namespace only searches
# /odm/${LIB} and /vendor/${LIB} plus the VNDK/LLNDK sets (ld.config.txt
# [vendor] section), so any blob needing a /system library that is neither
# LLNDK nor VNDK will fail to load. Check with:
#   adb shell cat /linkerconfig/ld.config.txt | sed -n '/\[vendor\]/,/^\[/p'
#   adb logcat -b all | grep -i 'linker\|library .* not found'
BOARD_VNDK_VERSION := current

# Audio
USE_XML_AUDIO_POLICY_CONF := 1
AUDIOSERVER_MULTILIB := 32

# WiFi
#
# wpa_supplicant and libwifi-hal.so are NOT built from source: the vendor
# tree already ships vendor/bin/hw/wpa_supplicant and
# vendor/lib64/libwifi-hal.so (the stock 8.1 binaries, built against the MTK
# driver). BOARD_WPA_SUPPLICANT_PRIVATE_LIB is left unset because its usual
# MTK value, lib_driver_cmd_mt66xx, has no source in this tree --
# LineageOS's mt6735 device carries one as a prebuilt .a, this tree does
# not -- so naming it would point the supplicant build at a module that
# cannot be built. Hostapd is the exception: the AOSP HIDL service is built
# from source (below), with BOARD_HOSTAPD_PRIVATE_LIB likewise unset so it
# links the ANDROID_LIB_STUB generic nl80211 driver_cmd instead.
#
# BOARD_WLAN_DEVICE is deliberately NOT set to MediaTek, which is what an MTK
# device would normally use. frameworks/opt/net/wifi/libwifi_hal/Android.mk:99
# turns that value into LIB_WIFI_HAL := libwifi-hal-mt66xx (line 101), and that
# static library has no source or prebuilt in this tree, so vendorimage died
# with
#   ninja: 'STATIC_LIBRARIES/libwifi-hal-mt66xx_intermediates/export_includes',
#   needed by '.../SHARED_LIBRARIES/libwifi-hal_intermediates/export_includes',
#   missing and no known rule to make it
#
# Leaving it unset selects LIB_WIFI_HAL := libwifi-hal-fallback (Android.mk:88),
# whose init_wifi_vendor_hal_func_table returns WIFI_ERROR_NOT_SUPPORTED
# (wifi_hal_fallback.cpp). That costs nothing here: the platform's libwifi-hal
# is only built if something depends on it, and nothing in this product does --
# the MTK combo is driven by the stock android.hardware.wifi@1.0-service, which
# resolves libwifi-hal.so by SONAME at runtime and gets the vendor blob
# (vendor/lib64/libwifi-hal.so), the one that exports
# android::wifi_system::HalTool::InitFunctionTable.
#
# The MTK combo chip is still driven through the WIFI_DRIVER_* values below and
# /dev/wmtWifi. None of those, nor WIFI_HIDL_FEATURE_DUAL_INTERFACE, is gated on
# BOARD_WLAN_DEVICE -- the only readers of that variable in this tree are the
# libwifi_hal switch and the qcom/bcm/wpa_supplicant blocks, none of which apply.
#
# WPA_SUPPLICANT_VERSION is deliberately unset as well. Setting it to VER_0_8_X
# makes external/wpa_supplicant_8/Android.mk:3-9 include
# wpa_supplicant/Android.mk, which builds a platform supplicant and installs it
# over the stock /vendor/bin/hw/wpa_supplicant. That build cannot link here:
# with BOARD_WPA_SUPPLICANT_DRIVER unset there is no CONFIG_DRIVER_NL80211, so
# src/drivers/drivers.mk:45 never sets NEED_AP_MLME, wpa_supplicant/Android.mk:
# 928-935 therefore omits src/ap/ieee802_11.c, and the CONFIG_AP/CONFIG_SAE/
# CONFIG_OWE objects enabled by android.config:473/540/546 reference
# auth_sae_process_commit, sae_clear_retransmit_timer and owe_assoc_req_process.
# The stock vendor binary is the one init.connectivity.rc starts and it is built
# against the MTK driver, so leave this variable unset.
WIFI_DRIVER_FW_PATH_PARAM := "/dev/wmtWifi"
WIFI_DRIVER_FW_PATH_STA := STA
WIFI_DRIVER_FW_PATH_AP := AP
WIFI_DRIVER_FW_PATH_P2P := P2P
WIFI_DRIVER_STATE_CTRL_PARAM := "/dev/wmtWifi"
WIFI_DRIVER_STATE_ON := "1"
WIFI_DRIVER_STATE_OFF := "0"
WIFI_HIDL_FEATURE_DUAL_INTERFACE := true

# Build the AOSP hostapd HIDL service (module "hostapd",
# /vendor/bin/hw/hostapd) so the framework finds
# android.hardware.wifi.hostapd@1.0/@1.1::IHostapd/default. manifest.xml
# declares version 1.1 so HostapdHal::isV1_1() resolves the lazy service and
# calls addAccessPoint_1_1(). The stock daemon binary only registers the
# vendor.mediatek fqname, which AOSP WifiNative never looks up, so SoftAP
# could never start. Building the hostapd module without replacing the stock
# supplicant needs patches/0009, which decouples hostapd/Android.mk from
# WPA_SUPPLICANT_VERSION in wpa_supplicant_8 (the supplicant itself stays the
# stock binary, as described above).
BOARD_HOSTAPD_DRIVER := NL80211

# Bluetooth
BOARD_HAVE_BLUETOOTH_MTK := true
BOARD_BLUETOOTH_BDROID_BUILDCFG_INCLUDE_DIR := $(DEVICE_PATH)/bluetooth

# Camera
TARGET_USES_MEDIA_EXTENSIONS := true

# Graphics / EGL (PowerVR GE8320)
USE_OPENGL_RENDERER := true
NUM_FRAMEBUFFER_SURFACE_BUFFERS := 3
TARGET_USES_HWC2 := true
BOARD_USES_GRALLOC1 := true
MTK_GRAPHICS_EXT := true

# DRM
TARGET_ENABLE_MEDIADRM_64 := true

# GPS
BOARD_USES_MTK_GPS := true

# RIL / Telephony
BOARD_HAS_MTK_RIL := true
ENABLE_VENDOR_RIL_SERVICE := true

# Tethering
#
# netd's TetherController::setForwardRules() installs two raw-table rules per
# tethered interface using the iptables CT target:
#
#   -A tetherctrl_raw_PREROUTING -p tcp --dport 21   -i ap0 -j CT --helper ftp
#   -A tetherctrl_raw_PREROUTING -p tcp --dport 1723 -i ap0 -j CT --helper pptp
#
# This kernel's defconfig leaves CONFIG_NETFILTER_XT_TARGET_CT unset, so
# iptables-restore rejects them ("line 16 failed"). netd treats any failure of
# the whole tether batch as fatal, unwinds the NAT/forward rules and returns
# ENODEV; Tethering logs "ERROR Exception enabling NAT ... No such device",
# SoftApManager tears the AP down and the hotspot never starts. LineageOS
# 17.1's netd has a build flag that omits these two conntrack helper rules,
# used by other trees on kernels without xt_CT.
TARGET_IGNORES_FTP_PPTP_CONNTRACK_FAILURE := true

# IMS APNs
#
# LineageOS's world APN list (vendor/lineage/prebuilt/common/etc/apns-conf.xml,
# installed as apns-conf.xml) has default/mms entries for Airtel India but no
# type="ims" APN for any MCC 404/405 network. Without an IMS APN,
# DataConnection.buildWaitingApns() returns an empty list for requestedApnType
# "ims", the IMS PDN never activates, ImsPhone reports voice OUT_OF_SERVICE
# and every call falls back to CSFB (LTE drops to EDGE). The donor RMX1941
# (Realme C2) tree ships the missing "ims" APNs for these MCC/MNCs.
#
# CUSTOM_APNS_FILE is the hook in vendor/lineage/prebuilt/common/Android.mk:
# custom_apns.py merges the entries below into the world list by carrier
# name, which lets us append IMS APNs without replacing the whole file.
# patches/0016 also makes TelephonyProvider check the apns-conf.xml checksum
# when ro.build.id does not change (LineageOS keeps the AOSP build ID across
# builds), so dirty flashes refresh the existing carriers table instead of
# keeping the old APN list.
CUSTOM_APNS_FILE := $(DEVICE_PATH)/configs/apns-custom.conf

# Charger
#
# Let the AOSP charger/healthd link libsuspend (system/core/healthd/Android.mk
# gates it, and the CHARGER_ENABLE_SUSPEND define, on this flag) so they can
# autosuspend while charging, matching the stock build whose /system/lib
# shipped libsuspend.so. kpoc_charger needs the library independently of this
# flag; device.mk installs the source module in both multilibs.
BOARD_CHARGER_ENABLE_SUSPEND := true

# Recovery
TARGET_RECOVERY_PIXEL_FORMAT := RGBX_8888
TARGET_RECOVERY_FSTAB := $(DEVICE_PATH)/rootdir/etc/fstab.mt6765
BOARD_SUPPRESS_SECURE_ERASE := true

# SELinux
#
# Use the common MediaTek policy like the Lotus 17.1 device tree does. It
# supplies the generic MTK labels/rules we had been duplicating here: the EGL
# library closure, gralloc.mt*, /dev/dri, /proc/ged, and the graphics/GED
# permissions for surfaceflinger and bootanim. Our tree keeps only the
# CPH1909-specific labels (DT2W, vibrator LED, power_supply nodes, MMS/PQ
# vendor libs, kpoc_charger). gralloc.default.so is already labelled by
# system/sepolicy/vendor/file_contexts and must not be duplicated here.
#
# The common MTK policy carries legacy allow rules that AOSP's neverallow
# assertions reject; Lotus sets this flag for exactly that reason. It disables
# neverallow enforcement and the sepolicy CTS tests, and is a hard error in
# user builds, so this tree must stay on userdebug until those conflicts are
# resolved upstream.
SELINUX_IGNORE_NEVERALLOWS := true
include device/mediatek/sepolicy/sepolicy.mk
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy/vendor

# Double tap to wake
#
# Himax summer / NT36525B / Ilitek ipio_mmi (OPPO multi-panel SPI touch, see the
# authoritative kernel DTS oppo6765_18511.dts: ili_ts@0 on spi3) expose the OPPO
# touchpanel proc node below. android.hardware.power@1.0-service forwards the
# framework POWER_FEATURE_DOUBLE_TAP_TO_WAKE feature to power.mt6765, which
# writes this node. The stock 8.1 framework sets config_supportDoubleTapWake to
# false (ColorOS handled it outside the AOSP switch), so the overlay adds
# <bool name="config_supportDoubleTapWake">true</bool> as a documented
# capability override backed by the kernel node and the power HAL. The node
# is labelled proc_dt2w by sepolicy/vendor/genfs_contexts and is writable by
# hal_power_default (the AOSP power service's domain), so DT2W works with
# SELinux enforcing, not just during the permissive bring-up.
TARGET_TAP_TO_WAKE_NODE := /proc/touchpanel/double_tap_enable

# Properties
TARGET_SYSTEM_PROP += $(DEVICE_PATH)/system.prop
TARGET_VENDOR_PROP += $(DEVICE_PATH)/vendor.prop

# Build
#
# The vendor blob set and AOSP both install a number of the same paths (the 8.1
# HAL services that AOSP 10 replaces, for instance). The blob wins Make's parse
# order, which is what we want for the MediaTek-specific binaries, so allow the
# duplicate rules instead of chasing each one.
BUILD_BROKEN_DUP_RULES := true
BUILD_BROKEN_PREBUILT_ELF_FILES := true
BUILD_BROKEN_ELF_PREBUILT_PRODUCT_COPY_FILES := true
BUILD_BROKEN_USES_BUILD_COPY_HEADERS := true
BUILD_BROKEN_ENFORCE_SYSPROP_OWNER := true

# APEX libs absence check: libnativehelper.so is exempted by
# patches/0012-apex-libs-exemption-libnativehelper.patch (build/make).
# Setting APEX_LIBS_ABSENCE_CHECK_EXCLUDE from here does not work --
# main.mk resets it with `:=` after the board config has been read. See
# the patch for why this one Runtime-APEX library must be allowed as a
# real /system file for this device.

# Put PRODUCT_DEFAULT_PROPERTY_OVERRIDES (including ro.mtkrc.path) in
# /vendor/default.prop. init's property_load_boot_defaults() reads that file
# unconditionally, before it parses the boot scripts, which is exactly when the
# ${ro.mtkrc.path} imports in init.mt6765.rc have to resolve.
BOARD_PROPERTY_OVERRIDES_SPLIT_ENABLED := true

# Assert
TARGET_OTA_ASSERT_DEVICE := CPH1909
