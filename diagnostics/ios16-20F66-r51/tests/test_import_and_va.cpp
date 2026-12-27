// Host ASan/UBSan test for:
// 1. Real nm_a530_transport.inc: nm_gpu_import_bo (RO->RW upgrade, surface_id mismatch,
//    deferred stale invalidation during draw_busy, immediate invalidation when idle,
//    32-slot LRU eviction) and zero-copy nm_gpu_clear.
// 2. KMD IOVA 4K page bitmap allocator (511 MiB pool = 130,816 pages):
//    2,000 randomized alloc/free cycles verifying zero overlaps, zero leaks, bounded IOVA.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <vector>

#include "nm_quad.hpp"
#include "nm_a530.hpp"
#include "nm_a530_compute.hpp"

typedef int32_t kern_return_t;
typedef uint32_t io_connect_t;
typedef uint64_t mach_vm_address_t;
typedef uint64_t mach_vm_size_t;
typedef uint32_t IOOptionBits;
static inline uint32_t nm_mach_task_self() { return 1; }

#define G0345D_DEV_FLAG_RASTER_DOMAINS (1U << 30)
#define NATIVE_ADRENO_METHOD_BO_ALLOC 2U
#define NATIVE_ADRENO_METHOD_BO_MAP 3U
#define NATIVE_ADRENO_METHOD_BO_FREE 4U
#define NATIVE_ADRENO_METHOD_SUBMIT 5U
#define NATIVE_ADRENO_METHOD_WAIT_FENCE 6U
#define NATIVE_ADRENO_METHOD_BO_CPU_MAP 13U
#define NATIVE_ADRENO_METHOD_BO_IMPORT 16U
#define NATIVE_ADRENO_METHOD_BO_CACHE_SYNC 22U
#define NATIVE_ADRENO_MAP_PERM_READ (1U << 0)
#define NATIVE_ADRENO_MAP_PERM_WRITE (1U << 1)
#define NATIVE_ADRENO_ABI_MAX_BUFFERS 128U

struct NmAbiBoAlloc { uint64_t bytes; uint32_t align_log2; uint32_t contiguous; };
struct NmAbiBoAllocReply { uint64_t handle; };
struct NmAbiBoImport { uint64_t address; uint64_t bytes; };
struct NmAbiBoMap { uint64_t handle; uint64_t iova; uint32_t permissions; uint32_t writeback; uint32_t shareability; uint32_t reserved; };
struct NmAbiBoMapReply { uint64_t iova; };
struct NmAbiBoFree { uint64_t handle; };
struct NmAbiBoCpuMap { uint64_t handle; };
struct NmAbiBoCpuMapReply { uint32_t token; uint32_t reserved; uint64_t bytes; };
struct NmAbiBoCacheSync { uint64_t handle; uint64_t offset; uint64_t bytes; };
struct NmAbiSubmitBuffer { uint64_t handle; uint64_t iova; uint64_t bytes; };
struct NmAbiSubmit { uint32_t buffer_count; uint32_t reserved; uint64_t queue; uint64_t wait_fence; uint64_t wait_timeout_ns; NmAbiSubmitBuffer buffers[NATIVE_ADRENO_ABI_MAX_BUFFERS]; };
struct NmAbiSubmitReply { uint64_t fence; };
struct NmAbiWaitFence { uint64_t fence; uint64_t timeout_ns; };

struct NmGpuBo { uint64_t handle; a530::Buffer mapping; volatile uint32_t *cpu; uint32_t token; };
struct NmGpuImportEntry {
    uint64_t cpu_addr; uint64_t bytes; uint64_t handle; uint64_t iova;
    uint32_t last_use; uint32_t surface_id; bool writable; bool stale;
};
struct NmGpuTransport {
    io_connect_t connect;
    uint32_t chip_id;
    uint64_t va_start, va_size, queue_id;
    NmGpuBo sync_ib, sync_dst;
    NmGpuBo control, target, source;
    NmGpuImportEntry imports[32];
    uint32_t import_clock, import_lock, zc_hits, zc_miss_pitch, zc_miss_other;
    uint32_t draw_serial, clear_count, draw_busy, pulse_busy;
    bool hw_ready, fill_ready, copy_ready, blend_ready;
    bool copy_over_ready;
    bool scale_ready[2];
    uint32_t rect_count[6];
};

