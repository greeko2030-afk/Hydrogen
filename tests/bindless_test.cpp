#include "hydrogen/bindless.hpp"

#include <cstdio>
#include <cstdlib>

int main() {
    try {
        hg::Context context;
        hg::Buffer a(context, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        hg::Buffer b(context, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        hg::BindlessTable table(context);
        std::printf("mode: %s, capacity %u\n", table.bindless() ? "bindless" : "fallback", table.capacity());
        const auto first = table.add(a.handle);
        const auto second = table.add(b.handle);
        table.remove(first);
        const bool reused = table.add(b.handle) == first;
        return (first != second && reused) ? 0 : 1;
    } catch (const hg::NoDeviceError& e) {
        std::fprintf(stderr, "skipped: %s\n", e.what());
        return std::getenv("HG_REQUIRE_GPU") ? 1 : 77;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
