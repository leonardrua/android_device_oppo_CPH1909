// Compatibility shim for Android 8.1 stagefright HTTPBase socket tagging.
//
// The 8.1 IMS stack (system/lib/libimsma_socketwrapper.so) imports
// android::HTTPBase::RegisterSocketUserTag / UnRegisterSocketUserTag, which
// Android 10 no longer exports. Android 10 moved the implementation to netd's
// client library (tagSocket/untagSocket). Resolve those at runtime from the
// already-loaded libnetd_client.so (or load it as a fallback) and preserve the
// 8.1 error-reporting and fd-validation behavior from libcutils/qtaguid.cpp.

#define LOG_TAG "HTTPBase"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/types.h>
#include <unistd.h>

#include <log/log.h>

#include <abi_export.h>

namespace {

using TagSocketFn = int (*)(int, uint32_t, uid_t);
using UntagSocketFn = int (*)(int);

struct NetdClient {
    TagSocketFn tagSocket = nullptr;
    UntagSocketFn untagSocket = nullptr;
};

const NetdClient& getNetdClient() {
    static const NetdClient client = []() {
        NetdClient result;

        // libimsma_socketwrapper.so links libnetd_client.so, so the symbols
        // are normally already present in the process.
        result.tagSocket =
                reinterpret_cast<TagSocketFn>(dlsym(RTLD_DEFAULT, "tagSocket"));
        result.untagSocket =
                reinterpret_cast<UntagSocketFn>(dlsym(RTLD_DEFAULT, "untagSocket"));

        if (result.tagSocket == nullptr || result.untagSocket == nullptr) {
            void* handle = dlopen("libnetd_client.so", RTLD_NOW);
            if (handle == nullptr) {
                ALOGE("Failed to open libnetd_client.so: %s", dlerror());
                return result;
            }
            if (result.tagSocket == nullptr) {
                result.tagSocket =
                        reinterpret_cast<TagSocketFn>(dlsym(handle, "tagSocket"));
            }
            if (result.untagSocket == nullptr) {
                result.untagSocket =
                        reinterpret_cast<UntagSocketFn>(dlsym(handle, "untagSocket"));
            }
            if (result.tagSocket == nullptr || result.untagSocket == nullptr) {
                ALOGE("Failed to resolve netd socket tagging functions: %s", dlerror());
            }
        }

        return result;
    }();
    return client;
}

int tagSocketChecked(int sockfd, uint32_t tag, uid_t uid) {
    // Do not pass a stale fd number to netd: it could now refer to netd's own
    // socket. This mirrors qtaguid_tagSocket() in libcutils.
    if (fcntl(sockfd, F_GETFD) < 0) {
        return -1;
    }

    const NetdClient& client = getNetdClient();
    if (client.tagSocket == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    return client.tagSocket(sockfd, tag, uid);
}

int untagSocketChecked(int sockfd) {
    if (fcntl(sockfd, F_GETFD) < 0) {
        return -1;
    }

    const NetdClient& client = getNetdClient();
    if (client.untagSocket == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    return client.untagSocket(sockfd);
}

}  // namespace

extern "C" {

ABI_EXPORT void _ZN7android8HTTPBase21RegisterSocketUserTagEijj(
        int sockfd, uid_t uid, uint32_t tag) {
    const int res = tagSocketChecked(sockfd, tag, uid);
    if (res != 0) {
        ALOGE("Failed tagging socket %d for uid %u (My UID=%u)",
                sockfd, static_cast<unsigned>(uid), static_cast<unsigned>(geteuid()));
    }
}

ABI_EXPORT void _ZN7android8HTTPBase23UnRegisterSocketUserTagEi(int sockfd) {
    const int res = untagSocketChecked(sockfd);
    if (res != 0) {
        ALOGE("Failed untagging socket %d (My UID=%u)",
                sockfd, static_cast<unsigned>(geteuid()));
    }
}

}  // extern "C"
