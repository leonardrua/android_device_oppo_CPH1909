# OPPO A5s (CPH1909) device tree — LineageOS 17.1

Device tree for the OPPO A5s / CPH1909 (MediaTek MT6765, Helio P35; PowerVR
GE8320), ported from the stock Android 8.1 / API 27 ColorOS 5.2 vendor image
to LineageOS 17.1 (Android 10).

The port keeps the stock 8.1 vendor blobs and runs them against Android 10's
framework and linker namespaces. That generation gap is the source of most of
the work documented here: ABI shims for 8.1 libraries, VNDK closure repairs,
transported HIDL libraries, and source-built HALs where the stock ones no
longer fit.

## Device profile

| Property | Value |
| --- | --- |
| SoC | MediaTek MT6765 (Helio P35), 4×A53 + 4×A53 |
| GPU | PowerVR GE8320 (`TARGET_BOARD_PLATFORM_GPU`) |
| Display | 720×1520 LCD, waterdrop notch (55 px), 82 px hardware corner radius |
| Architecture | 64-bit platform (`TARGET_ARCH := arm64`) with a 32-bit second arch; `TARGET_USES_64_BIT_BINDER := true`; the audio server is 32-bit (`AUDIOSERVER_MULTILIB := 32`) |
| Partition layout | **A-only** (single slot, separate `recovery`), **non-system-as-root** boot image, **legacy Treble** vendor (O-MR1, FCM level 2) |
| VNDK | Full VNDK (`BOARD_VNDK_VERSION := current`) |
| Kernel | 4.9.80 MediaTek/OPPO `VENDOR_EDIT` tree built from source |
| Security | `BOARD_AVB_ENABLE := false` (locked OPPO bootloader, no `vbmeta` partition); SELinux is **permissive during bring-up** |

Lunch choices are declared in `AndroidProducts.mk` (`COMMON_LUNCH_CHOICES`):
`lineage_CPH1909-{user,userdebug,eng}`.

## Repository layout

| Path | Purpose |
| --- | --- |
| `Android.mk` | kernel-module aliases, first-stage fstab, vendor mount points, `VENDOR_CORE_LIBS`, fingerprint aliases |
| `Android.bp` | empty on purpose; nested `Android.mk` files are pulled in by the top-level `include $(call all-makefiles-under,...)` |
| `BoardConfig.mk` | board/partition/kernel/flags configuration |
| `device.mk` | product packages and copy rules |
| `lineage_CPH1909.mk` | product definition (`core_64_bit`, `full_base_telephony`, `product_launched_with_o_mr1`, `common_full_phone`) |
| `manifest.xml`, `compatibility_matrix.xml` | VINTF device manifest (target-level 2) and framework compatibility matrix |
| `proprietary-files.txt` | blob list extracted from the stock dump |
| `extract-files.sh`, `setup-makefiles.sh`, `update-sha1sums.sh` | vendor blob extraction tooling |
| `rootdir/` | fstab, recovery init, MTK/OPPO init script adaptations, `fpsgo.ko` |
| `overlay/` | framework and SystemUI resource overlays extracted from stock |
| `configs/` | audio effects, key layouts, media codecs/profiles, privacy permissions |
| `sepolicy/vendor/` | device SELinux policy for MTK/OPPO vendor components |
| `compat/` | ABI compatibility libraries (`lib*_abi_v28`, `libbase_compat`, `libshim_showlogo`) |
| `biometrics/` | source fingerprint shim and face HAL |
| `power/`, `light/` | source power and lights HALs |
| `interfaces/vendor/` | reconstructed vendor face HIDL interface |
| `patches/` | AOSP-side patches applied by CI (each with a `.project` companion) |
| `tools/` | blob patchers (`patch-audio-hal-version.py`, `patch-mtk-ril-parcel-abi.py`) |
| `.github/workflows/` | `build.yml`, `publish.yml`, `recovery-build.yml`, `ci.yml` |

## Building

Clone this repository into `device/oppo/CPH1909` of a LineageOS 17.1
checkout, place the vendor tree at `vendor/oppo/CPH1909` and a kernel source
tree at `kernel/oppo/CPH1909`, then:

```sh
source build/envsetup.sh
lunch lineage_CPH1909-userdebug
mka bacon
```

`add_lunch_combo` is not used (obsolete in Android 10); lunch choices come
from `COMMON_LUNCH_CHOICES`.

A bare `mka` (default goal, not `mka bacon`) also works:
`patches/0012-apex-libs-exemption-libnativehelper.patch` exempts
`libnativehelper.so` from the APEX libs absence check, because the
default goal builds the `VENDOR_CORE_LIBS` copies first, which installs
that Runtime-APEX library as a real `/system/lib{,64}` file and would
otherwise fail the `systemimage` recipe. See the patch header.

### Kernel

The device tree carries **no prebuilt kernel**. `BoardConfig.mk` sets:

```make
TARGET_KERNEL_ARCH := arm64
TARGET_KERNEL_HEADER_ARCH := arm64
BOARD_KERNEL_IMAGE_NAME := Image.gz-dtb
TARGET_KERNEL_SOURCE := kernel/oppo/CPH1909
TARGET_KERNEL_CONFIG := a46_defconfig
TARGET_KERNEL_CLANG_COMPILE := false
TARGET_KERNEL_CROSS_COMPILE_PREFIX := .../gcc-linaro-6.3.1-2017.05/bin/aarch64-linux-gnu-
TARGET_KERNEL_ADDITIONAL_FLAGS += ODM_WT_EDIT=yes
TARGET_KERNEL_ADDITIONAL_FLAGS += VENDOR_EDIT=1
```

`TARGET_PREBUILT_KERNEL` is deliberately never set: LineageOS clears
`TARGET_KERNEL_SOURCE` when it is, which would also break the
`generated_kernel_includes` module (`make ... headers_install` for
`generated_kernel_headers`).

`a46_defconfig` matches the A.46 firmware baseline of the
`kernel/oppo/CPH1909` branch. Both it and `oppo6765_18511_defconfig` build
the same `oppo6765_18511` project
(`CONFIG_ARCH_MTK_PROJECT`, `CONFIG_BUILD_ARM64_DTB_OVERLAY_IMAGE_NAMES`),
and `a46_defconfig` also sets `CONFIG_OPPO_KTV_DEV=y`. The kernel source is
4.9.80 while stock ships 4.9.77+ modules; `same_magic()` skips the release
check for `modversions` modules, so the stock modules still resolve against
the source-built kernel. The CI workflow clones
`leonardrua/A5S-8.1-kernel-source` into `kernel/oppo/CPH1909`.

### FPSGO module