// Mock KMD state using the EXACT bitmap allocator we are putting into g282_adreno530_agx.h
static constexpr uint64_t G282_VA_POOL_BASE = 0x40100000ULL;
static constexpr uint32_t G282_VA_POOL_PAGES = 130816U; // 511 MiB (256 L3 tables minus 1 MiB selftest)
static uint64_t g282_va_bits[(G282_VA_POOL_PAGES + 63U) / 64U] = {};
static uint32_t g282_va_hint = 0;

static inline bool g282_va_bit_get(uint32_t idx) {
    return (g282_va_bits[idx >> 6] & (1ULL << (idx & 63U))) != 0ULL;
}
static inline void g282_va_bit_set(uint32_t idx) {
    g282_va_bits[idx >> 6] |= (1ULL << (idx & 63U));
}
static inline void g282_va_bit_clr(uint32_t idx) {
    g282_va_bits[idx >> 6] &= ~(1ULL << (idx & 63U));
}
static uint64_t g282_va_alloc_nolock(uint64_t byte_len) {
    uint64_t n_pages64 = (byte_len + 4095ULL) >> 12;
    if (n_pages64 == 0ULL || n_pages64 >= G282_VA_POOL_PAGES) return 0ULL;
    uint32_t need = (uint32_t)n_pages64 + 1U; // +1 guard page
    for (uint32_t pass = 0; pass < 2U; ++pass) {
        uint32_t start = (pass == 0U) ? g282_va_hint : 0U;
        uint32_t limit = (pass == 0U) ? G282_VA_POOL_PAGES : (g282_va_hint + need < G282_VA_POOL_PAGES ? g282_va_hint + need : G282_VA_POOL_PAGES);
        uint32_t run = 0;
        uint32_t run_start = start;
        for (uint32_t p = start; p < limit; ++p) {
            if (!g282_va_bit_get(p)) {
                if (run == 0U) run_start = p;
                if (++run == need) {
                    for (uint32_t k = 0; k < need; ++k) g282_va_bit_set(run_start + k);
                    g282_va_hint = (run_start + need < G282_VA_POOL_PAGES) ? (run_start + need) : 0U;
                    return G282_VA_POOL_BASE + ((uint64_t)run_start << 12);
                }
            } else {
                run = 0;
            }
        }
    }
    return 0ULL;
}
static void g282_va_free_nolock(uint64_t iova, uint64_t byte_len) {
    if (iova < G282_VA_POOL_BASE || (iova & 4095ULL)) return;
    uint64_t start64 = (iova - G282_VA_POOL_BASE) >> 12;
    uint64_t need64 = ((byte_len + 4095ULL) >> 12) + 1ULL;
    if (start64 >= G282_VA_POOL_PAGES || need64 > G282_VA_POOL_PAGES - start64) return;
    uint32_t start = (uint32_t)start64, need = (uint32_t)need64;
    for (uint32_t k = 0; k < need; ++k) g282_va_bit_clr(start + k);
}

struct MockBo { uint64_t cpu_addr; uint64_t bytes; uint64_t iova; uint32_t perms; bool freed; };
static std::map<uint64_t, MockBo> g_bos;
static uint64_t g_next_handle = 1;
static uint64_t g_next_fence = 1;
static uint32_t g_sync_calls = 0;
static uint32_t g_free_calls = 0;
static uint32_t g_import_calls = 0;
static volatile uint32_t *g_stamp_ptr = nullptr;

