# Reconstructed vendor face HAL interface (built from source)

These `.hal` files are a **reference reconstruction** of the stock OPPO
interface, reverse-engineered from the CPH1909 dump,
primarily `system/lib64/vendor.oppo.hardware.biometrics.face@1.0.so`
(the 32-bit `system/lib/...` twin agrees).

They **are built**: `Android.bp` in this directory declares the
`vendor.oppo.hardware.biometrics.face@1.0` `hidl_interface`, which
`biometrics/face/Android.bp` links so the AOSP face@1.0 service can forward
to the stock backend. They are still **not a byte-exact copy** of the
original, so the regenerated interface hash differs from the vendor's (see
below); that does not block `getService()`, which matches by interface name.

Two build details are easy to get wrong and would fail the build if changed:

* The package root `vendor.oppo` is declared by a `hidl_package_root` module
  in `interfaces/vendor/Android.bp`. Without it Soong aborts with
  "Cannot find package root specification for package root 'vendor.oppo'".
* These files must stay at
  `interfaces/vendor/hardware/biometrics/face/1.0/`, i.e.
  `<hidl_package_root dir>/<package minus root>/<version>/`. hidl-gen is handed
  `-rvendor.oppo:<hidl_package_root dir>` and `opendir`s that path to find the
  `.hal` files, so the directory is not free-form.

Package: `vendor.oppo.hardware.biometrics.face@1.0`

| File | Contents |
|------|----------|
| `types.hal` | 5 enums + 3 structs |
| `IBiometricsFace.hal` | 22 methods (transaction codes 1..22) |
| `IBiometricsFaceClientCallback.hal` | 11 callback methods (codes 1..11) |

## How it was recovered

| Data | Source |
|------|--------|
| Method set, order, transaction codes | `BpHwBiometricsFace::_hidl_<m>` bodies (`mov w1,#code` before `transact`) |
| Argument types | demangled `BpHwBiometricsFace::<m>(...)` / `...ClientCallback::<m>(...)` |
| Return wire types | Bn/Bp parcel decode (`int32_t` / `uint64_t`) |
| Enum names + values | generated `toString(<Enum>)` jump tables in `.text`/`.rodata` |
| Struct layouts | generated `toString(const T&)` bodies (field order/type/offset) |
| Interface hashes | `IBiometricsFace::getHashChain` / `...ClientCallback::getHashChain` `.rodata` blobs |

## Frozen hashes observed in the vendor library

```
IBiometricsFace               fb9438a6ebdaf8052c1d27f21e321317e19f227e6b799cd4bf0bac9ea325d7ce
IBiometricsFaceClientCallback 5d07959171b724da3c1291296e1a975308ccaf395cff2db76e9706398f7207a1
android.hidl.base@1.0::IBase  bddab6184d7a346da6a07dc0828cf19a696f4caa3611c51f2e14565a14b40fd9
```

`getHashChain()` returns `[<this interface hash>, <IBase hash>]`
(`Interface::typeChain()` + `Interface::emitDigestChain`).

All three values were re-verified as literal 32-byte blobs in the stock
`system/lib64/vendor.oppo.hardware.biometrics.face@1.0.so` `.rodata`
(REA/Ghidra byte search, 2026-11-20):

| Hash | `.rodata` address |
| --- | --- |
| `IBiometricsFace` | `0x37050` |
| `android.hidl.base@1.0::IBase` | `0x37070` |
| `IBiometricsFaceClientCallback` | `0x370a0` |

## What a re-reverse-engineering pass confirmed

An independent REA/Ghidra re-analysis of both the service binary
(`vendor/bin/hw/vendor.oppo.hardware.biometrics.face@1.0-service`, 32-bit ARM,
sha256 `32454e8b…78f1`) and the interface library re-confirmed, from the shipped
machinery rather than from the notes above:

* **Transaction codes 1..22** for `IBiometricsFace` and **1..11** for
  `IBiometricsFaceClientCallback`, read as the literal constant each
  `BpHw…::_hidl_<m>` passes to `IInterface::transact()`. Order matches the
  declarations in the two `.hal` files exactly.
* **Argument wire types**, from the `Parcel::read*` sequence in each `BnHw…`
  dispatcher — e.g. `enroll` reads a 69-byte buffer then two `uint32`s, and
  `authenticate` reads `uint64` then two `uint32`s.
* **Return wire types**, from the `Parcel::write*` in each `BnHw…` reply:
  `preEnroll` and `getAuthenticatorId` write `uint64`, `setNotify` writes
  `uint64`, everything else writes `int32`.
