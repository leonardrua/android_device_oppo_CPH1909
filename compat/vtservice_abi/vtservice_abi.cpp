// Compatibility shims for the Android 8.1 MTK ViLTE libraries.
//
// 1) The 8.1 MTK ViLTE libraries (libsource.so, libsink.so,
//    libstagefright_wfd_mtk.so, libmtkavenhancements.so) were built when
//    MediaSource inherited BnMediaSource, putting a BBinder secondary base at
//    +4. They import the non-virtual destructor thunks
//    _ZThn4_N7android11MediaSourceD{0,1}Ev. Android 10's libstagefright still
//    exports the real MediaSource destructors but no longer generates those
//    thunks. Resolve the real destructors at runtime and adjust `this` back by
//    4 bytes (the legacy thunk contract).
// 2) Android 10 no longer exports sp_report_stack_pointer() from libutils.
//    AOSP reports this as a fatal sp<> misuse; do the same instead of silently
//    returning.
// 3) Android 10 does not export atrace_get_enabled_tags() from libcutils
//    (it became an inline helper in cutils/trace.h). Implement the old
//    out-of-line accessor against libcutils' real atrace state.

#define LOG_TAG "vtservice_abi"

#include <dlfcn.h>
#include <stdint.h>

#include <log/log.h>

#include <abi_export.h>

// Declarations from cutils/trace.h. Include the header would define an
// incompatible static inline atrace_get_enabled_tags() in this TU, so
// reference the exported state directly.
extern "C" {
void atrace_setup();
extern uint64_t atrace_enabled_tags;
}

namespace {

using MediaSourceDtorFn = void (*)(void*);

void* lookupMediaSourceDtor(const char* symbolName) {
    void* symbol = dlsym(RTLD_DEFAULT, symbolName);
    if (symbol != nullptr) {
        return symbol;
    }

    // Consumers normally link libstagefright.so, which is why RTLD_DEFAULT
    // finds the destructor. Fall back to loading it if the caller did not.
    static void* stagefrightHandle = []() -> void* {
        void* handle = dlopen("libstagefright.so", RTLD_NOW | RTLD_NOLOAD);
        if (handle == nullptr) {
            handle = dlopen("libstagefright.so", RTLD_NOW);
        }
        return handle;
    }();
    if (stagefrightHandle == nullptr) {
        ALOGE("Unable to open libstagefright.so: %s", dlerror());
        return nullptr;
    }
    return dlsym(stagefrightHandle, symbolName);
}

void callMediaSourceDtor(void* self, const char* symbolName) {
    if (self == nullptr) {
        ALOGE("MediaSource destructor thunk called with null this");
        return;
    }

    auto dtor = reinterpret_cast<MediaSourceDtorFn>(lookupMediaSourceDtor(symbolName));
    if (dtor == nullptr) {
        LOG_ALWAYS_FATAL("Unable to resolve %s", symbolName);
    }
    dtor(static_cast<char*>(self) - 4);
}

}  // namespace

extern "C" ABI_EXPORT void* _ZThn4_N7android11MediaSourceD1Ev(void* self) {
    callMediaSourceDtor(self, "_ZN7android11MediaSourceD1Ev");
    return self == nullptr ? nullptr : static_cast<char*>(self) - 4;
}

extern "C" ABI_EXPORT void* _ZThn4_N7android11MediaSourceD0Ev(void* self) {
    callMediaSourceDtor(self, "_ZN7android11MediaSourceD0Ev");
    return self == nullptr ? nullptr : static_cast<char*>(self) - 4;
}

namespace android {

ABI_EXPORT void sp_report_stack_pointer() {
    LOG_ALWAYS_FATAL("sp<> constructed with stack pointer argument");
}

}  // namespace android

extern "C" ABI_EXPORT uint64_t atrace_get_enabled_tags() {
    atrace_setup();
    return __atomic_load_n(&atrace_enabled_tags, __ATOMIC_RELAXED);
}
