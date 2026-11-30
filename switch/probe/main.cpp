// Demonbrandt M0: original, asset-free platform diagnostics.
#include <switch.h>
#include <arm_neon.h>
#include <array>
#include <atomic>
#include <bit>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <exception>
#include <thread>

#if !defined(__aarch64__) || !defined(__SWITCH__)
#error This probe requires AArch64 Horizon OS.
#endif
static_assert(sizeof(void*) == 8);
static_assert(std::endian::native == std::endian::little);

namespace {
FILE* logfile = nullptr;
thread_local int tls_value = 17;
constexpr size_t page = 0x1000;
constexpr uintptr_t span = 0x100000000ULL;
constexpr std::array<uintptr_t, 7> offsets{
    0x00010000, 0x10000000, 0x20000000, 0x30000000,
    0x40000000, 0xC0000000, 0xD0000000
};
const char* outcome(bool ok) { return ok ? "PASS" : "FAIL"; }
void log(const char* fmt, ...) {
    va_list a, b;
    va_start(a, fmt);
    va_copy(b, a);
    std::vprintf(fmt, a);
    if (logfile) { std::vfprintf(logfile, fmt, b); std::fflush(logfile); }
    va_end(b);
    va_end(a);
}
void info(InfoType type, const char* name) {
    u64 v = 0;
    Result rc = svcGetInfo(&v, type, CUR_PROCESS_HANDLE, 0);
    log("%s rc=%08x value=0x%016" PRIx64 "\n", name, unsigned(rc), uint64_t(v));
}
bool cpu_test() {
    volatile uint32_t seed = 0x12345678u;
    const auto v = vdupq_n_u32(seed);
    const auto swap = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(v)));
    const bool endian = vgetq_lane_u32(swap, 0) == 0x78563412u;
    const uint8_t bytes[16] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    volatile uint8_t index = 7;
    auto shuffled = vqtbl1q_u8(vld1q_u8(bytes), vdupq_n_u8(index));
    const bool shuffle = vgetq_lane_u8(shuffled, 0) == 7;
    std::atomic<unsigned> count{0};
    std::atomic<bool> worker_tls{true};
    tls_value = 29;
    try {
        auto work = [&] {
            if (tls_value != 17) worker_tls.store(false);
            tls_value = 42;
            for (unsigned i=0; i<10000; ++i) count.fetch_add(1, std::memory_order_relaxed);
        };
        std::jthread a(work), b(work);
    } catch (const std::exception& e) {
        log("thread error: %s\n", e.what());
        return false;
    }
    const bool threads = worker_tls.load() && tls_value == 29 && count.load() == 20000;
    log("NEON endian=%s shuffle=%s\nTLS/threads/atomic=%s count=%u\n",
        outcome(endian), outcome(shuffle), outcome(threads), count.load());
    log("atomic32_lockfree=%d atomic64_lockfree=%d\n",
        int(std::atomic<uint32_t>::is_always_lock_free), int(std::atomic<uint64_t>::is_always_lock_free));
    return endian && shuffle && threads;
}
struct Mapping { Handle handle = INVALID_HANDLE; bool mapped = false; };
bool guest_test() {
    // Over-reserve virtual space only, then select a 4 GiB-aligned 4 GiB slice.
    virtmemLock();
    void* raw = virtmemFindAslr(span * 2, page);
    const uintptr_t p = reinterpret_cast<uintptr_t>(raw);
    const uintptr_t base = (p + span - 1) & ~(span - 1);
    auto* res = raw ? virtmemAddReservation(reinterpret_cast<void*>(base), span) : nullptr;
    virtmemUnlock();
    log("raw=%p aligned_guest_base=0x%016" PRIxPTR " span=0x%" PRIxPTR "\n", raw, base, span);
    if (!res) { log("GUEST_RESERVE=FAIL\n"); return false; }
    log("GUEST_RESERVE=PASS\n");
    bool ok = true;
    for (auto offset : offsets) {
        MemoryInfo m{}; u32 pi = 0;
        Result rc = svcQueryMemory(&m, &pi, base + offset);
        log("query guest=%08" PRIxPTR " rc=%08x type=%u perm=%u\n", offset, unsigned(rc), unsigned(m.type), unsigned(m.perm));
        ok &= R_SUCCEEDED(rc) && m.type == MemType_Unmapped;
    }
    std::array<Mapping, offsets.size()> mappings{};
    const bool hinted = envIsSyscallHinted(0x50) && envIsSyscallHinted(0x13) && envIsSyscallHinted(0x14);
    log("shared-memory syscall hints=%d\n", int(hinted));
    if (!hinted || !ok) {
        log("GUEST_BACKING=BLOCKED (syscall hints or address query)\n");
        ok = false;
    } else {
        for (size_t i=0; i<offsets.size(); ++i) {
            auto& m = mappings[i];
            Result rc = svcCreateSharedMemory(&m.handle, page, Perm_Rw, Perm_Rw);
            log("create guest=%08" PRIxPTR " rc=%08x\n", offsets[i], unsigned(rc));
            if (R_FAILED(rc)) { m.handle = INVALID_HANDLE; ok = false; break; }
            rc = svcMapSharedMemory(m.handle, reinterpret_cast<void*>(base+offsets[i]), page, Perm_Rw);
            log("map guest=%08" PRIxPTR " rc=%08x\n", offsets[i], unsigned(rc));
            if (R_FAILED(rc)) { ok = false; break; }
            m.mapped = true;
        }
        if (ok) {
            for (size_t i=0; i<offsets.size(); ++i) {
                auto* ptr = reinterpret_cast<volatile uint32_t*>(base+offsets[i]);
                *ptr = 0xd3500000u + uint32_t(i);
                ptr[page/4-1] = 0xbeef0000u + uint32_t(i);
            }
            for (size_t i=0; i<offsets.size(); ++i) {
                auto* ptr = reinterpret_cast<volatile uint32_t*>(base+offsets[i]);
                ok &= *ptr == 0xd3500000u + uint32_t(i);
                ok &= ptr[page/4-1] == 0xbeef0000u + uint32_t(i);
            }
            log("independent page contents=%s\n", outcome(ok));
        }
        log("GUEST_BACKING=%s\n", outcome(ok));
    }
    bool cleanup = true;
    for (size_t i=offsets.size(); i-- > 0;) {
        auto& m = mappings[i];
        if (m.mapped) {
            Result rc = svcUnmapSharedMemory(m.handle, reinterpret_cast<void*>(base+offsets[i]), page);
            log("unmap guest=%08" PRIxPTR " rc=%08x\n", offsets[i], unsigned(rc));
            cleanup &= R_SUCCEEDED(rc);
        }
        if (m.handle != INVALID_HANDLE) cleanup &= R_SUCCEEDED(svcCloseHandle(m.handle));
    }
    virtmemLock();
    virtmemRemoveReservation(res);
    virtmemUnlock();
    log("GUEST_CLEANUP=%s\n", outcome(cleanup));
    return ok && cleanup;
}
}
int main() {
    consoleInit(nullptr);
    logfile = std::fopen("sdmc:/switch/demonbrandt-probe.log", "w");
    const bool logging = logfile != nullptr;
    log("Demonbrandt M0.1 | asset-free Horizon probe\ncompiler=%s\napplet_type=%d SD_log=%s\n",
        __VERSION__, int(appletGetAppletType()), outcome(logging));
    info(InfoType_TotalMemorySize, "total_memory");
    info(InfoType_UsedMemorySize, "used_memory_before");
    info(InfoType_CoreMask, "allowed_cores");
    info(InfoType_AslrRegionAddress, "aslr_base");
    info(InfoType_AslrRegionSize, "aslr_size");
    info(InfoType_AliasRegionAddress, "alias_base");
    info(InfoType_AliasRegionSize, "alias_size");
    info(InfoType_HeapRegionAddress, "heap_base");
    info(InfoType_HeapRegionSize, "heap_size");
    info(InfoType_SystemResourceSizeTotal, "system_resource_total");
    info(InfoType_SystemResourceSizeUsed, "system_resource_used");
    const bool cpu = cpu_test();
    log("CPU_RESULT=%s\n", outcome(cpu));
    consoleUpdate(nullptr);
    const bool memory = guest_test();
    info(InfoType_UsedMemorySize, "used_memory_after");
    log("M0_1_RESULT=%s\nNot tested: real guest execution, bulk memory, protection/faults, GPU.\nPress + to exit.\n",
        outcome(cpu && memory && logging));
    if (logfile) { std::fclose(logfile); logfile = nullptr; }
    PadState pad{};
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
    return cpu && memory && logging ? 0 : 1;
}