`rootdir/modules/fpsgo.ko` is installed as `/system/lib/modules/fpsgo.ko`
(the vendor `init.mt6765.rc` is edited to insmod that path instead of the
stock `/lib/modules/fpsgo.ko`; Android 10's system image root has no `/lib`).

The blob is **rebuilt against this kernel**, not the stock one. It is the
MediaTek `fpsgo_cus` module from KAGA-KOKO/Kernel_CPH2083 (commit `d55b4cf`
"fpsgo: import module" — `src/fpsgo_main.c` plus that tree's prebuilt
`xgf_ko_arm64.o`), compiled out-of-tree against the 4.9.80 `a46_defconfig`
headers. The built-in `performance/fpsgo/fbt/xgf.c` exports the
`xgf_est_slptime_fp` function pointer but has no implementation of the
estimator; the module defines `xgf_est_slptime` and assigns the pointer at
init, so without it the FPSGO sleep-time estimation never runs.
`CONFIG_MTK_FPSGO` gates the estimator object in the module Makefile.

The stock blob was built against the 4.9.77 stock kernel: its six `xgf_*`
modversions CRCs match this kernel's (the estimator interface is unchanged),
but its `module_layout` CRC and its printk-era symbol set differ. The
rebuilt blob carries this kernel's CRCs and is stripped to the stock blob's
profile (no debug sections). Rebuild recipe, from a prepared kernel tree
that has `Module.symvers`:

```sh
make ARCH=arm64 O=<kernel-out> CROSS_COMPILE=aarch64-linux-gnu- \
    M=<module-dir> modules
aarch64-linux-gnu-strip --strip-debug <module-dir>/fpsgo.ko
```

The module directory holds the commit's `Makefile` and `src/fpsgo_main.c`
plus the prebuilt `xgf_ko_arm64.o`; the module's `__versions` section is
filled from the kernel's `Module.symvers`.

### Patches

`patches/*.patch` are AOSP-side changes applied after `repo sync`; the
matching `.project` file names the repository they belong to. The CI
workflow applies each patch and fails if it no longer applies. (Numbering
is historical: there is no `0003` in the current set.)

| Patch | Project | Purpose |
| --- | --- | --- |
| `0001-skia-ignore-vendor-texture-swizzle` | `external/skia` | skip vendor texture swizzle (PowerVR `GL_INVALID_ENUM`) |
| `0002-hwui-link-libbase` | `frameworks/base` | link `libbase` for `GetBoolProperty` |
| `0004-keymaster-null-delete-ops` | `system/keymaster` | tolerate a legacy keymaster with no `delete_key` ops |
| `0005-camera2-bottom-bar-zero-measure` | `packages/apps/Camera2` | fix `BottomBar.onMeasure()` crash on 0-sized spec |
| `0006-init-mtk-bootmode` | `system/core` | derive `ro.bootmode` from MTK sysfs for offline charging |
| `0007-wifi-init-iface-before-supplicant` | `frameworks/opt/net/wifi` | restore O/O-MR1 supplicant start order |
| `0009-wpa-supplicant-build-hostapd-only` | `external/wpa_supplicant_8` | build the AOSP hostapd HIDL service without replacing the stock supplicant |
| `0010-proxycontroller-skip-noop-capability-revert` | `frameworks/opt/telephony` | don't re-issue radio-capability reverts that change nothing; the MTK RIL never completes transactions, so the 45 s timeout retry loop was resetting the modem via `AT+EFUN` forever |
| `0011-emergency-number-tracker-ecclist` | `frameworks/opt/telephony` | parse MTK `ril.ecclist` `number,mcc;` entries correctly and drop the bogus `08` trunk prefix from the no-SIM fallback (was classifying every `08…` number as an emergency number) |
| `0016-telephony-mtk-ussd-release-finish` | `frameworks/opt/telephony` | treat MTK USSD `NW_RELEASE` as completion so the final message reaches the pending MMI; unconditional for this MTK device |

### CI workflows

* **`build.yml`** (`Build LineageOS 17.1 ... - Namespace`, manual): syncs
  LineageOS 17.1, clones device/vendor/kernel trees, applies `patches/`,
  keeps kernel warnings non-fatal (`-Wno-error` appended to
  `scripts/Makefile.lib`), verifies the Git-LFS WebView APK is real, builds
  `lunch lineage_CPH1909-<type>` → `mka <target>` and uploads
  `lineage-17.1-CPH1909-<target>`. Dispatch inputs include `target`
  (`bacon`/`bootimage`/`vendorimage`/`productimage`/`systemimage`),
  `build_type`, `out_on_cache` and `clean_out`.
* **`publish.yml`** (manual): turns a successful build artifact into a GitHub
  draft pre-release, filtering zero-byte assets and writing `SHA256SUMS`.
* **`recovery-build.yml`** and **`ci.yml`**: legacy TWRP build and device-tree
  integrity checks (for example, that the source-built HAL modules resolve).

## Vendor blobs

The vendor partition is not in this repository. From a dump of the matching
CPH1909 stock firmware:

```sh
device/oppo/CPH1909/extract-files.sh /path/to/rom-dump
```

The script copies every path in `proprietary-files.txt` to
`vendor/oppo/CPH1909/proprietary/`, applies the `blob_fixup` cases
(`patchelf --add-needed` for MTK libraries that need
`libutilscallstack.so`, `--remove-needed`/`--replace-needed` trims, the audio
HAL version patch, the RIL Parcel ABI patch) and generates
`vendor/oppo/CPH1909/CPH1909-vendor.mk`, which `device.mk` includes. A
`vendor/` directory (or the directory itself) must be present in the source.

The `/system`-side stock blobs (Soter interface libraries, the IMS stack, stub
jars, MediaTek native libraries) are stored in the vendor tree and installed
into `/system/...` by the vendor makefile. Pins (`path|sha1`) are optional;
`update-sha1sums.sh [--add]` refreshes or adds them.

Entries that exist on the stock vendor partition but must **not** be copied
(VINTF data, the 8.1 SELinux policy, `mkshrc`, generated `public.libraries.txt`
/ `fs_config*` / `NOTICE.xml.gz`) are documented at the top of
`proprietary-files.txt`.

## Boot, partitions and encryption

### Boot image and first-stage mount

The device is non-system-as-root: the boot image carries a ramdisk and
`BOARD_BUILD_SYSTEM_ROOT_IMAGE` is unset, but Android 10 still builds
`system.img` in the system-as-root layout. First-stage init has no fstab in
the kernel DT (the 2-stage-init kernel commit removed `firmware/android/fstab`),
so `GetFstabPath()` probes `/odm/etc/fstab.<hw>`, `/vendor/etc/fstab.<hw>`
and `/fstab.<hw>`; only the ramdisk copy is reachable that early.
`rootdir/etc/fstab.mt6765` is therefore installed twice: as `/fstab.mt6765`
in the boot ramdisk (`fstab.mt6765_ramdisk`) and as `/vendor/etc/fstab.mt6765`
(via `PRODUCT_COPY_FILES`, also `TARGET_RECOVERY_FSTAB`). Its `/system`,
`/vendor` and `/odm` lines carry `wait,first_stage_mount`, so first-stage init
mounts `/system`, pivots to it (`SwitchSystemAsRoot()`), then mounts
`/vendor` and `/odm` from the new root. `fs_mgr` skips entries already
mounted, so the later `mount_all` in `init.mt6765.rc` mounts only the rest.

`/odm` is mounted in the first stage because the build installs the
**precompiled SELinux policy** there (`/odm/etc/selinux/precompiled_sepolicy`)
whenever `BOARD_ODMIMAGE_FILE_SYSTEM_TYPE` is set. Stock leaves `/odm`
zeroed, but the LineageOS OTA always flashes `odm.img`, so the partition has
a valid ext4 filesystem.

Boot image geometry comes from the stock legacy boot image header v0:
`BOARD_KERNEL_BASE := 0x40078000`, `BOARD_KERNEL_OFFSET := 0x00008000`,
`BOARD_RAMDISK_OFFSET := 0x14f88000`, `BOARD_KERNEL_TAGS_OFFSET :=
0x13f88000`, `BOARD_KERNEL_PAGESIZE := 2048`.

### Partitions

Sizes and types from the MT6765 scatter: boot 32 MiB, system ≈4.2 GiB,
vendor ≈1.3 GiB, odm 256 MiB; system/vendor/odm/data are ext4. A separate
`metadata` partition exists (`BOARD_USES_METADATA_PARTITION := true`) and is
referenced by the fstab as the classic-FDE key blob location.

### `/data` encryption

The fstab entry is classic FDE, **not** FBE and **not** dm-default-key
metadata encryption:

```
... /data ext4 ... encryptable=/dev/block/platform/bootdevice/by-name/metadata
```

It is deliberately `encryptable=` rather than stock's `forceencrypt=`:
already-encrypted `/data` is decrypted through the metadata key, while
unencrypted `/data` mounts as-is instead of triggering in-place encryption.

`ro.crypto.allow_encrypt_override=true` is the only relevant `ro.crypto.*`
switch (read by vold's `cryptfs.cpp`). On the captured build,
`getprop ro.crypto.state` reported **`unencrypted`** — i.e. the current
`/data` is plain ext4 despite the fstab being FDE-capable. Enabling
encryption later goes through the legacy FDE path backed by the Trustonic
TEE and has not been tested on this port; back up before trying.

### Recovery init

`rootdir/etc/init.recovery.mt6765.rc` is installed into the recovery ramdisk.
It creates the `/dev/block/bootdevice` alias, makes the backlight writable,
opens the Trustonic `mobicore` nodes used by keymaster during sideload and
stops the MTK hung-task watchdog while recovery idles.

Recovery USB must use configfs: recovery's `init.rc` sets
`sys.usb.configfs=0` (legacy `/sys/class/android_usb` gadget), which this
kernel does not provide (`CONFIG_USB_CONFIGFS=y`, `CONFIG_USB_G_ANDROID` off).
The recovery rc sets `sys.usb.configfs 1`; the matching configfs actions
already exist in recovery's `init.rc`, and init fills `sys.usb.controller`
from `/sys/class/udc`. `sys.usb.ffs.aio_compat` is deliberately not set: this
4.9 `f_fs.c` implements AIO, which is what the stock 8.1 userspace used.

### init fatal errors

`androidboot.init_fatal_reboot_target=recovery` is deliberately **not** set:
OPPO's LK only copies the leading tokens of the boot.img command line (the
same truncation documented for the `selinux` token placement in
`BoardConfig.mk`), so the token does not reliably fit or reach init. Init
therefore uses its default fatal-reboot target (`bootloader`) for
`LOG(FATAL)`/`CHECK()` exits (and, in debuggable builds, fatal signals).
To diagnose a fatal boot instead, use the MTK ram console, which preserves
the previous boot's log: read `/proc/last_kmsg` or
`/sys/fs/pstore/console-ramoops-0` from recovery.

### RescueParty disabled (stock parity)

Stock CPH1909 ColorOS ships `persist.sys.disable_rescue=true` in both
`/system/build_default.prop` and `/vendor/build_185*.prop`. That property was
missing from the port, so on a `userdebug` build RescueParty stayed enabled
whenever USB was not `CONFIGURED` (it is only suppressed while `isUsbActive()`).
A crash-looping persistent system app (or five `system_server` restarts in the
60-minute boot window) then escalates `sys.rescue_level` to
`LEVEL_FACTORY_RESET` (`4`). `RescueParty.executeRescueLevelInternal()` calls
`RecoverySystem.rebootPromptAndWipeUserData()`, which runs
`RecoverySystemService.rebootRecoveryWithCommand("--prompt_and_wipe_data")`:
system_server starts `setup-bcb`, writes the BCB, then writes
`sys.powerctl=reboot,recovery`. Because `sys.rescue_level == 4`,
`ShutdownThread.showShutdownDialog()` takes the
`RescueParty.isAttemptingFactoryReset()` branch and shows the `power_off`
title with the `shutdown_progress` ("Shutting down…") message before
rebooting straight into recovery.

This is the exact sequence captured in the ram console after the spontaneous
"Shutting down… → recovery" reboot at ~900 s uptime:

```
[  896.843] init: Received control message 'start' for 'setup-bcb' from pid: 992 (system_server)
[  896.867] init: Service 'setup-bcb' (pid 9512) exited with status 0
[  900.687] init: Received sys.powerctl='reboot,recovery' from pid: 992 (system_server)
[  900.813] reboot: Restarting system with command 'recovery'
[  904.813] mtk_rtc_common: rtc_mark_recovery
```

The trigger was a persistent system app repeatedly crashing. At the time, the
build shipped two `android:persistent="true"` vendor APKs in
`android.uid.system`: stock `MMIGroup` (`com.factory.mmigroup`) and
`sileadManager` (`com.silead.fingerprint`). The FP stack already replaced the
Silead HAL. MMIGroup is now omitted because it is factory diagnostics and is
not needed for daily use.

`system.prop` now restores the stock
`persist.sys.disable_rescue=true`, which is the same mitigation LineageOS and
other custom ROMs apply during bring-up (e.g. the Lineage `sdm660-common`
`Disable rescue party during bringup/Permissive SELinux` patch). It stops
RescueParty from issuing the recovery reboot, but it does not fix whatever
persistent app is crashing: those crashes are still logged in logcat and
`/data/system/uiderrors.txt`.

## Android 10 porting notes

### MediaTek init scripts

`androidboot.hardware=mt6765` makes init import
`/vendor/etc/init/hw/init.mt6765.rc`. That file builds its own imports from
`${ro.mtkrc.path}`, so `ro.mtkrc.path=/vendor/etc/init/hw/` is set through
`PRODUCT_DEFAULT_PROPERTY_OVERRIDES` (with
`BOARD_PROPERTY_OVERRIDES_SPLIT_ENABLED := true`, it lands in
`/vendor/default.prop`, loaded before the boot scripts). Without it the
imports expand to `/init.connectivity.rc` and friends, fail silently, and
the device hangs at the logo with no modem/connectivity services.

Adaptations in `rootdir/`:

* `swap_enable.sh` replaces the stock `/system/etc/swap_enable.sh` (not a
  blob): the OPPO-private swappiness nodes do not exist in this kernel, and
  every write is guarded so a missing node cannot leave zram half-configured.
* `init.oppo.debug.rc`, `init.oppo.engineermode.rc`, `init.oppo.reserve.rc`
  are trimmed ColorOS ramdisk scripts installed at the system image root
  (relative imports resolve against init's cwd after the pivot). Everything
  needing absent ColorOS binaries was dropped.
* `CONFIG_OPPO_PHOENIX` is disabled in `a46_defconfig`: its watchdog panics
  the kernel with `ERROR_HANG_OPPO` about eight minutes into a boot that has
  not set `sys.boot_completed`, turning a slow boot into a reboot loop.

### VNDK and linker namespaces

`BOARD_VNDK_VERSION := current` selects full VNDK (matching xiaomi-lotus,
also MT6765 and 8.1-launched), because `PRODUCT_SHIPPING_API_LEVEL=27` would
otherwise leave VNDK off. Under full VNDK the vendor namespace reaches only
`/odm/${LIB}` and `/vendor/${LIB}` plus VNDK/LLNDK, so 8.1 blobs may not
resolve arbitrary `/system/lib[64]` libraries. The closure is covered by:

* **`VENDOR_CORE_LIBS`** (`Android.mk`): core-only libraries the blobs
  `DT_NEEDED` are copied into `/vendor/lib[64]` (`libmedia`,
  `libcamera_client`, `libaudioclient`, `libnetd_client`, `liblogwrap`,
  `libsensor`, `libhwui`, `libpixelflinger`, `libandroid_runtime`,
  `libandroid_net`, `libkeystore_binder`, `libnativehelper`,
  `libprogrambinary`, `libaed`, `vendor.mediatek.hardware.camera.device@1.1`,
  `vendor.qti.hardware.soter@1.0`).
* **System-side VNDK copies** (`device.mk`) for the 8.1 `/system` blobs.
* **`libbase-v28.so`** with a rewritten SONAME: the 8.1 `libbase`, so it
  cannot shadow platform VNDK-SP `libbase.so`.
* **`libutilscallstack.so`** added to camera libraries that import
  `android::CallStack`.
* **The libskia trio** (`libskia.so`, `libMMListParser.so`,
  `libgraphics2d_ext.so`) installed only to `/vendor/lib[64]`: AOSP `libhwui`
  links Skia statically, so nothing in `/system` needs the shared one.
* **Compatibility libraries**: `libLLVM.so`, `libbacktrace.so` +
  `libunwind.so`, and `liblog-v28.so` for `aee_aedv`'s removed logprint API.
* **`DT_NEEDED` trims** so vendor processes reference only vendor-local or
  LLNDK/VNDK libraries.

After these repairs both the vendor-process namespace closure and the
full-image `DT_NEEDED` closure resolve with zero unresolved entries.

### HIDL transport libraries

Android 10 merged `libhidltransport` and `libhwbinder` into `libhidlbase`,
but every stock 8.1 vendor binary still has explicit `DT_NEEDED` entries for
both. Without them the linker aborts every vendor HAL with
`library "libhidltransport.so" not found` (total bootloop). `device.mk` adds
`libhidltransport`, `libhidltransport.vendor`, `libhwbinder` and
`libhwbinder.vendor` (the `.vendor` variants are needed inside the vendor
namespace).

### Compatibility libraries (`compat/`)

Several 8.1 blobs import symbols Android 10 removed, renamed or hid behind
version scripts. `compat/` provides small source-built replacement libraries
for them (linked via `patchelf --add-needed` where needed, or shipped at the
stock `/system` paths where the consumer is a system binary):

* `libaudio_abi_v28` — `audio::V2_0::toString(Result)` using the real
  audio@2.0 enum (the helper was dropped from the Android 10 audio VNDK
  library), plus the 8.1 `HidlUtils` conversions.
* `libbase_compat` — `android::base` `string_view` `StartsWith`/`EndsWith`
  overloads matching AOSP for processes that load both `libbase-v28.so` and
  Android 10 VNDK-SP libraries.
* `libcamera_abi_v28` — real camera@3.2/hidl-base `toString()` helpers, old
  `GraphicBufferMapper::lock()`/`GraphicBuffer::lock()` forwarding to libui,
  and `Fence::~Fence()` (see *Hardware video decode crash*).
* `libims_abi_v28` (+ `_system`) — stagefright `HTTPBase` socket tagging
  forwarded to `libnetd_client.so` (`tagSocket`/`untagSocket`) with fd
  validation and failure logging.
* `libradio_abi_v28` — real radio@1.0 `operator==`/`!=` and `toString()`
  helpers the 8.1 RIL imports.
* `libsensor_abi_v28` — real `AppOpsManager` constructor layout and the full
  Android 10 static permission→op map for the vendor copy of `libsensor.so`.
* `libvtservice_abi_v28` (+ `_system`) — the old `MediaSource` non-virtual
  destructor thunks forwarding to libstagefright, plus real `sp` misuse
  reporting and libcutils-backed `atrace_get_enabled_tags()` for the 8.1
  ViLTE libraries.
* `libwifi_abi_v28` — the wifi HIDL `toString()` helper in the generated
  descriptor/`isRemote()` format (with a null guard).
* `libshim_showlogo` (system namespace) — SurfaceFlinger API forwards for the
  KPOC charger blobs: `LayerMetadata`-based surface creation, batched legacy
  transactions, 8.1-size `DisplayInfo` copy wrapper, internal display token,
  and `Fence::~Fence()`. See `compat/README.md` for the shared build rules and
  per-library details.

### VINTF

`manifest.xml` declares the stock 8.1 vendor HALs plus the HALs this build
provides: `android.hardware.health@2.0`, `usb@1.0`, `power@1.0`,
`light@2.0`, `biometrics.fingerprint@2.1`, `biometrics.face@1.0`, the MTK
GNSS/LBS interfaces, the SoundTrigger and audio HALs, and the vendor
fingerprint/face/pay interfaces. It declares `target-level="2"` (O-MR1).

`compatibility_matrix.xml` replaces the stock 8.1 matrix while keeping the
framework requirements the blobs expect
(`android.frameworks.{schedulerservice,sensorservice}`, `android.hidl.*`,
`android.system.wifi.keystore`). `cas` and `drm@1.2` (clearkey) are not listed
statically because their packages ship their own VINTF fragments (a duplicate
entry is rejected by `assemble_vintf`).

### Keymaster and gatekeeper

`hw_get_module_by_class()` probes `keystore.<ro.hardware>.so` /
`gatekeeper.<ro.hardware>.so` before `.default`, and the stock vendor ships
the Trustonic TEE modules under their own names. `Android.mk` installs
symlinks:

| module name | target |
| --- | --- |
| `keystore.mt6765.so` | `libMcTeeKeymaster.so` |
| `gatekeeper.mt6765.so` | `libMcGatekeeper.so` |
| `gatekeeper.default.so` | `libSoftGatekeeper.so` |
| `kmsetkey.default.so` | `kmsetkey.trustonic.so` |

The stock TEE keymaster has no `delete_key`/`delete_all_keys` ops, but the
Android 10 passthrough context calls them unconditionally during fingerprint
enrollment; CFI then aborts the HAL (and with CFI off it was a `SIGSEGV` at
`pc 0x0`). `patches/0004-keymaster-null-delete-ops.patch` adds null checks
and returns `KM_ERROR_OK` for the no-op legacy delete. Key blobs are managed
by keystore, so a no-op delete is safe; CFI stays enabled. Credentials
enrolled with this TEE keymaster remain valid; switching to a software
keymaster would invalidate them.

### SELinux

`sepolicy/vendor/` labels the MTK/OPPO components AOSP does not. The stock
8.1 policy is excluded (loading it on Android 10 is a hard boot failure). The
shipped CIL was verified to compile with `secilc` and pass the neverallow
checks. Labelling was audited against the stock dump's 201 services in 94 rc
files and against `proprietary-files.txt`; unlabelled services that actually
run (`aee_aedv`, `connsyslogger`, `bip`, `volte_imsm_93`, `epdg_wod`,
`stp_dump3`, `wfca`, `oppoalgo_daemon`, `vtservice_hidl`, …) got new
permissive `mtk_*` domains.

Most vendor domains are `permissive` during bring-up, including the AOSP HAL
domains the MTK blobs are assigned to (`hal_audio_default`,
`hal_bluetooth_default`, `hal_camera_default`, `hal_graphics_composer_default`,
`hal_light_default`, `hal_sensors_default`, `hal_fingerprint_default`,
`hal_face`, `rild`): they lack rules for MTK-specific nodes
(`/dev/kd_camera_hw`, `/dev/mtk_sched`, `/dev/ccci*`, ...) and would crash
immediately under enforcing. Convert the logged denials into `allow` rules
and drop the `permissive` lines before shipping.

The DT2W proc node (`proc_dt2w`) and the power HAL write allow are an
exception: DT2W works with SELinux enforcing.

The whole build additionally runs with `androidboot.selinux=permissive`
on the kernel command line (BRING-UP ONLY; honoured by debuggable builds
only). Remove it for a release.

### Resource overlay

`DEVICE_PACKAGE_OVERLAYS` points at `overlay/`, extracted from the stock
`framework-res.apk` and limited to resources LineageOS 17.1 still defines.
`overlay/README.md` records the input hashes and the full accounting
(603 stock resources exist in LOS 17.1; 66 differ; 47 emitted as device
configuration; 19 excluded as ROM policy; 537 identical; 4 added capability
overrides).

* `frameworks/base/core/res/res/values/config.xml` — display and
  auto-brightness (recalibrated lux/backlight tables, backlight bytes
  inverse-gamma-transformed for the HAL curve — see *Lights HAL*; AOSP
  ships the tables empty, which disables auto-brightness), waterdrop
  cutout, navigation bar, ACCDET audio
  jack (`config_useDevInputEventForAudioJack=true`), proximity suspend,
  MediaTek `networkAttributes`, MMS UA, Wi-Fi capabilities/RSSI thresholds,
  tether regexes, Bluetooth HFP/power, multi-user, `config_num_physical_slots=2`,
  and the documented `config_supportDoubleTapWake=true` capacity override.
* `values/dimens.xml` and SystemUI `values/dimens.xml` — status bar height for
  the 55 px notch and the 82 px corner radius, plus status-bar side padding
  calibrated against the fp-enroll screencap (16 dp on both sides, clock
  ink ~50 px from the edge instead of the LOS defaults' 34 px, which sits
  only a few px clear of the corner arc; the status bar does not read
  `rounded_corner_content_padding`).
* `xml/power_profile.xml` — stock energy model with 8.1 CPU keys mapped to
  Android 10 names.

The stock `SysuiDarkThemeOverlay` was dropped: it is a ColorOS theme-engine RRO
whose main style target does not exist in LineageOS SystemUI.

### Lights HAL

The proprietary MediaTek lights stack is dropped and replaced by a
source-built `android.hardware.light@2.0-service.CPH1909` (`light/`). The only
registered LED on this device is `lcd-backlight` (TDDI brightness); there is
no notification LED and no button backlight, so the HAL advertises
**BACKLIGHT only** and returns `LIGHT_NOT_SUPPORTED` for the rest.
With `VENDOR_EDIT=1` (see *Building > Kernel*), the kernel's `LED_FULL` is
2047 and led-class defaults `max_brightness` to it; the HAL reads the sysfs
maximum at startup (2047 on this kernel) instead of assuming it. The
camera flash LED is driven by the kernel `flashlights-oppo` driver
(`/dev/flashlight`), not this HAL.

The HAL is a single-light service (no backend/priority table): it reads
`max_brightness` once, precomputes a 256-entry brightness curve, dedupes
unchanged values so redundant framework updates cost no sysfs/PWM writes,
and reports write failures as `Status::UNKNOWN` instead of silently
succeeding.

Brightness curve: the kernel PWM value is linear in luminance
(`disp_pwm_level_remap()` is the identity on this tree), while the
framework byte (manual slider and auto-brightness table alike) was mapped
linearly onto it — perceptually coarse near black. The HAL therefore
scales byte → kernel with a gamma curve,
`1 + round((max-1) * ((byte-1)/254)^1.5)` (endpoints preserved), spreading
the low end (bytes 1–32 → kernel 1–88 at max 2047; 50% slider → ~35%
luminance, 70% → ~58%). A 2.2 exponent was tried first and overshot —
everything below ~70–80% of the slider sat at a few percent of full
luminance, so travel felt flat/dim until the top of the slider.
Default/dim/dark bytes are inverse-transformed through the curve to
keep their stock luminances (SettingDefault 44 → 79, Dark/Dim/Doze
2 → 7). The auto-brightness table is deliberately recalibrated rather
than stock-preserved: denser lux anchors in the indoor range
(20/80/200/600/1500/4000/8000 lux for ~4/10/22/38/55/75/92/100%
luminance, bytes 31/56/94/134/172/211/241/255), so normal indoor light
lands mid-range instead of near-black and direct sunlight reaches
maximum by 8000 lux (see the comments in the overlay `config.xml` and
`light/Light.cpp`).

### Input key layouts

AOSP 10 ships neither the MediaTek accessory-detect headset map (`ACCDET.kl`)
nor the keypad map (`mtk-kpd.kl`); both stock files are copied unchanged into
`/system/usr/keylayout/`.

### Media profiles

Android 10's `MediaProfiles` searches `/odm/etc`, `/vendor/etc` for
`media_profiles_V1_0.xml`; stock ships `/vendor/etc/media_profiles.xml`, which
is never found. The stock file is installed as
`/vendor/etc/media_profiles_V1_0.xml`, keeping the device's 1080p/720p
camcorder profiles and encoder capabilities.

### Properties

Both property files were audited against the stock dump and the Android 10
sources that read them: only **unprefixed** `ro.mtk_*` names the 8.1 blobs read
are used, and properties no stock image set and no Android 10 reader consumes
are omitted.

`system.prop` carries display/camera/audio values (`ro.sf.lcd_density=320`,
`ro.camera.sound.forced=0`, `ro.audio.silent=0`), radio/Wi-Fi
(`rild.libpath=mtk-ril.so`, `rild.libargs=-d /dev/ttyC0`, `wifi.interface=wlan0`,
`wifi.direct.interface=p2p0`, `wifi.tethering.interface=ap0`, MediaTek Wi-Fi
feature gates, `qemu.hw.mainkeys=0`), Dalvik (`ro.config.low_ram=false`),
crypto and the MediaTek framework knobs. Zygote is set by `core_64_bit.mk`
(`ro.zygote=zygote64_32`).

`vendor.prop` holds the subset of the stock vendor properties the prebuilt
blobs and their rc files actually read, grouped by subsystem (Audio, Dirac,
Camera, Display, DRM, Media, FM, GPS, Radio, IMS, Modem/CCCI, Wi-Fi, Bluetooth,
WFD, Platform, Storage, USB, Dalvik, Power, Misc). Notable:

* **Audio**: Dirac tuning properties and `ro.audio.usb.period_us=16000`.
  Audio effects are enabled (`ro.audio.ignore_effects` unset, so libeffects
  loads `configs/audio/audio_effects.xml`, installed as
  `/vendor/etc/audio_effects.xml`); the stock Dirac effect entries are
  omitted there because the stock Dirac libraries/services are 32-bit-only
  and not shipped.
* **Display/graphics**: `ro.hardware.egl=mtk` (the Android 10 EGL loader
  appends it to `libEGL_`; this device ships `libEGL_mtk.so`), the
  `has_wide_color_display`/`has_HDR_display` flags, and
  `ro.skia.ignore_swizzle=true` (see *Display and GPU*).
* **Storage/init**: `media.settings.xml`, `persist.bluetooth.a2dp_offload.disabled=true`,
  `ro.hardware.kmsetkey=trustonic`, Dalvik heap limits (384m/512m).

### Other build flags

* `BUILD_BROKEN_DUP_RULES := true` — blobs and AOSP install the same paths.
* `BUILD_BROKEN_PREBUILT_ELF_FILES := true` — the 8.1 blobs predate the
  DT_NEEDED/VNDK validator.
* `BUILD_BROKEN_ELF_PREBUILT_PRODUCT_COPY_FILES := true`.
* `BUILD_BROKEN_USES_BUILD_COPY_HEADERS := true`.
* `BOARD_AVB_ENABLE := false`; `VENDOR_SECURITY_PATCH := 2021-04-05`;
  `androidboot.selinux=permissive` (bring-up). No
  `androidboot.init_fatal_reboot_target`: OPPO's LK truncates the cmdline
  to its leading tokens, so it would not reliably reach init (see
  *init fatal errors*).

## Media

### OMX video and the MDP/CMDQ kernel path

Hardware video decode (AVC, HEVC, VP9, MPEG4) runs through the 32-bit stock
OMX service and MediaTek's MDP driver. The kernel port carries the MDP driver
adapted to the 8.1 CMDQ core, plus two fixes found while debugging
shutter-time kernel panics: a multi-buffer out-of-bounds write in
`cmdq_pkt_append_command()` (the first buffer wrote at the global offset) and
handler-death leaks in the MDP jobs (jobs now tagged with the owning file and
reaped on fd close, readback slots freed, `copy_to_user` failure path reaps).
See the kernel repository for the commits.

### Video playback brightness pulsing and frame jitter — fixed

YouTube playback showed noticeable brightness pulsing (flicker) and slight
frame jitter. Two independent causes were found:

* The CPH1909 LCM init tables enabled panel CABC (content-adaptive backlight
  control). The Ilitek panels end `init_setting_vdo` with page-0
  `0x53=0x24, 0x55=0x01`, and the NT36525B panels enable the same controller
  block on page `0x10`. Nothing in userspace writes `/sys/.../LCM_CABC`, so
  the panel kept dimming the backlight according to frame content. The kernel
  panel init tables now use each driver's own CABC exit sequence
  (`0x53=0x2c, 0x55=0x00`), which also survives resume/ESD recovery because
  those replay the same init table (`hx83112a` already initialized
  `0x55=0x00`). The kernel also picks up MediaTek's one-line dim-layer alpha
  fix (`sur_aen=1`, CR-Id `ALPS05294524`) for `DISP_BUFFER_ALPHA` layers.
* `vendor.prop` set `debug.sf.latch_unsignaled=1`. Removing it stops
  SurfaceFlinger from latching a video buffer before its acquire fence signals
  (`BufferLayer::latchUnsignaledBuffers()`), avoiding incomplete frames.
  `debug.sf.disable_backpressure=1` is kept: switching to
  `debug.sf.enable_gl_backpressure=1` (as some newer MT6765 trees do) made SF
  wait on and skip frames when the previous present fence was late, causing
  global UI jank in scrolling and open/close animations on this 8.1 HWC path.
  With backpressure disabled, SurfaceFlinger keeps its non-blocking frame
  handling while `debug.sf.latch_unsignaled` stays at its AOSP default of 0.
  The kernel CABC disable is what fixes the YouTube brightness pulsing/flicker.

### Hardware video decode crash (`media.codec`) — fixed

Hardware H.264 decode segfaulted in `je_free` from
`MtkOmxVdec::WaitFence()` (`libMtkOmxVdecEx.so`), killing the OMX service on
every attempt. `WaitFence()` wraps the frame fence in an `android::Fence`
(`new Fence(fd)`, refcount inc/dec around `Fence::wait(1000)`, destructor +
`operator delete` at count 0). Android 10's libui no longer exports
`Fence::~Fence()`, so the thunk comes from `libcamera_abi_v28`. That shim had
two bugs:

* it read the fd from offset 0, which is the `LightRefBase` strong count
  (already decremented to 0), so it closed fd 0 and leaked the real fence fd
  at offset 4;
* it was a plain `void` function, so `close()`'s result was left in `r0`.
  The 8.1 caller's inlined `decStrong()` does
  `ptr->~Fence(); operator delete(ptr);` without reloading `ptr`, relying on
  the ARM C++ ABI rule that a destructor returns `this`. Once fd 0 was
  closed, `close()` returned `-1` and `operator delete(-1)` called
  `je_free(-1)`.

The shim now closes the fd at offset 4 and returns the object pointer; the
same pattern in the showlogo shim (`compat/showlogo_abi`) was fixed too.
The corrected shim still needs on-device confirmation (play an H.264 video
and check that `media.codec` no longer produces tombstones).

### Vorbis / Codec2 ION SIGBUS — fixed in kernel

AOSP Codec2's `C2PlatformComponentStore` exposes an `ion-usage` parameter
whose setter hardcodes `heapMask = ~0`, `allocFlags = 0`, `minAlignment = 0`
(`frameworks/av/media/codec2/vndk/C2Store.cpp`). Codec2 does not know
MediaTek's private heap ids, and LineageOS 17.1's `C2Store.cpp` predates the
Android 11 `ro.com.android.media.swcodec.ion.*` properties, so every C2
software linear allocation reaches `ion_alloc()` with the wildcard mask.

MediaTek ION registers its heaps in a `plist` keyed by `-heap->id`, so
allocation tries higher heap ids first. On this MT6765 layout the wildcard
selects the MVA-only heaps `ION_HEAP_TYPE_MULTIMEDIA_PA2MVA` (id 15) and
`ION_HEAP_TYPE_MULTIMEDIA_MAP_MVA` (14) before the normal multimedia heap
(10). Those heaps' `ion_mm_heap_allocate()` builds a one-entry SG table for a
pre-known physical address or user VA and never calls `sg_set_page()`.
`ion_heap_map_user()` then evaluates `sg_page(sg)` (NULL) ->
`page_to_pfn(NULL)` and `remap_pfn_range()` installs an unbacked PTE. The
first CPU access, such as the 30-byte memcpy of a Vorbis header into the
32 KiB `anon_inode:dmabuf` mapping, faults at PTE level with SIGBUS in both
SystemUI and `system_server`.

Kernel commit `3d6c8ef` (`ion: Route wildcard heap mask to multimedia heap
for Codec2`) redirects `heap_id_mask == ~0` to `ION_HEAP_MULTIMEDIA_MASK`,
the same workaround MediaTek downstream kernels carry for C2 audio decoders.
`debug.stagefright.c2-poolmask` does not help because `DEFAULT_LINEAR`
resolves to the ION allocator as well. The repeated
`ion ioctl c0044901 failed: Invalid argument` lines alongside the crash are
harmless: `0xc0044901` is `ION_IOC_FREE`, and libion's `ion_is_legacy()`
probes the legacy ioctl set by freeing handle 0, for which the kernel returns
`-EINVAL`.

The image also ships the OMX software Vorbis decoder
(`/vendor/lib/libstagefright_soft_vorbisdec.so`, advertised as
`OMX.google.vorbis.decoder` in `configs/media/media_codecs_google_audio.xml`),
so Vorbis has an OMX path as well as Codec2.

### AAC decoder

The 32-bit OMX service loads soft codecs from `/vendor/lib`. The image
contains `libstagefright_soft_aacdec.so` but not the xAAC one, so
`configs/media/media_codecs_google_audio.xml` advertises
`OMX.google.aac.decoder` (SoftAAC2) for AAC-LC/HE-AAC instead of
`OMX.google.xaac.decoder`; xHE-AAC is no longer claimed until the xAAC
library is built/installed. Otherwise the file keeps AOSP 17.1's canonical
software audio codec list (all referenced libraries were confirmed installed
in a CI build log). `media_codecs_google_video_le.xml` stays empty because
MediaTek's hardware OMX codecs cover the video formats.

### Audio playback and the HAL patch

Media playback could be silent even though frames reached the PCM
(`framesWritten` climbing, `writeErrors=0`), with this HAL error on every
playback start:

```
AudioALSAHardware: +routing createAudioPatch Mixer->a
AudioALSAStreamManager: +setParameters(), IOport = 10, keyValuePairs = routing=10
AudioALSAStreamManager: -setParameters(), do nothing, return
AudioALSAHardware: Err createAudioPatch 5178
```

The two `10`s are unrelated: `routing=10` is the decimal string of the
OR-ed sink mask `0xA` (speaker|wired-headphone, logged `Mixer->a`), while
`IOport = 10` is `sources[0].ext.mix.handle`. The failure is **not** mask
parsing: `AudioALSAStreamManager::setParameters()` looks the IOport up in its
stream vectors (keyed by the AF io-handle passed to `open_output_stream`)
and on a miss logs `do nothing, return`, returning `PERMISSION_DENIED`
without reaching the routing parser. In one capture all 55 patch attempts
failed with `IOport = 10` while `dumpsys media.audio_flinger` listed thread
I/O handles 13 and 21; once the patch handle and the HAL registration keys
desync, the exact-key lookup fails deterministically until restart (the
exact recreation event is not pinned down). Dock forcing
(`dock_audio_media_enabled=1` → `FORCE_ANALOG_DOCK`) explains the wired device
in the mask but was a red herring: toggling it did not clear the failure in
the same uptime, and a reboot did.

The tree avoids the path: `tools/patch-audio-hal-version.py` changes the
single `mov r0, #0x300` in `AudioALSAHardware::open()` to `#0x200`
(`vendor/lib/hw/audio.primary.mt6765.so`, reapplied by `extract-files.sh`),
so the HAL reports legacy `audio_hw_device` version 2.0.
`supportsAudioPatches()` is then false and AudioFlinger routes via
`stream->setParameters("routing=<device>")` directly on the opened stream.
Verified on device: clean beep playback with zero
`createAudioPatch`/`routing=`/EPERM lines, even with the dock setting back at
1 after reboot.

`compat/audio_abi` and the audio HAL `DT_NEEDED` trims (soundtrigger/audio.usb
no longer reference `libaudioclient`/`libmedia`) complete the audio-side
closures.

## Biometrics

### Fingerprint

The stock vendor image ships two legacy fingerprint HALs and the stock OPPO
service, which registers the *vendor* interface
(`vendor.oppo.hardware.biometrics.fingerprint@2.1`), not the AOSP one the
Lineage 17.1 framework binds. `hw_get_module("fingerprint")` with
`ro.hardware=mt6765` also rejects vendor modules whose HMI id is
`fingerprint.silead`/`fingerprint.egis` (class-id mismatch).

`biometrics/fingerprint/` therefore builds `fingerprint.mt6765`: it exports a
`fingerprint`-id HMI and forwards `open()` via `dlopen` to the first working
vendor module, in the stock order **Silead** (`fingerprint.silead.default.so`,
`libsl_fp_impl.so`, `/dev/silead_fp`) then **Egis**
(`fingerprint.egis.default.so`,
`vendor.egistec.hardware.fingerprint@4.0.so`/`libRbsFlow.so`, `/dev/esfp0`),
recording the winner in `persist.sys.fp.vendor`. Open validates the vendor
module and device API 2.1, closes rejected partial opens before trying the
next vendor, wraps `common.close` to unload the vendor module and invalidate
pending callback watchdogs, and protects all shared shim state with a mutex.
No `fingerprint.default.so` alias exists (the platform already ships a real
`fingerprint.default`, and the `mt6765` variant resolves first). The stock
ColorOS `fps_hal`/`fpay_hal` services are disabled through first-wins copy
overrides.

On this hardware unit:

* The Silead chip probe reads `ChipID=0` from the TEE (three retries), so its
  `open()` returns `-ENODEV` after deinit; the shim falls back to Egis.
  The Silead blob itself is healthy: `libsl_fp_impl`'s enumerate always sends
  the terminal AOSP callback, including for an empty gallery.
* The Egis ET512 responds (TEE init/calibration succeeds, sensor type 20,
  real frames) and `pre_enroll` works, but enrollment wedged in the framework:
  `BiometricServiceBase`'s template-cleanup enumerate client never finished
  (`Internal cleanup in progress`), so `fingerprint_enroll()` was never
  called and the sensor never saw a session. The TEE-side enumerate returns
  count 0, so the missing link is the Egis userspace HAL's enumerated
  callback to the AOSP service.
* The shim trampolines notify callbacks and wraps `enumerate()`:
  if no terminal enumerated callback arrives within 500 ms after a successful
  vendor `enumerate()`, it synthesizes one (`fid=0, remaining=0`) so the
  cleanup client can finish. On Egis this is required; Silead delivers its
  callback normally and wins the race. Confirmed on device 2026-12-12:
  enrollment starts immediately instead of wedging behind the cleanup client.
* The Egis HAL also breaks the other half of the legacy callback contract:
  `cancel()` must be followed by a `FINGERPRINT_ERROR_CANCELED` notify, but
  its cancel just stops the enroll task silently. The framework's enroll
  client only finishes on that error, and Settings'
  `FingerprintEnrollFindSensor` cancels on first progress and waits for the
  error before launching the real enrolling activity — so enrollment hung
  on the "touch sensor" page after the first capture. The shim therefore
  also wraps `cancel()`: it tracks in-progress enroll/authenticate
  operations and, if the vendor sends no error notify within 250 ms of a
  successful cancel, synthesizes `FINGERPRINT_ERROR_CANCELED` (verified in
  the blob: Egis `fingerprint_cancel` and its enroll-end event 1003 never
  notify). The mirror-image Silead race — `silfp_enroll_command` sending a
  terminal enroll notice from `enroll_end` *after* its own
  `ERROR_CANCELED`, when cancel lands at the completion boundary — is
  covered by the same trampoline: after a terminal error, further
  enroll/authenticate/acquired notices for that operation are swallowed
  until the next enroll/authenticate/enumerate, so a stray notice cannot
  complete the restarted enroll client. Both backends get the wrappers
  (no-ops for a well-behaved vendor); the mutex-protected watchdogs drop late
  vendor duplicates of any error they synthesized. Host-tested against stub
  HALs (synthesis on silent cancel, no duplicate when the vendor does send the
  error, stray post-error notices swallowed, enumerate after an error
  unaffected, nothing when idle or after completion); on-device
  confirmation pending (the Silead path cannot be exercised on this
  Egis unit).

* Templates vanished after every reboot (reported 2026-12-21): enrollment
  and unlock worked within a boot, but after a reboot `Settings` listed no
  fingerprints and fingerprint unlock failed; a later re-enroll attempt
  also appeared dead ("sensor does not sense"). Root cause is the Android
  10 template-cleanup enumerate at HAL connect
  (`BiometricServiceBase.doTemplateCleanupForUser`): it deletes every
  framework-known template the HAL does not report back. After a cold
  boot the Egis HAL is slow to deliver real enumerate callbacks (TEE
  user-cache sync in `libRbsFlow`), so the shim's 500 ms synthesized
  `fid=0, remaining=0` terminator reached the cleanup client first and
  the framework wiped its whole template list. The HAL's real callbacks
  then arrived late and, forwarded after the synthesized terminator,
  terminated whatever client was current — including an enroll — which
  is the dead-sensor symptom. Fixes: the overlay sets
  `config_cleanupUnusedFingerprints=false` (templates are only
  added/removed through the framework, so the sync pass is unnecessary),
  and the shim now swallows all enumerated notices for an operation after
  it synthesizes a terminator, until the next `enumerate()`.

### Face

Face unlock is userspace-only on CPH1909 (no face driver in the authoritative
kernel; stock ships `libmegface`/`libstface*` blobs and a face service). AOSP
10 ships no `face@1.0` default service and the vendor ships no legacy face HAL
module, so `biometrics/face/` builds a source
`android.hardware.biometrics.face@1.0-service` that registers the AOSP
interface and forwards to the OPPO backend. The vendor's custom interface
(`vendor.oppo.hardware.biometrics.face@1.0`, fingerprint-shaped) is
reconstructed and built as a `hidl_interface`
(`interfaces/vendor/hardware/biometrics/face/1.0/`; the exact source bytes are
not in the dump, so `getService()` matches by name). The stock `face_hal`
service is enabled (late_start, not oneshot) and the ColorOS-only
`android.frameworks.faceservice@1.0.so` it NEEDs is shipped into
`/vendor/lib{,64}`. Forwarding remains **unverified end-to-end on hardware**:
the vendor service currently dies at SenseTime engine init on this ROM (see
below).

The shim is split into `Face` (thin AOSP pass-through), `OppoFaceHal` (backend
acquisition/cleanup, operation tracking, status mapping), the persistent
`OppoFaceCallback` (vendor -> AOSP callback adapter) and shared locked
`FaceSessionState`:

* **Backend lifecycle:** `OppoFaceHal` acquires the vendor service lazily with
  a non-blocking `tryGetService()` (a blocking `getService()` in the
  constructor wedged the restarted shim before it registered on 2026-12-12).
  Every vendor `Return<>` is checked; transport failures drop the cached
  backend instead of aborting the shim. Whenever a backend is acquired or
  re-acquired, `ensureBackend()` re-registers the persistent callback adapter
  via vendor `setNotify(callback, true)` (`modelInit=true` is required for the
  stock service's Hypnus action and `SenseTimeEngine` recognition-state
  notification) and re-applies the active user/store path if one was set.
* **Stable AOSP identity:** vendor `setNotify()` returns its own `face_hidl*`
  pointer as deviceId; the shim exposes the stable device id `1` instead. The
  stock vendor single-template model reports face id `0` in enroll/remove
  callbacks (AOSP reserves 0 for "no template" in
  `BiometricServiceBase::handleAuthenticated`, `RemovalClient` and template
  cleanup), so enroll/remove/enumerate callbacks consistently normalize it to
  face id `1`. `onAuthenticated` preserves the vendor `faceId == 0` failure vs
  non-zero success distinction and forwards the trailing 69-byte HAT as the
  AOSP token; the vendor `uint32 token` is retry/score metadata and is only
  logged. `getFeature`, `setFeature`, `userActivity` and `resetLockout`
  deliberately return `OPERATION_NOT_SUPPORTED` (no faithful vendor
  equivalent); the overlay limits users to one face template
  (`config_faceMaxTemplatesPerUser=1`) matching the vendor model.
* **Callbacks and operation state:** `FaceSessionState` tracks the active user,
  group generation, and in-flight enroll/authenticate/remove operation.
  Terminal vendor callbacks clear the operation; late/stale callbacks after a
  cancel or user switch are dropped. `onAcquired` maps every vendor
  `FaceAcquiredInfo` to the closest AOSP value (vendor-only states map to
  `INSUFFICIENT`; unknown/vendor values map to `VENDOR` with raw or
  vendor-base-relative `vendorCode`). `onError` maps vendor errors 1..6
  directly, 7/9 to AOSP lockout errors, and vendor/unknown values to `VENDOR`
  with vendor code; `ERROR_NO_ERROR` is ignored. User changes in
  `setActiveUser()` cancel an active operation (synthesizing
  `onError(CANCELED)` because the stock worker cancellation path is silent)
  and emit the required `onLockoutChanged(0)`; same-user calls have no state
  machine effect.
* **Cancel and enumerate:** both stock `cancelAuthentication()` and
  `cancelEnrollment()` call `face_cancel()` ->
  `face_hal_goto_idle()`/`resume()`; the shim clears its active operation
  before issuing both (checking every `Return<>`) and synthesizes one
  `onError(CANCELED)` when an operation was active, since the vendor does not
  emit one and framework clients hang without it. Stock `face_hidl::get(gid)`
  is a logging-only stub that never calls `onEnumerate`; the vendor blob is
  patched so `get(gid)` returns `face_hidl::getEnrolledFaceCount()` (the TEE
  template count) in the status value slot, and `enumerate()` interprets
  non-negative values as count (`{1}` for count > 0, empty otherwise) and
  delivers the AOSP `onEnumerate` callback synchronously. Negative values
  remain vendor `RequestStatus` errors. This removes the old 500 ms watchdog
  and prevents `config_cleanupUnusedFingerprints` from deleting framework face
  metadata on boot.

Vendor patch (`tools/patch-face-service.py`, called by `extract-files.sh` on
the stock 32-bit service, stock md5 `5efc1838…`): (1) `face_hidl::on_error`
dereferences `face_hidl+8` (the HIDL client callback `sp`, not a ColorOS
`IFaceHalService` pointer) without a null check; the script inserts the 2-byte
Thumb `cbz r1, epilogue` at `0x6bbe`. (2) `face_hidl::get()` at `0x8774` is
replaced by a 32-byte Thumb routine calling `face_hidl::getEnrolledFaceCount()`
(entry `0x7944`) and storing the result in the `Return` value slot, with the
rest of the 120-byte function extent NOP-padded. The script is idempotent and
checks both stock byte patterns. Both face rc files declare their `interface`
fqnames; the callback interface is oneway (verified against every stock
`BpHw…ClientCallback::_hidl_*`).

Captured device issues fixed along the way: 2026-12-12 cleanup enumerate
wedged and tearing enrollment down aborted the shim because `cancel()`
discarded HIDL `Return<>`s and the constructor used blocking `getService()`;
the 2026-12-13 capture confirmed the vendor callback interface is oneway (the
shim uses a 4-thread RPC pool) and the `on_error` null dereference caused the
`do_enroll -> on_error+56` SIGSEGV.

SenseTime OpenCL init failure (`IMGSRV: Invalid Binary`, `BCL_OCL_ERROR 254`,
vendor exits in `conv_direct_allimg.cpp`): `libstfaceunlockocl.so` embeds two
complete 315-kernel BEXE sets, v9 `GE8320` (`0x0d010009`) and v10 `GE8320p`
(`0x0d01000a`). Two SDK checks (`0x4a3160` and `0x4a3ac8`, `cmp rX, #27; ble
skip`) override the GPU name to `GE8320p` when `ro.build.version.sdk > 27`.
Stock is SDK 27, LineageOS 17.1 is SDK 29, so the library switched to the
v10 kernels, which this device's PowerVR OpenCL driver (`libPVROCL.so`,
1.9@4971894) rejects: its BEXE parser only accepts magic `0x0d010009` and
treats `0x0d01000a` as `Invalid Binary`. The v9 and v10 sets have the same
313 kernel names, so `tools/patch-stface-unlock-ocl.py` (called by
`extract-files.sh` on the stock 32-bit library, stock md5 `4e6af86b…`) turns
both conditional branches into unconditional branches to the SDK <= 27 skip
path, keeping the `GE8320` name and v9 kernels. End-to-end face enrollment /
authentication on hardware is still unverified (no adb device attached at
patch time; also the template DB is empty until enrollment completes).

## Connectivity

### Wi-Fi

Android 10's `WifiNative` starts the supplicant before creating `wlan0` and
expects a Pie-or-newer `@1.2` supplicant HAL that creates interfaces on
demand. The 8.1 vendor supplicant is `@1.0`: its rc passes `-iwlan0` and it
registers interfaces at startup. With the Q ordering the supplicant died with
`Could not read interface wlan0 flags: No such device` and every Wi-Fi enable
ended in `Failed to start supplicant`.
`patches/0007-wifi-init-iface-before-supplicant.patch` restores the
O/O-MR1 order when the HAL is not `@1.2`: wificond creates the interface,
then the supplicant starts, then the interface is set up in it.

`zz_cph1909_interface_start.rc` also overrides the stock Wi-Fi service's
groups/capabilities: this kernel enables `CONFIG_ANDROID_PARANOID_NETWORK`, so
`inet_create()` rejects the socket with `EACCES` unless the process is in the
`inet` group or holds `CAP_NET_RAW`; the override uses AOSP's
`inet net_raw net_admin` groups and `NET_RAW NET_ADMIN` capabilities.

### Hotspot (SoftAP)

SoftAP uses the source-built AOSP hostapd HIDL service (`hostapd`, patch
`0009`) because the stock MTK hostapd only implements the vendor
`vendor.mediatek.hardware.wifi.hostapd` interface that AOSP `WifiNative` never
queries. The built hostapd registers both `@1.0` and `@1.1::IHostapd/default`;
`manifest.xml` advertises version `1.1` (HIDL VINTF treats `1.1` as satisfying
both `@1.0` and `@1.1` lookups). Without the `1.1` entry, `HostapdHal`'s
`isV1_1()`/service notification logs
`hwservicemanager: Cannot find entry android.hardware.wifi.hostapd@1.1::IHostapd/default`
and `IHostapd.addAccessPoint failed: 1` on the 2026-12-19 test build; the
manifest now declares `@1.1::IHostapd/default`. The stock overlay's
`config_wifi_framework_sap_2G_channel_list = "0"`
is MediaTek's sentinel for automatic channel selection, not a channel number.
LineageOS 17.1 treats it as a literal allowed-channel list, so the framework
selected channel 0 and passed `channel=0, enableAcs=false` to hostapd. AOSP
hostapd reads `channel=0` as "run ACS" (`CONFIG_ACS=y`); `acs_init()` then
attempts a cfg80211 survey scan on `ap0`, which fails because the MTK 4.9
`wlan_drv_gen4m` driver has no standard `dump_survey`/ACS-offload support (its
ACS is the private `MTK-ACS` testmode path used by the stock supplicant, and
`BOARD_HOSTAPD_PRIVATE_LIB` is intentionally unset). `hostapd_enable_iface()`
therefore fails and `IHostapd.addAccessPoint` returns `FAILURE_UNKNOWN` (1);
the hostapd daemon itself stays alive, so the service looks healthy while
`SoftApManager` tears tethering down. The overlay now uses concrete channels
`1,6,11` so hostapd skips ACS; `/data/misc/wifi/softap.conf` entries with
`apChannel=0` are resolved from that list at each start, so no data wipe is
needed.

Hotspot NAT also failed on kernels without `CONFIG_NETFILTER_XT_TARGET_CT`:
netd's `TetherController::setForwardRules()` sends `-j CT --helper ftp/pptp`
raw-table rules for the tethered interface; iptables-restore rejects them
(`line 16 failed`), netd unwinds the whole tether batch and returns ENODEV
(`tetherAddForward("ap0","ccmni0")`), `Tethering` logs
`ERROR Exception enabling NAT ... No such device` and SoftAP is stopped.
`TARGET_IGNORES_FTP_PPTP_CONNTRACK_FAILURE := true` (BoardConfig.mk) builds
netd with `IGNORES_FTP_PPTP_CONNTRACK_FAILURE`, which omits just those two
rules so the rest of the tether batch installs and NAT works.

### Network statistics (BPF on the 4.9 kernel)

Android 10 netd reads the pinned per-UID/per-interface stats maps via
`mapRetrieve(path, BPF_F_RDONLY)` (`system/bpf`'s `bpfFdGet()`). The
`BPF_F_RDONLY` `file_flags` field for `BPF_OBJ_GET` was only added in Linux
4.15; this 4.9 kernel has no such field in `union bpf_attr`, and
`CHECK_ATTR(BPF_OBJ)` rejects the non-zero reserved bytes with `EINVAL`.
That produced `BpfNetworkStats: get ifaceStats map fd failed: Invalid
argument` / `get ifaceIndexName map fd failed`, `NetworkStatsFactory`
throwing `Failed to parse network stats`, and broken battery/data-usage
accounting. `patches/0015-bpf-obj-get-older-kernel.patch` makes `bpfFdGet()`
retry `BPF_OBJ_GET` with a zeroed `bpf_attr` when the flagged call returns
`EINVAL`, so the pinned map opens without the read-only flag on older
kernels while newer kernels keep the flagged path.

That fixed the `Invalid argument` map opens, but Android 10's
`BpfMap::iterate()`/`BpfNetworkStats` also fetch the first key with
`BPF_MAP_GET_NEXT_KEY` and `key = NULL`. Linux 4.9 predates NULL-key
iteration support (upstream commit `8fe4592438`, "bpf: map_get_next_key
to return first key on NULL") and always `copy_from_user()`s the NULL
key, returning `EFAULT`. That produced:

```
TrafficController: Failed to count the stats entry in map 17: Bad address
BpfNetworkStats: failed to iterate per uid Stats map for detail traffic stats: Bad address
```

`NetworkStatsService` then threw `Failed to parse network stats`, so data
usage never advanced (no data-warning or data-limit notifications) and
`BatteryExternalStatsWorker` failed every update. Kernel commit
`90b7988b7` backports the NULL-key handling to `map_get_next_key()`,
`htab_map_get_next_key()` and `array_map_get_next_key()` so map iteration
starts at the first element.

Android 10 netd treats a 4.9 kernel as `BpfLevel::BASIC` and runs
`BandwidthController::enableBandwidthControl()` with `-m bpf
--object-pinned` rules for `prog_netd_skfilter_{ingress,egress,whitelist,blacklist}_xtbpf`.
This kernel had `CONFIG_NETFILTER_XT_MATCH_BPF` disabled and its `xt_bpf`
match only implemented revision 0 (classic bytecode). The initial
accounting batch therefore failed, so the `bw_INPUT`/`bw_OUTPUT` chains
were never created; later interface quota rules (`-I bw_INPUT 2 ... -m
quota2 ...`) failed with `Failed set quota rule` and
`bandwidthSetInterfaceQuota("ccmni0", 9223372036854775807) ->
ServiceSpecificException(121, "Remote I/O error")`, which left
`NetworkPolicy` unable to install interface quotas. The kernel now enables
`CONFIG_NETFILTER_XT_MATCH_BPF=y` in both defconfigs and backports `xt_bpf`
revision 1 (`xt_bpf_info_v1`, `--object-pinned` path mode) together with
`bpf_prog_get_type_path()`, which resolves the pinned program in bpffs and
verifies it is a `BPF_PROG_TYPE_SOCKET_FILTER` program. `CONFIG_NETFILTER_XT_MATCH_OWNER`
stays disabled because it is mutually exclusive with
`CONFIG_NETFILTER_XT_MATCH_QTAGUID=y`, which provides the revision-1
`owner` match already.

Quota warning/limit alerts from `xt_quota2` used the old NETLINK_NFLOG qlog
packets and called `remove_proc_entry()` while holding `counter_list_lock`
(sleeping in a spinlock context when rules were torn down). The
implementation has been replaced with the LineageOS 4.9 uevent version: a
`xt_quota2` class device emits `SUBSYSTEM=xt_quota2` with `ALERT_NAME` and
`INTERFACE` parameters, which netd's `NetlinkHandler` delivers to
`notifyQuotaLimitReached()` and the framework data-warning/data-limit
notifications. Per-counter work is cancelled with `cancel_work_sync()` before
the counter is freed, and `remove_proc_entry()` runs outside
`counter_list_lock`.

### Bluetooth

The stock Bluetooth stack runs with the AOSP stack tuning from
`bluetooth/bdroid_buildcfg.h` (wired in via
`BOARD_BLUETOOTH_BDROID_BUILDCFG_INCLUDE_DIR`): default local name
"OPPO A5s", vendor BLE extensions enabled for the MTK `libbt-vendor`,
and a 1000 ms disable delay for the combo firmware.
`DISABLE_WBS TRUE`, `BTIF_HF_WBS_PREFERRED FALSE` and
`BTM_SCO_ENHANCED_SYNC_ENABLED FALSE` force the simplest SCO path
(CVSD over legacy Setup Synchronous Connection) because the AOSP 10 HFP AG
stack defaults to mSBC/eSCO, which the MTK combo firmware can reject; when
SCO setup fails, calls stay on the phone earpiece even though the headset
shows connected. The MTK-specific `bt_stack.conf`/firmware config in the
stock dump is read only by MediaTek's patched `bluetooth.default.so`,
which is not shipped (`persist.bluetooth.a2dp_offload.disabled=true` is set
for the prefix-less name the AOSP stack reads).

Call-audio routing also uses `configs/audio/audio_policy_configuration.xml`,
a copy of the stock policy overriding it with Android 10-correct BT SCO
port masks: the stock file declared `AUDIO_CHANNEL_OUT_STEREO` for BT SCO
output ports and even for the BT SCO Headset Mic input port
(`AUDIO_CHANNEL_IN_MONO` is required).

### GPS / GNSS

The stack is MediaTek's 8.1 stack: HIDL `vendor.mediatek.hardware.gnss@1.1`
service, legacy `gps.mt6765.so`, `mnld`, `mtk_agpsd` and `wifi2agps`, with the
GPS hardware built into the kernel (`CONFIG_MTK_COMBO_GPS=y`,
`CONFIG_MTK_GPS=y`; the stock `gps_drv.ko` load is skipped). `BOARD_USES_MTK_GPS
:= true`; `ro.mtk_gps_support=1`.

The stock 8.1 `gps_drv` module also exposed the legacy
`/sys/class/gpsdrv/gps/{pwrctl,suspend,status,state,pwrsave,rdelay}` ABI used by
`mnld`, but the CPH2185-derived built-in STP driver did not carry that platform
driver. As a result `mnld` logged `open /sys/class/gpsdrv/gps/state ... No such
file or directory` and `mnl_get_state() = 0, 255` on every fix callback. The
kernel driver now registers the `gpsdrv` class/device and implements the same
six attributes backed by its driver state.

The common Android 10 MTK policy labels `/data/vendor/agps_supl` and
`/data/vendor/gps`, while the stock 8.1 binaries still use `/data/agps_supl`,
`/data/misc/gps`, `/data/gps_mnl` and the other legacy GPS data directories.
`sepolicy/vendor/file_contexts` labels those legacy paths with the common
`agpsd_data_file`, `gps_data_file` and `mnld_data_file` types, so the SUPL
sockets and `mtkgps.dat` are no longer `system_data_file` and enforcing builds
do not break AGPS/state persistence.

Observed behaviour: the HAL starts and NMEA `$GNGGA` flows at ~1 Hz (~1229
bytes/s including the multi-constellation sentences), and `mtk_agpsd` is
running with the AGPS session. In the captured session Google Maps requested GPS
for about 45 seconds but `dumpsys location` recorded no location reports; the
battery CN0 metric shows the top-4 average CN0 stayed at/below 20 dB-Hz, which
is consistent with an indoor/weak-signal cold start rather than a HAL start
failure. Outdoor verification with sky view and mobile data is still pending: a
real fix should show `$GNGGA` quality >= 1, satellites in view and location
reports in `dumpsys location`.

## Telephony and IMS

### RIL HAL (donor Android 10 fusion RIL)

The RIL stack is the Android 10 donor set from the Realme C2 RMX1941 dump
(same provenance as the IMS APK): `mtkfusionrild` (started by `rild.rc` as
`vendor.ril-daemon-mtk` on `vendor.ril.mtk=1`), `libmtk-ril.so`,
`librilfusion.so` and their `libmtk*` support closure, plus
`vendor.mediatek.hardware.mtkradioex@1.0`–`1.3` and
`vendor.mediatek.hardware.radio_op@1.1`–`2.0` (all 64-bit; the donor ships
no 32-bit RIL). This registers `android.hardware.radio@1.4`
(`slot1`/`slot2`, `imsAospSlot1/2`, `em*`, `se*`), `radio.config@1.1` and
`vendor.mediatek.hardware.mtkradioex@1.3` (`imsSlot1/2`, `mtkSlot1/2`, …),
which is what the manifest declares and what the donor `com.mediatek.ims`
queries (`IMtkRadioEx` on `imsSlot1`) for IMS provisioning.

The stock 8.1 RIL registered none of the mtkradioex instances, so
`getMtkRadioProxy` failed with `NoSuchElementException`, every
`getProvisionedValue` returned `RADIO_NOT_AVAILABLE`, IMS never registered
and VoLTE-only carriers (e.g. Jio) had no working voice. The 8.1 blobs
(`vendor.mediatek.hardware.radio@2.x_vendor`, 32-bit `libmtk-ril`/
`librilfusion`, `librilutilsmtk`) are removed.

`vendor.prop` carries the vendor-namespaced property names the donor
RIL actually reads (`ril.*`→`vendor.ril.*`,
`persist.radio.*`→`persist.vendor.radio.*`, `ro.mtk_*`→`ro.vendor.mtk_*`;
the stock 8.1 names are ignored by the donor blobs), with donor
`vendor.build.prop` values, plus `persist.vendor.mtk_ct_volte_support=3`
(HVoLTE enum) and donor RAT strings (`Lf/Lt/W/G`, no TD-SCDMA).

Being a native Android 10 build, the donor `libmtk-ril.so` needs none of
the old eight `tools/patch-mtk-ril-parcel-abi.py` instruction patches (the
8.1 blob's 104-byte `Parcel` overflowed Android 10's 120-byte `Parcel` and
aborted `mtkfusionrild` in `RilOemClient::executeThermal()`). The patch
tool and its `extract-files.sh` hook are retired; `libmtk-ril.so` is a
`-` donor import in `proprietary-files.txt`.

### Incoming-call approval (EAIC mode)

The stock RIL sends `AT+EAIC=2` at init
(`RmcCallControlCommonRequestHandler` constructor): the modem then
holds incoming calls for explicit framework approval through the
MTK vendor indication (`incomingCallIndication` /
`setCallIndication`), which AOSP RILJ never registers, so
`librilfusion` drops it (`mRadioIndicationMtk == NULL`) and the
callee never rings while the caller rings out. Mode 3 lets the
modem approve calls itself and report them through the standard
call-state indication. `tools/patch-mtk-eaic-mode.py` flips the
single mode digit in the donor `libmtk-ril.so` (hooked in
`extract-files.sh`; the shipped blob already carries `AT+EAIC=3`).
This is the blob-side
equivalent of phh's GSI `AT+EAIC=2`→`=3` rewrite, chosen over the
framework-side MTK-callback registration (AndyCGYan telephony
patch 0005): that needs a `vendor.mediatek.hardware.radio-V2.0-java`
HIDL library that does not exist in this tree, and its data-call
Ex forwarding is unnecessary here since the standard data path
already works.

### Radio capability transaction loop (45 s modem resets)

The modem reset itself every 45 s (`POWER_OFF` service states,
`md_modem_reboot_ind_hdlr` in AGPS, `ccmni0`/`ccmni1` PDN churn) even
at idle. A live radio capture (2026-12-14) traced the whole loop to
`ProxyController`: the MTK RIL answers the START and APPLY phases of a
radio-capability transaction but never sends the unsolicited
radio-capability-changed notification that completes it
(`onNotificationRadioCapabilityChanged`), so the transaction stalls in
`APPLYING` until the 45 s `EVENT_TIMEOUT`
(`SET_RC_TIMEOUT_WAITING_MSEC`). The failure branch of
`completeRadioCapabilityTransaction()` then unconditionally re-issued
the transaction with the old RAFs via `doSetRadioCapabilities()`,
bypassing the same-RAF no-op check in the public
`setRadioCapability()`. Each retry's APPLY phase makes the MTK RIL
calculate the new major slot (`RtcCapa`, RAFs 102405/36868 leave it at
the default 0) and send `AT+EFUN=0,3`, resetting the modem; the
framework then re-powers it (`AT+EFUN=1`, `AT+EFUN=3`) and the stuck
transaction times out again 45 s later. `patches/0010` breaks the loop
at its source: when the failed transaction was not changing any RAF
and every phone is already at its old RAF, there is nothing to revert,
so it reports the failure and clears the transaction instead of
re-issuing it. Genuine RAF changes keep the existing revert behaviour.
After this fix, expect one capability transaction (and its `AT+EFUN`)
during boot-time setup and no further `ProxyController` timeouts or
modem resets at idle. The companion duplicate-modem-ID failure (former
`patches/0008`) is fixed at the source by the donor RIL, whose
`RfxRilUtils::getLogicalModemId` fills distinct `modem_sys%d_ps%d` IDs
in GET responses and capability URCs (the stock 8.1 RIL left them
empty), so that patch was removed.

### Emergency-number misclassification (08… numbers treated as emergency)

Tester videos (2026-12-15): the Dialer shows a normal national call as
"Nomor darurat" (emergency number) and ends it, tapping Call in
Messaging does nothing, and an SMS to the same number reports
"Tidak dikirim". Root cause is the `ril.ecclist` fallback in
`EmergencyNumberTracker` (this RIL never sends the HAL 1.4
emergency-list unsolicited response, so the fallback always runs):
MTK writes `ril.ecclist1` as `number,mcc` entries separated by `;`
(`112,-1;911,-1`, built by `RtcEccNumberController::parseSimEcc`),
which AOSP splits on `,` only, manufacturing bogus entries (`1`,
`1911`); and the hardcoded no-SIM fallback list appended for the
empty first slot contains `08`, Indonesia's trunk prefix, so prefix
matching flags every national mobile number as a potential emergency
number (visible in `dumpsys telephony.registry` as a `Number-08`
entry with source 0 under subId -1). `patches/0011` parses the MTK
entry format and drops `08` from both hardcoded fallback lists
(112 remains for no-SIM emergency calling).

### IMS / VoLTE

The framework must bind IMS dynamically. With AOSP defaults
(`config_dynamic_bind_ims=false`, empty `config_ims_package`) it uses static
binding, looks up an `ims` servicemanager service nothing registers, and never
creates an MmTel feature (`MmTelFeature binder is dead`). The overlay sets
`config_ims_package=com.mediatek.ims` and `config_dynamic_bind_ims=true` so
`ImsResolver` binds the donor `MtkDynamicImsService`.

The donor stack is the Android 10 (QP1A) `ImsService.apk` from the Realme C2
RMX1941, repacked and re-signed with the platform key, with the matching
donor boot jars (`mediatek-{common,ims-base,ims-common}.jar`) installed as
`dex_import` modules and the VoLTE daemons (`volte_{imcb,imsm_93,stack,ua}`)
matched to it. `configs/permissions/privapp-permissions-ims.xml` allowlists
the apps' privileged permissions. The donor APK/jars gate VoLTE on the
*dotted* vendor-namespace switches (`persist.vendor.mtk.volte.enable` and
siblings in `vendor.prop`); with only the underscore spellings set, the
donor MmTel feature registers PS/data only, `ImsPhone` reports IMS voice
OUT_OF_SERVICE, and calls fall back to CSFB (data drops to EDGE while
dialing) instead of VoLTE.

The IMS PDN also needs an `ims` APN. LineageOS's world list
(`vendor/lineage/prebuilt/common/etc/apns-conf.xml`) carries default/mms
entries for Airtel India (MCC 404/405) but no `type="ims"` entry for any of
those networks; `DataConnection.buildWaitingApns()` then returns an empty
list for `requestedApnType=ims`, so the IMS PDN never activates even with
the donor stack enabled. `configs/apns-custom.conf` adds the missing IMS APNs
(the same `ims`/`IPV4V6` entries the donor RMX1941 tree ships) and
`BoardConfig.mk` points `CUSTOM_APNS_FILE` at it, which Lineage's
`custom_apns.py` merges into the world list by carrier name. The built
`/product/etc/apns-conf.xml` was verified to contain the Airtel IMS entries.
The same file now also carries an Indosat IMS APN (`51001`, `apn="ims"`):
on-device testing on an Indosat SIM showed `mVopsSupport=1` with no IMS PDN
ever built (`simCallManager=null`, empty `CapabilityChangeRequest`), because
neither an `ims` APN nor a VoLTE carrier-config entry existed for 51001.
Note that a dirty flash keeps the old APN database: TelephonyProvider only
runs `updateApnDb()` from `onCreate()` when `ro.build.id` changes, and
LineageOS 17.1 keeps `QQ3A.200805.001` across builds, so a data wipe (or a
build-ID bump) is needed for the refreshed list to take effect.

Carrier configuration must allow VoLTE as well. `ImsManager.isVolteEnabledByPlatform()`
requires both the framework capability
(`config_device_volte_available=true`, already in the overlay) and the carrier
config boolean `carrier_volte_available_bool=true`. The LineageOS 17.1 asset
for Airtel carrier ID 1961 (`carrier_config_carrierid_1961_Airtel.xml`) only
sets WFC roaming, name, timeout and roaming-operator keys, leaving
`carrier_volte_available_bool` at its `false` default. `ImsManager` then
disables the voice-over-LTE capability in `updateVolteFeatureValue()` and
`updateImsServiceConfig()` turns IMS off, so the framework never registers
even when the IMS service is bound. `overlay/packages/apps/CarrierConfig/res/xml/vendor.xml`
sets `carrier_volte_available_bool=true` for the Airtel MCC/MNC list (the same
networks as `configs/apns-custom.conf`) and for Indosat `51001` (see above).
The filters are written per MCC/MNC
because LineageOS 17.1's `DefaultCarrierConfigService.checkFilters()` compares
attribute values literally (no comma-separated lists, and its `cid` check
compares a String to an int). The donor RMX1941 tree ships the same Airtel
entries.

ViLTE needs the video counterparts of both gates. `ImsManager.isVtEnabledByPlatform()`
requires the framework boolean `config_device_vt_available` and the carrier
config boolean `carrier_vt_available_bool`; both default to false, and the
LineageOS Airtel asset leaves `carrier_vt_available_bool` false as well.
`updateVideoCallFeatureValue()` then disables `CAPABILITY_TYPE_VIDEO`, so
`ImsPhoneCallTracker` never reports video capability and
`ImsExternalCallTracker` stays `isVideoCapable = false`. The framework
overlay now sets `config_device_vt_available=true` (plus the legacy
`config_carrier_vt_available=true`) and the Airtel CarrierConfig entries
enable `carrier_vt_available_bool=true`, matching the donor RMX1941
`vendor.xml`/`vendor_miui.xml` VT blocks. The donor MTK stack also checks
`persist.vendor.vilte_support`, `persist.vendor.mtk.vilte.enable` (per-SIM
bitmask), `persist.vendor.mtk.ims.video.enable`, `persist.vendor.vt.supported`
and `persist.vendor.vt.RTPInfo` in `vendor.prop`, and its
`MtkImsManager.isLteSupported()` requires "L" in `ro.vendor.mtk_ps1_rat`;
the vendor-namespaced RAT/LTE properties are now set alongside the stock
unprefixed ones. The donor `persist.dbg.vt_avail_ovr` debug override is not
needed once the framework/carrier flags are correct.

`ims_dump.txt` showing `Can't find service: ims` is expected with dynamic IMS
binding (`config_dynamic_bind_ims=true`): there is no static `ims` service in
servicemanager to dump. The same logs show the `com.mediatek.ims` process
running and registering TelephonyRegistry listeners, `ImsPhone` handling
events, `ImsExternalCallTracker` receiving capability callbacks, and LTE
`mVopsSupport=1`/`mEmcBearerSupport=1`, so the donor IMS service was bound;
the missing IMS registration came from the disabled VoLTE capability and the
stale APN database (empty IMS APN list / `ims:[state=IDLE,enabled=false]`).
The video-telephony chain
(`/system/bin/vtservice` and its MTK dependency closure) is shipped with
`compat/vtservice_abi` covering its 8.1 ABI needs.
`libmtk_vt_wrapper.so` (lib and lib64) is likewise the donor RMX1941
QP1A build, not this dump's 8.1 one: the donor APK calls
`nUpdateNetworkTable` and `nSetCameraParametersWithSim`, which the 8.1
library does not export, and invoking an unresolved native segfaulted
`com.mediatek.ims` in ART's JNI trampoline on every service start (the
network callback fires on registration, on the ProviderHandler
thread). The donor library exports exactly the APK's 18 natives with
the same DT_NEEDED closure. Both files are `-`-prefixed in
`proprietary-files.txt` (donor-imported, like the APK); see its IMS
comment block.

## Other hardware

### Battery voltage/temperature reporting

The framework showed a battery voltage of 4 mV and 0 °C: healthd
expects `voltage_now` in microvolts (it divides by 1000), but the
MTK charger's custom `voltage_now` attribute returned millivolts,
and temperature was only exposed as the MTK-custom `batt_temp`
property, so healthd never found the standard `temp` node. Fixed in
the kernel (`A5S-8.1-kernel-source` 9e7a23061): `voltage_now` now
returns µV, and `POWER_SUPPLY_PROP_TEMP` is published alongside
`batt_temp` with the same tenths-of-a-degree value.

### Camera

The 8.1 MediaTek camera HAL stack runs against Android 10 with
`libcamera_abi_v28` (`compat/camera_abi`): it restores removed HIDL
`toString()` helpers, the 4-argument
`GraphicBufferMapper::lock()`/2-argument `GraphicBuffer::lock()` overloads,
and `Fence::~Fence()` (see the video decode crash). The camera MDP driver is
in the kernel; the shutter-press kernel panics were the CMDQ OOB write and
the MDP job leaks described above. `patches/0005-camera2-bottom-bar-zero-measure.patch`
fixes a Camera2 app crash. `sepolicy/vendor/mtk_hal_camera.te` covers the
camera HAL's binder call to the power HAL and `debug.camera.*` writes.

The `cameraserver` abort (`DEAD_OBJECT` in `stopPreview()`) is deliberately
not patched in AOSP: it follows `camerahalserver` dying, and
`libmtkcam_device3.so` shows the vendor HAL raises SIGINT/SIGTERM/SIGKILL
itself after a camera command failure. The failing command needs
vendor-side investigation.

### SD card / exFAT

vold detects `exfat` support and the external card mounts. The kernel carries
arter97's mainline exFAT backport for 4.9 (the staging driver is not usable on
this kernel) with SELinux vxattr defaults matching Q policy.

### sdcardfs and app external storage

Games such as Free Fire create their hotfix/cache directories under
`/storage/emulated/0/Android/data/<package>/` and then write into them through
sdcardfs. The OPPO 4.9 sdcardfs port had an incomplete credential-override
backport: `sdcardfs_mkdir()` never called `revert_fsids()` on exit, leaving the
calling task with `fsuid/fsgid` set to `media_rw` (1023) after any `mkdir` on
emulated storage. That broke the app's following write with `EACCES`, which
surfaces as "SaveFailed" when a game saves a downloaded hotfix.

Kernel branch `lineageos-no-bakasu-susfs` commit `3a84961` fixes that and
backports the relevant Android 4.9 sdcardfs fixes: stale-permission locking
around `sdcardfs_permission()`/interpose, the `-ENOENT` retry for racing
lookups during file creation, strict-length case-insensitive `qstr` matching,
and no `d_drop()` in `d_revalidate()`. The fix is built into the kernel image
and boot/OTA images.

### Offline charging (KPOC)

With the phone off and the charger connected, `kpoc_charger` never started:
MediaTek LK reports the boot mode only numerically (`/sys/class/BOOT/BOOT/boot/boot_mode`)
and never appends `androidboot.mode=charger`, so AOSP init left `ro.bootmode`
unknown and never queued `on charger`.
`patches/0006-init-mtk-bootmode.patch` (system/core) derives `ro.bootmode` from
the sysfs value (8/9 → `charger`, plus meta/recovery/factory) when the command
line has none. `kpoc_charger.rc` then starts the stock charger, which draws
the percentage animation to fb0 itself. `compat/showlogo_abi` covers the
stock charger's 8.1 SurfaceFlinger ABI imports.

That was still not sufficient on its own: the 32-bit `kpoc_charger` also
DT_NEEDED `libsuspend.so`, which was not in the image at all. The linker
aborted its exec ("library \"libsuspend.so\" not found"), init kept
restarting the class-`charger` service, and the phone stayed on the LK
bolt logo. `libsuspend` is not a blob to extract -- it is the AOSP module
in `system/core/libsuspend` -- so `device.mk` now installs it from source
in both multilibs and `BoardConfig.mk` sets
`BOARD_CHARGER_ENABLE_SUSPEND := true` so the AOSP charger/healthd link
it as on stock. No `/logo` mount is needed for the animation graphics:
`libshowlogo.so`'s `anim_logo_init` reads the fstab
(`fs_mgr_read_fstab_default`, which finds `/vendor/etc/fstab.mt6765`
here, already mounted by first-stage init), looks up the `/logo` entry
and opens its by-name block device directly.

### Power / double-tap-to-wake

The overlay enables `config_supportDoubleTapWake` (ColorOS handled it outside
the AOSP switch) and `BoardConfig.mk` sets
`TARGET_TAP_TO_WAKE_NODE := /proc/touchpanel/double_tap_enable`. LineageOS
forwards the Display toggle through `IPower::setFeature`, so `power/` builds a
`power.mt6765` module whose `setFeature(POWER_FEATURE_DOUBLE_TAP_TO_WAKE)`
writes `1`/`0` to `TARGET_TAP_TO_WAKE_NODE`. The node is labelled `proc_dt2w`
and `hal_power_default` may write it, so DT2W works without the permissive
bring-up. The module's sysfs writer uses `O_CLOEXEC` and retries `EINTR`/short
writes; invalid feature/hint data is ignored safely, and `power_open()`
validates its arguments and returns `-ENOMEM`/`-EINVAL` on failure.

`POWER_HINT_LOW_POWER` forwards Battery Saver to MTK's PPM user CPU limit
node `/proc/ppm/policy/userlimit_cpu_freq` (`proc_ppm`):
enabling writes `-1 1300000 -1 1300000` to cap both MT6765 clusters at
1.3 GHz, and disabling restores `-1 -1 -1 -1` (unconstrained). Previously
the hint was ignored, leaving Battery Saver with no CPU frequency effect;
`sepolicy/vendor/hal_power_default.te` allows `hal_power_default` to write
`proc_ppm`. Sustained performance and VR-mode hints remain advisory only
(verbose-logged): their MTK perfmgr/FPSGO/GED controls are a separate
vendor HAL interface and are not writable by `hal_power_default` under the
current SELinux policy.

The top-level `Android.mk` ends with `include $(call all-makefiles-under,$(LOCAL_PATH))`.
That include is load-bearing: Soong's finder (`FindFirstNamedAt`) stops
descending once it matches a directory's `Android.mk`, so without it
`power/Android.mk` and `light/Android.mk` were never parsed and
`PRODUCT_PACKAGES += power.mt6765` silently resolved to nothing (the image
then shipped AOSP's `power.default.so`, whose `power_module_t` has no
`setFeature`, making DT2W a no-op). `ci.yml` checks this explicitly.

### Display and GPU (PowerVR texture swizzle)

SystemUI's RenderThread aborted with `GL errors! ... SkiaOpenGLPipeline.cpp:126`
after `GL error: GL_INVALID_ENUM` (50 identical tombstones). The stock PowerVR
GLES driver (`OpenGL ES 3.2 build 1.9@4971894`) accepts texture swizzle
parameters only for 2D/cube/array/multisample targets, not for the
`GL_TEXTURE_EXTERNAL_OES` target Skia uses for sampled hardware bitmaps, and
records `GL_INVALID_ENUM`. The fix (phh's GSI workaround for PowerVR Rogue):

* `patches/0001-skia-ignore-vendor-texture-swizzle.patch` makes
  `GrGLCaps::textureSwizzleSupport()` honour `ro.skia.ignore_swizzle`;
* `patches/0002-hwui-link-libbase.patch` links `libbase` (for
  `GetBoolProperty`) into `libhwui`;
* `system.prop` sets `ro.skia.ignore_swizzle=true`.

Skia then applies the swizzle in shader code instead of programming the
texture unit. The stock GPU blobs are untouched. This is source-complete but
was still awaiting an on-device verification build in the last recorded state.

### SoundTrigger

`android.hardware.soundtrigger@2.0` is installed, and `device.mk` also lists
`android.hardware.soundtrigger@2.0-impl`: the stock MTK audio service
LegacySupport-dlopens `/vendor/lib/hw/android.hardware.soundtrigger@2.0-impl.so`
(the upstream AOSP `@2.0-impl` module, 32-bit via `AUDIOSERVER_MULTILIB`), and
without it `ISoundTriggerHw` never registers. `manifest.xml` declares
`@2.0::ISoundTriggerHw/default` with hwbinder transport.

## Known limitations / porting notes

* **Fingerprint**: the Egis enumerate/cancel synthesis is host-tested only;
  confirm enrollment on device. The Silead backend does not need callback
  synthesis, but shares the trampoline and stale-notice suppression.
* **Video playback flicker/jitter**: panel CABC is disabled in the kernel LCM
  init tables and SurfaceFlinger no longer latches unsignaled buffers;
  YouTube playback still needs on-device verification across qualities.
* **Face**: forwarding to the OPPO backend is unverified on hardware.
* **GPS**: the legacy `gpsdrv` sysfs ABI and `/data` SELinux labels are fixed,
  but an outdoor cold-start fix still needs verification with a clear sky view
  and mobile data.
* **SELinux** is permissive during bring-up; remove `androidboot.selinux=permissive`
  and the permissive domains before shipping.
* **Codec2 / Vorbis**: kernel commit `3d6c8ef` routes Codec2's wildcard ION
  heap mask to the multimedia heap, and `debug.stagefright.ccodec` is enabled
  again; confirm `c2.android.vorbis.decoder` playback and that SystemUI and
  `system_server` no longer SIGBUS on device. The OMX software Vorbis decoder
  (`OMX.google.vorbis.decoder`) remains installed as a fallback.
* The 8.1 vendor blobs are the highest-risk part of the port. Under full VNDK
  a vendor binary may not resolve `/system/lib[64]` libraries unless they are
  LLNDK/VNDK; a "library not found" failure needs another `VENDOR_CORE_LIBS`
  entry, a system-side copy or a vendor-local compatibility library, not a
  linker-config override.
* Recovery uses the same fstab; the TWRP tree is a separate branch.

## Verification checklist after flashing

```sh
adb shell getprop ro.build.version.sdk                 # 29
adb shell getenforce                                   # Permissive (bring-up)
adb shell dumpsys media.audio_flinger | grep "I/O handle"
adb logcat -c && adb logcat -s AudioALSAStreamManager AudioALSAHardware
# play media: expect no "routing=" / "Err createAudioPatch" lines (HAL 2.0)
adb logcat -s FingerprintService BiometricService FingerprintShim RBS-FingerprintHal
# enroll a fingerprint: expect no "Internal cleanup in progress" wedge
adb logcat -s MNLD GnssHAL mtk_agpsd                     # outdoors, data on
adb shell dumpsys location                              # location reports > 0 on fix
# toggle Battery Saver: expect both clusters capped at 1.3 GHz, then -1 reset
adb shell cat /proc/ppm/policy/userlimit_cpu_freq
```
