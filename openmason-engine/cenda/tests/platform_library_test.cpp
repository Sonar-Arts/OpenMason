// libmason_platform as a host loads it: its handshake, a window without a desktop, and that GLFW stays inside.

#include "mason/platform.h"

#include <cstdio>
#include <string_view>

#ifndef _WIN32
#include <dlfcn.h>
#endif

int main() {
    if (mpl_abi_version() != MPL_ABI_VERSION) return std::puts("another ABI"), 1;
#ifndef _WIN32
    if (dlsym(RTLD_DEFAULT, "glfwInit")) return std::puts("GLFW is exported"), 1;
#endif
    if (mpl_system() != MPL_SYSTEM_ANY || !mpl_start(MPL_POLICY_WAYLAND, "headless", 0)) return std::puts(mpl_last_error()), 1;
    if (mpl_system() != MPL_SYSTEM_HEADLESS || std::string_view(mpl_system_name()) != "headless") return std::puts("not headless"), 1;
    mpl_stop();
    return mpl_system() == MPL_SYSTEM_ANY ? 0 : 1;
}
