# CPH1909 ABI compatibility shims

Stock Android 8.1 blobs import symbols that Android 10 removed, hid behind
version scripts, or changed ABI. These small source-built libraries provide
those symbols using the real Android 10 headers and platform APIs where
possible.

## Conventions

* `compat_abi_defaults` (`compat/Android.bp`) sets `-Wall -Werror` and
  `-fvisibility=hidden`.
* Only the exact symbols imported by the stock blobs are exported, via
  `ABI_EXPORT` from `include/abi_export.h`. Helper functions stay hidden.
* Generated HIDL headers are included from the real interface libraries
  (`android.hardware.*@*`); asm-labelled wrappers call the generated inline
  `toString()`/`operator==` helpers with the legacy mangled symbol names.
* Internal shared helpers live in `include/` (`compat_fence.h`).

## Libraries

| Module | Installed variants | Purpose |
| --- | --- | --- |
| `libaudio_abi_v28` | vendor 32/64 | `audio::V2_0::toString(Result)` using the real audio@2.0 enum, plus 8.1 `HidlUtils` conversions. |
| `libbase_compat` | vendor 32/64 | Android 10 `android::base::StartsWith/EndsWith(std::string_view, ...)` overloads matching AOSP semantics. |
| `libcamera_abi_v28` | vendor 32/64 | Real camera@3.2 / hidl-base `toString()`, old `GraphicBufferMapper::lock()` / `GraphicBuffer::lock()` forwarding, and legacy `Fence::~Fence()`. |
| `libims_abi_v28` (`_system`) | vendor + system 32/64 | `HTTPBase` socket tagging via `libnetd_client.so` `tagSocket`/`untagSocket` with fd validation and AOSP-style failure logging. |
| `libradio_abi_v28` | vendor 32/64 | Real radio@1.0 `operator==`/`!=` and `toString()` helpers for `OperatorInfo`, `DataProfileInfo`, `SetupDataCallResult`, `Clir`, `CallForwardInfoStatus`. |
| `libsensor_abi_v28` | vendor 32/64 | `android::AppOpsManager` constructor (real `Mutex` layout) and the complete Android 10 static permission→op map used by `libsensor.so`. |
| `libvtservice_abi_v28` (`_system`) | vendor + system 32/64 | `MediaSource` non-virtual destructor thunks forwarding to libstagefright's destructors, fatal `sp_report_stack_pointer()`, and `atrace_get_enabled_tags()` backed by libcutils state. |
| `libwifi_abi_v28` | vendor 32/64 | `wifi::V1_0::toString(sp<IWifiChipEventCallback>)` using the real descriptor/`isRemote()` format with a null guard. |
| `libshim_showlogo` | system 32 | KPOC charger SurfaceFlinger forwards: `createSurface` with `LayerMetadata`, batched global transactions, legacy `setDisplayProjection`/`setLayer`, `clear()`→`destroy()`, `getBuiltInDisplay(0)`→internal token, 8.1-size `DisplayInfo` copy wrapper, and `Fence::~Fence()`. |

## Notes

* `libshowlogo.so`/`libsysenv_system.so` list `libshim_showlogo.so` first in
  `DT_NEEDED`, so its `getDisplayInfo()` wrapper interposes libgui's 56-byte
  Android 10 `DisplayInfo` write and copies only the 48-byte 8.1 fields.
* The custom `_Znwj` shim was removed: `libshowlogo.so` resolves its
  versioned `_Znwj@LIBC_O` from `libstdc++.so` and `libsysenv_system.so`
  resolves the unversioned symbol from the platform C++ runtime.
* Build the full image with `./build.sh bacon`, or individual modules with
  `m -j48 libaudio_abi_v28 ...` after `lunch lineage_CPH1909-userdebug`.