static void nm_send_note(io_connect_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
static kern_return_t IOConnectMapMemory64(io_connect_t, uint32_t, uint32_t, mach_vm_address_t *, mach_vm_size_t *, IOOptionBits) { return 0; }
static kern_return_t IOConnectUnmapMemory64(io_connect_t, uint32_t, uint32_t, mach_vm_address_t) { return 0; }
static kern_return_t IOServiceClose(io_connect_t) {
    // Simulate KMD clientClose() freeing all remaining client BOs
    for (auto &kv : g_bos) {
        if (!kv.second.freed) {
            if (kv.second.iova) g282_va_free_nolock(kv.second.iova, kv.second.bytes);
            kv.second.freed = true;
            ++g_free_calls;
        }
    }
    return 0;
}

static kern_return_t IOConnectCallStructMethod(io_connect_t, uint32_t sel,
                                               const void *in, size_t in_sz,
                                               void *out, size_t *out_sz) {
    if (sel == NATIVE_ADRENO_METHOD_BO_IMPORT) {
        assert(in_sz == sizeof(NmAbiBoImport) && out && *out_sz == sizeof(NmAbiBoAllocReply));
        const auto *req = (const NmAbiBoImport *)in;
        uint64_t h = g_next_handle++;
        g_bos[h] = {req->address, req->bytes, 0, 0, false};
        ++g_import_calls;
        ((NmAbiBoAllocReply *)out)->handle = h;
        return 0;
    }
    if (sel == NATIVE_ADRENO_METHOD_BO_MAP) {
        assert(in_sz == sizeof(NmAbiBoMap) && out && *out_sz == sizeof(NmAbiBoMapReply));
        const auto *req = (const NmAbiBoMap *)in;
        auto it = g_bos.find(req->handle);
        assert(it != g_bos.end() && !it->second.freed);
        uint64_t iova = g282_va_alloc_nolock(it->second.bytes);
        assert(iova != 0);
        it->second.iova = iova;
        it->second.perms = req->permissions;
        ((NmAbiBoMapReply *)out)->iova = iova;
        return 0;
    }
    if (sel == NATIVE_ADRENO_METHOD_BO_FREE) {
        assert(in_sz == sizeof(NmAbiBoFree));
        const auto *req = (const NmAbiBoFree *)in;
        auto it = g_bos.find(req->handle);
        assert(it != g_bos.end() && !it->second.freed);
        if (it->second.iova) g282_va_free_nolock(it->second.iova, it->second.bytes);
        it->second.freed = true;
        ++g_free_calls;
        return 0;
    }
    if (sel == NATIVE_ADRENO_METHOD_BO_CACHE_SYNC) {
        assert(in_sz == sizeof(NmAbiBoCacheSync));
        const auto *req = (const NmAbiBoCacheSync *)in;
        auto it = g_bos.find(req->handle);
        assert(it != g_bos.end() && !it->second.freed);
        assert(req->offset <= it->second.bytes && req->bytes <= it->second.bytes - req->offset);
        ++g_sync_calls;
        return 0;
    }
    if (sel == NATIVE_ADRENO_METHOD_SUBMIT) {
        assert(in_sz == sizeof(NmAbiSubmit) && out && *out_sz == sizeof(NmAbiSubmitReply));
        // Satisfy nm_execute timestamp check on mock GPU execution
        if (g_stamp_ptr) {
            g_stamp_ptr[0] = 0x11112222U;
            g_stamp_ptr[1] = 0x33334444U;
            g_stamp_ptr[2] = 0x55556666U;
            g_stamp_ptr[16] = 0x53000001U;
        }
        ((NmAbiSubmitReply *)out)->fence = g_next_fence++;
        return 0;
    }
    if (sel == NATIVE_ADRENO_METHOD_WAIT_FENCE) {
        return 0;
    }
    return -1;
}

#include "nm_a530_transport.inc"

int main() {
    // 1. Test nm_gpu_import_bo cache correctness
    NmGpuTransport tr = {};
    tr.connect = 1;
    a530::Buffer b1{}, b2{};
    uint64_t h1 = 0, h2 = 0;

    // Import RO
    assert(nm_gpu_import_bo(tr, 0x10000000ULL, 0x4000ULL, 42U, false, b1, h1));
    assert(g_import_calls == 1 && g_bos[h1].perms == NATIVE_ADRENO_MAP_PERM_READ);

    // Hit RO cache with same (addr, bytes, surface_id)
    assert(nm_gpu_import_bo(tr, 0x10000000ULL, 0x4000ULL, 42U, false, b2, h2));
    assert(g_import_calls == 1 && h2 == h1 && b2.va == b1.va);

    // Upgrade RO -> RW MUST evict old handle and re-import RW!
    assert(nm_gpu_import_bo(tr, 0x10000000ULL, 0x4000ULL, 42U, true, b2, h2));
    assert(g_import_calls == 2 && h2 != h1 && g_bos[h1].freed);
    assert(g_bos[h2].perms == (NATIVE_ADRENO_MAP_PERM_READ | NATIVE_ADRENO_MAP_PERM_WRITE));

    // Subsequent RO query can reuse the RW mapping safely
    a530::Buffer b3{}; uint64_t h3 = 0;
    assert(nm_gpu_import_bo(tr, 0x10000000ULL, 0x4000ULL, 42U, false, b3, h3));
    assert(g_import_calls == 2 && h3 == h2);

    // Same VA reused for a NEW surface_id (43) MUST evict old handle and re-import!
    assert(nm_gpu_import_bo(tr, 0x10000000ULL, 0x4000ULL, 43U, true, b3, h3));
    assert(g_import_calls == 3 && h3 != h2 && g_bos[h2].freed);

    // Deferred invalidation while draw_busy == 1: must NOT free immediately!
    uint32_t frees_before = g_free_calls;
    tr.draw_busy = 1;
    nm_gpu_invalidate_import(&tr, 0x10000000ULL, 43U);
    assert(g_free_calls == frees_before && !g_bos[h3].freed);
    tr.draw_busy = 0;
    // Next import MUST retire deferred stale entry and re-import fresh!
    a530::Buffer b4{}; uint64_t h4 = 0;
    assert(nm_gpu_import_bo(tr, 0x10000000ULL, 0x4000ULL, 43U, true, b4, h4));
    assert(g_bos[h3].freed && h4 != h3);

    // Immediate invalidation when draw_busy == 0: MUST free immediately!
    nm_gpu_invalidate_import(&tr, 0x10000000ULL, 43U);
    assert(g_bos[h4].freed);

    // 32-slot LRU eviction stress (100 unique surfaces) -> bounded active BOs & zero VA leaks!
    for (uint32_t i = 0; i < 100; ++i) {
        a530::Buffer bx{}; uint64_t hx = 0;
        assert(nm_gpu_import_bo(tr, 0x20000000ULL + (uint64_t)i * 0x1000000ULL, 0x920000ULL /* 9.1 MiB */, 100U + i, true, bx, hx));
        assert(bx.va >= G282_VA_POOL_BASE && bx.va + bx.bytes <= G282_VA_POOL_BASE + ((uint64_t)G282_VA_POOL_PAGES << 12));
    }
    // Verify at most 32 live BOs remain and invalidate all of them
    uint32_t live = 0;
    for (auto &kv : g_bos) if (!kv.second.freed) ++live;
    assert(live == 32U);
    for (uint32_t i = 0; i < 100; ++i) nm_gpu_invalidate_import(&tr, 0, 100U + i);
    live = 0;
    for (auto &kv : g_bos) if (!kv.second.freed) ++live;
    assert(live == 0U);

    // 2. Test zero-copy nm_gpu_clear path
    alignas(4096) static uint32_t ctrl_mem[a530::ControlBytes / 4];
    alignas(4096) static uint32_t tgt_mem[4096];
    alignas(4096) static uint8_t zc_surf[128 * 256 * 4];
    tr.hw_ready = true;
    tr.fill_ready = true;
    tr.queue_id = 1;
    uint64_t ctrl_va = g282_va_alloc_nolock(a530::ControlBytes);
    uint64_t tgt_va  = g282_va_alloc_nolock(sizeof(tgt_mem));
    assert(ctrl_va && tgt_va);
    tr.control = {9001ULL, {ctrl_va, a530::ControlBytes}, ctrl_mem, 1};
    tr.target  = {9002ULL, {tgt_va, sizeof(tgt_mem)}, tgt_mem, 2};
    g_bos[9001ULL] = {0, a530::ControlBytes, ctrl_va, 1, false};
    g_bos[9002ULL] = {0, sizeof(tgt_mem), tgt_va, 3, false};
    g_stamp_ptr = tgt_mem;
    nm::Image zimg{zc_surf, sizeof(zc_surf), 128 * 4, 128, 256, 80, 999U};
    uint32_t syncs_before = g_sync_calls;
    assert(nm_gpu_clear(tr, zimg, 0xff112233U));
    // Expect pre-sync dst + control + stamp + post-stamp + post-sync dst = 5 sync calls
    assert(g_sync_calls == syncs_before + 5U);
    nm_gpu_invalidate_import(&tr, 0, 999U);

    // 2b. Test nm_gpu_close cleans up all remaining imported handles
    (void)nm_gpu_init;
    a530::Buffer bclose{}; uint64_t hclose = 0;
    assert(nm_gpu_import_bo(tr, 0x30000000ULL, 0x4000ULL, 777U, true, bclose, hclose));
    assert(!g_bos[hclose].freed);
    nm_gpu_close(tr);
    assert(g_bos[hclose].freed && tr.connect == 0);
    assert(g_bos[9001ULL].freed && g_bos[9002ULL].freed);

    // 3. Verify all bitmap bits are cleanly 0 after freeing everything!
    for (size_t i = 0; i < sizeof(g282_va_bits) / sizeof(g282_va_bits[0]); ++i) {
        assert(g282_va_bits[i] == 0ULL);
    }

    // 4. Stress-test KMD IOVA bitmap allocator over 2,000 randomized alloc/free cycles
    struct LiveAlloc { uint64_t va; uint64_t bytes; };
    std::vector<LiveAlloc> active;
    uint32_t rng = 0x12345678U;
    auto next_rng = [&]() { rng = rng * 1664525U + 1013904223U; return rng; };
    for (int step = 0; step < 2000; ++step) {
        if (active.size() < 40 && (active.empty() || (next_rng() & 1U))) {
            uint64_t sz = ((next_rng() % 2400U) + 1U) * 4096ULL; // up to ~9.4 MiB
            uint64_t va = g282_va_alloc_nolock(sz);
            assert(va != 0ULL);
            for (const auto &a : active) {
                assert(va + sz <= a.va || a.va + a.bytes <= va); // strictly disjoint!
            }
            active.push_back({va, sz});
        } else {
            size_t idx = next_rng() % active.size();
            g282_va_free_nolock(active[idx].va, active[idx].bytes);
            active.erase(active.begin() + (ptrdiff_t)idx);
        }
    }
    for (const auto &a : active) g282_va_free_nolock(a.va, a.bytes);
    for (size_t i = 0; i < sizeof(g282_va_bits) / sizeof(g282_va_bits[0]); ++i) {
        assert(g282_va_bits[i] == 0ULL);
    }
    puts("PASS nm_gpu_import_bo (RO->RW, surface_id, deferred/immediate invalidation, LRU), zero-copy nm_gpu_clear, and KMD IOVA bitmap (2000 cycles)");
    return 0;
}