* **All five enums**, both values and declaration order, by decoding the
  generated `toString(<Enum>)` bodies and cross-checking the value-name string
  tables in `.rodata` (`0x372ad`..`0x375ba`).
* **All three structs**, by reading the field offsets printed by the generated
  `toString(const T&)`: `RectHal` = four `uint32` at `+0,+4,+8,+0xc`; `Point` =
  two `float` at `+0,+4`; `FaceInfoWrapper` = five `float` at
  `+0..+0x10` then `uint32` at `+0x14`.
* **Enum declaration order**: `RequestStatus` declares **`SYS_UNKNOWN = 1`
  first, then `SYS_OK = 0`**. The string table proves this ordering, and
  `FaceError`/`FaceAcquiredInfo` (which happen to be declared in ascending
  value order) prove the table is emitted in declaration order. `types.hal` was
  corrected accordingly; get this wrong and the regenerated hash changes even
  though every numeric value and the wire ABI are identical.
* **The service's other optional ColorOS dependency lookup** is null-safe:
  `face_hidl::notifyInitFinished` calls
  `IFaceHalService::getService("default", true)` and branches on the result,
  logging `"service  NULL"` and returning when the ColorOS framework service
  is absent. (This is separate from the unchecked callback `sp` in
  `face_hidl::on_error`, which is fixed by `tools/patch-face-service.py`.)

## The hash is SHA-256 of the `.hal` source file

hidl-gen computes an interface's frozen hash as
`SHA256(<contents of IBiometricsFace.hal>)`
(`hashing/Hash.cpp::sha256File`; `Coordinator.cpp` passes the `.hal` path to
`AST`; `Interface::emitDigestChain` emits `getFileHash()->raw()`).

Consequence: reproducing `fb9438a6...` would require the **exact original
`.hal` bytes** (comments, whitespace, declaration order), which are not in the
dump. This reconstruction is an ABI-faithful *reference*, not a byte-exact
copy, so its regenerated hash will differ. Declaration order is now known (see
above), but comments and whitespace are not recoverable from the binary.

**This does not block the proxy.** `getService()` resolves a service by
interface *name* (descriptor), not by hash: `getRawServiceInternal()` in
`libhidltransport` calls `canCastInterface()`, which compares descriptor
strings. The hash is only used by `IServiceManager::listByInterface`. So the
reconstructed library built from `Android.bp` here connects to the stock
vendor service by name even though its `getHashChain()` reports a different
digest.

## Stock service behaviour verified from the binary (and shim adaptations)

The stock service binary (`vendor/bin/hw/vendor.oppo.hardware.biometrics.face@1.0-service`,
32-bit Thumb-2, stock md5 `5efc18389f52514d9e77a4cef60f727e`) was
disassembled with its `.gnu_debugdata` mini-symbols. The shim
(`biometrics/face/`) and `tools/patch-face-service.py` rely on these verified
facts:

* `face_hidl::setNotify(callback, modelInit)` stores the HIDL callback `sp` at
  `face_hidl+8`, returns the `face_hidl*` pointer as its device id, and when
  `modelInit == true` runs `Hypnus::setAction(12, 1000)` plus
  `SenseTimeEngine::notifyRecognitionStateChanged(2)`. The shim passes `true`
  and exposes its own stable AOSP device id instead of that pointer.
* `face_hidl::setActiveGroup(gid, storePath)` validates and loads
  `storePath + "/user.db"`, stores the active gid and calls
  `face_hal_goto_idle()`. `enroll`/`authenticate`/`remove` reject a gid that
  does not match the active group (except test gid 999).
* Stock `face_hidl::get(gid)` (offset `0x8774`) is only a log statement
  (`"get, type = %d %d"`) returning `SYS_OK`; it never calls `onEnumerate`.
  The internal `face_hidl::getEnrolledFaceCount()` (entry `0x7944`) calls
  `face_get_enrolled_count()` -> `face_tee_get_template_num()` and returns the
  template count, but is not in the vendor HIDL interface.
  `tools/patch-face-service.py` replaces `get()` with a 32-byte Thumb routine
  that returns `getEnrolledFaceCount(this)` in the `Return<RequestStatus>`
  value slot (`+24`), padding the remaining old bytes to the 120-byte function
  extent with `nop`s. Non-negative values are the enrolled count; negative
  values keep their `RequestStatus` error meaning.
* `face_hidl::on_error` (offset `0x6b88`) dereferences `face_hidl+8` (the HIDL
  client callback `sp`, not a ColorOS `IFaceHalService` pointer) without a
  null check. Before the first `setNotify()` or after a callback is cleared,
  that pointer is NULL and the stock service SIGSEGVs on the first error.
  `tools/patch-face-service.py` replaces the 2-byte `movs r3, #0` at
  `0x6bbe` with `cbz r1, 0x6be0` (epilogue); the same script is idempotent
  and also applies the `get()` patch.
* Callback semantics (also documented in `IBiometricsFaceClientCallback.hal`):
  `onEnrollResult` always reports `faceId = 0`; `onRemoved` always reports
  `faceId = 0`; `onAuthenticated` reports `faceId = 0` on a failed match and
  non-zero on success, its `uint32` token argument is retry/score metadata
  (`face_hidl+48`), and the trailing `vec<uint8_t>` is the 69-byte gatekeeper
  HAT. The AOSP shim normalizes the single stock template to face id 1 (AOSP
  reserves 0 for no template), preserves the `faceId == 0` failure distinction
  on authentication, and synthesizes `onEnumerate`, cancel `onError(CANCELED)`
  and user-change `onLockoutChanged(0)`.
* `face_hidl::getAuthenticatorId()` reads cached `face_hal+48/+52` with no
  discovered writes (likely 0). `face_hidl::getEnrollmentTotalTimes()` returns
  the constant 5. Neither is used by the AOSP shim except pass-through of
  `getAuthenticatorId()`.
* Both `cancelAuthentication()` and `cancelEnrollment()` call
  `face_cancel()` -> `face_hal_goto_idle()`/`face_hal_resume()`. The worker
  cancellation paths observed in `do_enroll`/`do_identify` return without
  emitting `onError(CANCELED)`, which is why the shim synthesizes it.

## Remaining uncertainties (affect source hash, not wire ABI)

1. Whether the int32-returning methods declare `RequestStatus` or `int32_t`
   as their return type (assumed `RequestStatus`).
2. Exact enum member declaration order (values are explicit, so ABI is fixed).
3. Original argument names (only wire types are recoverable).

## Wire ABI summary

`IBiometricsFace` (txn code — signature — return):
```
1  authenticate(uint64_t, uint32_t, uint32_t)              int32_t
2  cancelAuthentication()                                  int32_t
3  enroll(uint8_t[69], uint32_t, uint32_t)                 int32_t
4  cancelEnrollment()                                      int32_t
5  preEnroll()                                             uint64_t
6  remove(uint32_t, uint32_t)                              int32_t
7  getAuthenticatorId()                                    uint64_t
8  setActiveGroup(uint32_t, string)                        int32_t
9  setNotify(IBiometricsFaceClientCallback, bool)          uint64_t
10 postEnroll()                                            int32_t
11 executeCommand(uint32_t)                                int32_t
12 cancelCommand(uint32_t)                                 int32_t
13 get(uint32_t)                                           int32_t
14 verifyFace(vec<uint8_t>, uint64_t, uint32_t)            int32_t
15 getEnrollmentTotalTimes()                               int32_t
16 setPreviewFrame(RectHal)                                int32_t
17 setPreviewSurface()                                     int32_t
18 getPreViewWidth()                                       int32_t
19 getPreViewHeight()                                      int32_t
20 dynamicallyConfigLog(FaceLogType, uint32_t)             int32_t
21 updateRusNativeData(float)                              int32_t
22 updateSettingSwitchStatus(SwitchType, bool)             int32_t
```

`IBiometricsFaceClientCallback` (txn code — signature):
```
1  onEnrollResult(uint64_t, uint32_t, uint32_t, uint32_t)
2  onAcquired(uint64_t, FaceAcquiredInfo)
3  onAuthenticated(uint64_t, uint32_t, uint32_t, uint32_t, vec<uint8_t>)
4  onError(uint64_t, FaceError)
5  onRemoved(uint64_t, uint32_t, uint32_t)
6  onEnumerate(uint64_t, vec<uint32_t>, uint32_t)
7  onCommandResult(uint64_t, vec<uint32_t>, vec<string>)
8  onFilterFailedAcquired(uint64_t, uint32_t)
9  onFailReasonAcquired(uint64_t, uint32_t)
10 unlockRawImageDelivery(uint32_t)
11 onStaticsReport(uint32_t, uint32_t)
```
