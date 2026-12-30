/*
 * Stage 192 / V283 — UniXNU/NativeMetal for Adreno 530v3 (MSM8996, chip_id=0x05030004)
 * iOS 16.5 (20F66) arm64 Metal plugin bundle (/System/Library/Extensions/NativeAdrenoMetal.bundle).
 *
 * Strictly zero metal2vulkan / Vulkan / Turnip / libLLVM:
 * Talks directly to V282 G0345DAdreno530UserClient via NativeAdrenoABI v2 (0x4147 'AG').
 */

#include "ios165_metal_abi.h"
#include "nm_quad.hpp"
#include "nm_a530.hpp"
#include "nm_a530_compute.hpp"

/* ---- Minimal NSObject / NSString / _MTLDevice ObjC declarations (linked from system .tbds) ---- */
@interface NSObject {
    Class isa;
}
+ (instancetype)alloc;
+ (Class)class;
- (instancetype)init;
- (instancetype)retain;
- (oneway void)release;
- (instancetype)autorelease;
- (void)dealloc;
- (BOOL)respondsToSelector:(SEL)aSelector;
+ (BOOL)resolveInstanceMethod:(SEL)sel;
@end

@interface NSString : NSObject
+ (instancetype)stringWithUTF8String:(const char *)cString;
- (const char *)UTF8String;
- (NSUInteger)length;
@end

@interface NSArray : NSObject
+ (instancetype)array;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
@end

@interface NSMutableDictionary : NSObject
+ (instancetype)dictionary;
@end

@interface NSData : NSObject
- (const void *)bytes;
- (NSUInteger)length;
@end

@interface _MTLDevice : NSObject
- (instancetype)init;
@end

/* ---- NativeAdrenoABI v2 transport ---- */
struct NmGpuBo {
    uint64_t handle;
    a530::Buffer mapping;
    volatile uint32_t *cpu;
    uint32_t token;
};

struct NmGpuImportEntry {
    uint64_t cpu_addr;
    uint64_t bytes;
    uint64_t handle;
    uint64_t iova;
    uint32_t last_use;
    uint32_t surface_id;
    bool writable;
    bool stale;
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

static void nm_send_note(io_connect_t conn, uint32_t kind, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3) {
    if (!conn) return;
    NmAbiNote note;
    memset(&note, 0, sizeof(note));
    note.kind = kind;
    note.count = 4U;
    note.words[0] = w0;
    note.words[1] = w1;
    note.words[2] = w2;
    note.words[3] = w3;
    size_t outSz = 0;
    IOConnectCallStructMethod(conn, NATIVE_ADRENO_METHOD_NOTE, &note, sizeof(note), NULL, &outSz);
}

extern "C" uint64_t mach_absolute_time(void);
static uint32_t nm_slow_reports;
static void nm_record_draw(io_connect_t conn,uint64_t start,unsigned shape,unsigned source,
                           unsigned flags) {
    const uint64_t elapsed=mach_absolute_time()-start;
    if (elapsed<192000ULL || !conn) return;
    const uint32_t n=__atomic_add_fetch(&nm_slow_reports,1U,__ATOMIC_RELAXED);
    if (n<=140U || (n%120U)==0U)
        nm_send_note(conn,0x55544d45U /* UTME */,shape,source,flags,(uint32_t)elapsed);
}
#include "nm_a530_transport.inc"
#include "nm_a530_rect.inc"

/* ---- Forward declarations of Metal object classes ---- */
@class NativeAdrenoMetalDevice;
@class NMA530Buffer;
@class NMA530Texture;
@class NMA530CommandQueue;
@class NMA530CommandBuffer;
@class NMA530RenderEncoder;
@class NMA530BlitEncoder;
@class NMA530ComputeEncoder;
@class NMA530Library;
@class NMA530Function;
@class NMA530PipelineState;
@class NMA530SamplerState;
@class NMA530DepthStencilState;
@class NMA530Event;
@class NMA530Fence;
@class NMA530Heap;

static io_connect_t g_nm_last_conn = 0;
static uint32_t g_nm_sel_log_count = 0;
static uint32_t g_nm_fam_log_count = 0;
static bool g_nm_sig_installed = false;
static void nm_invalidate_device_import(NativeAdrenoMetalDevice *dev, uint64_t addr, uint32_t surface_id);

extern "C" {
struct nm_sigaction {
    void (*sa_sigaction)(int, void *, void *);
    uint32_t sa_mask;
    int32_t sa_flags;
};
struct nm_dl_info {
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
};
int sigaction(int sig, const struct nm_sigaction *act, struct nm_sigaction *oact);
int dladdr(const void *addr, struct nm_dl_info *info);
void *dlopen(const char *path, int mode);
void *_Block_copy(const void *block);
void _Block_release(const void *block);
IMP method_getImplementation(Method m);
IMP class_replaceMethod(Class cls, SEL name, IMP imp, const char *types);
}

static id (*g_orig_hdr_init)(id, SEL) = NULL;
static id (*g_orig_hdr_init_cfg)(id, SEL, id) = NULL;
static id (*g_orig_hdr_init_dev_cfg)(id, SEL, id, id) = NULL;
static int64_t g_hdr_stubbed = 0;

static id nm_hdr_init(id self, SEL cmd) {
    if (self) objc_retain(self);
    id r = g_orig_hdr_init ? g_orig_hdr_init(self, cmd) : nil;
    if (!r) {
        if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x48445246U /* 'HDRF' */, 1U, 0U, 0U, 0U);
        g_hdr_stubbed = 1;
        return self;
    }
    if (self) objc_release(self);
    return r;
}

static id nm_hdr_init_cfg(id self, SEL cmd, id cfg) {
    if (self) objc_retain(self);
    id r = g_orig_hdr_init_cfg ? g_orig_hdr_init_cfg(self, cmd, cfg) : nil;
    if (!r) {
        if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x48445246U /* 'HDRF' */, 2U, 0U, 0U, 0U);
        g_hdr_stubbed = 1;
        return self;
    }
    if (self) objc_release(self);
    return r;
}

static id nm_hdr_init_dev_cfg(id self, SEL cmd, id dev, id cfg) {
    if (self) objc_retain(self);
    id r = g_orig_hdr_init_dev_cfg ? g_orig_hdr_init_dev_cfg(self, cmd, dev, cfg) : nil;
    if (!r) {
        if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x48445246U /* 'HDRF' */, 3U, 0U, 0U, 0U);
        g_hdr_stubbed = 1;
        return self;
    }
    if (self) objc_release(self);
    return r;
}

static void nm_patch_hdr_processor(Class hc) {
    if (!hc || g_orig_hdr_init || g_orig_hdr_init_cfg || g_orig_hdr_init_dev_cfg) return;
    SEL s0 = sel_registerName("init");
    SEL s1 = sel_registerName("initWithConfig:");
    SEL s2 = sel_registerName("initWithDevice:config:");
    Method m0 = class_getInstanceMethod(hc, s0);
    Method m1 = class_getInstanceMethod(hc, s1);
    Method m2 = class_getInstanceMethod(hc, s2);
    if (m0) {
        g_orig_hdr_init = (id (*)(id, SEL))method_getImplementation(m0);
        class_replaceMethod(hc, s0, (IMP)nm_hdr_init, method_getTypeEncoding(m0));
    }
    if (m1) {
        g_orig_hdr_init_cfg = (id (*)(id, SEL, id))method_getImplementation(m1);
        class_replaceMethod(hc, s1, (IMP)nm_hdr_init_cfg, method_getTypeEncoding(m1));
    }
    if (m2) {
        g_orig_hdr_init_dev_cfg = (id (*)(id, SEL, id, id))method_getImplementation(m2);
        class_replaceMethod(hc, s2, (IMP)nm_hdr_init_dev_cfg, method_getTypeEncoding(m2));
    }
    if (g_nm_last_conn) {
        nm_send_note(g_nm_last_conn, 0x4844524dU /* 'HDRM' */,
                     m0 ? 1U : 0U, m1 ? 1U : 0U, m2 ? 1U : 0U, 0U);
    }
}

static void nm_pack_str16(const char *s, uint32_t w[4]) {
    w[0] = w[1] = w[2] = w[3] = 0U;
    if (!s) return;
    for (int i = 0; i < 16 && s[i]; i++) {
        w[i / 4] |= ((uint32_t)(uint8_t)s[i]) << ((i % 4) * 8);
    }
}

static void nm_sig_handler(int sig, void *si_ptr, void *uc_ptr) {
    struct nm_sigaction dfl;
    memset(&dfl, 0, sizeof(dfl));
    sigaction(sig, &dfl, NULL);

    if (g_nm_last_conn) {
        uint64_t fault_addr = si_ptr ? *(uint64_t *)((uint8_t *)si_ptr + 24) : 0ULL;
        uint64_t pc = 0ULL, lr = 0ULL, x0 = 0ULL, x1 = 0ULL;
        uint32_t esr = 0U;
        if (uc_ptr) {
            uint8_t *mc = *(uint8_t **)((uint8_t *)uc_ptr + 48);
            if (mc) {
                esr = *(uint32_t *)(mc + 8);
                x0  = *(uint64_t *)(mc + 16);
                x1  = *(uint64_t *)(mc + 24);
                lr  = *(uint64_t *)(mc + 256);
                pc  = *(uint64_t *)(mc + 272);
            }
        }
        nm_send_note(g_nm_last_conn, 0x53454730U /* 'SEG0' */,
                     (uint32_t)(pc & 0xFFFFFFFFULL), (uint32_t)(pc >> 32),
                     (uint32_t)(lr & 0xFFFFFFFFULL), (uint32_t)(lr >> 32));
        struct nm_dl_info di;
        memset(&di, 0, sizeof(di));
        uint32_t sym_off = 0U;
        if (pc && dladdr((const void *)(uintptr_t)pc, &di) && di.dli_saddr) {
            sym_off = (uint32_t)(pc - (uint64_t)(uintptr_t)di.dli_saddr);
        }
        nm_send_note(g_nm_last_conn, 0x53454731U /* 'SEG1' */,
                     (uint32_t)(fault_addr & 0xFFFFFFFFULL), (uint32_t)(fault_addr >> 32),
                     sym_off, ((uint32_t)sig << 24) | (esr & 0x00FFFFFFU));
        uint32_t w[4];
        nm_pack_str16(di.dli_sname, w);
        nm_send_note(g_nm_last_conn, 0x53454732U /* 'SEG2' */, w[0], w[1], w[2], w[3]);
        const char *bn = di.dli_fname;
        if (bn) {
            for (const char *p = bn; *p; p++) {
                if (*p == '/') bn = p + 1;
            }
        }
        nm_pack_str16(bn, w);
        nm_send_note(g_nm_last_conn, 0x53454733U /* 'SEG3' */, w[0], w[1], w[2], w[3]);

        /* Caller (LR) symbolization + x0/x1 registers + selector name */
        struct nm_dl_info ldi;
        memset(&ldi, 0, sizeof(ldi));
        uint32_t lr_off = 0U;
        if (lr && dladdr((const void *)(uintptr_t)lr, &ldi) && ldi.dli_saddr) {
            lr_off = (uint32_t)(lr - (uint64_t)(uintptr_t)ldi.dli_saddr);
        }
        nm_pack_str16(ldi.dli_sname, w);
        nm_send_note(g_nm_last_conn, 0x53454734U /* 'SEG4' */, w[0], w[1], w[2], w[3]);
        const char *lbn = ldi.dli_fname;
        if (lbn) {
            for (const char *p = lbn; *p; p++) {
                if (*p == '/') lbn = p + 1;
            }
        }
        nm_pack_str16(lbn, w);
        nm_send_note(g_nm_last_conn, 0x53454735U /* 'SEG5' */, w[0], w[1], w[2], w[3]);
        nm_send_note(g_nm_last_conn, 0x53454736U /* 'SEG6' */,
                     (uint32_t)(x0 & 0xFFFFFFFFULL), (uint32_t)(x0 >> 32),
                     (uint32_t)(x1 & 0xFFFFFFFFULL), (uint32_t)(x1 >> 32));
        if (ldi.dli_sname) {
            int sl = 0;
            while (ldi.dli_sname[sl] && sl < 16) sl++;
            if (sl == 16 && ldi.dli_sname[16]) {
                uint32_t w2[4];
                nm_pack_str16(ldi.dli_sname + 16, w2);
                nm_send_note(g_nm_last_conn, 0x53454737U /* 'SEG7' */, w2[0], w2[1], w2[2], w2[3]);
            }
        }
        if (x1 > 0x100000000ULL) {
            const char *sn = sel_getName((SEL)(uintptr_t)x1);
            nm_pack_str16(sn, w);
            nm_send_note(g_nm_last_conn, 0x53454738U /* 'SEG8' */, w[0], w[1], w[2], w[3]);
            nm_send_note(g_nm_last_conn, 0x53454739U /* 'SEG9' */, lr_off, 0U, 0U, 0U);
        }
        if (x0 > 0x100000000ULL && (x0 & 7ULL) == 0ULL) {
            uint64_t q0 = *(uint64_t *)(uintptr_t)x0;
            uint64_t q1 = *(uint64_t *)(uintptr_t)(x0 + 8);
            nm_send_note(g_nm_last_conn, 0x53454741U /* 'SEGA' */,
                         (uint32_t)(q0 & 0xFFFFFFFFULL), (uint32_t)(q0 >> 32),
                         (uint32_t)(q1 & 0xFFFFFFFFULL), (uint32_t)(q1 >> 32));
        }
        /* Walk up to 8 arm64 FP frames to pinpoint abort() / SIGABRT caller */
        if (uc_ptr) {
            uint8_t *mc = *(uint8_t **)((uint8_t *)uc_ptr + 48);
            uint64_t fp = mc ? *(uint64_t *)(mc + 248) : 0ULL;
            for (uint32_t i = 0; i < 8U && fp > 0x100000000ULL && (fp & 15ULL) == 0ULL; i++) {
                uint64_t next_fp = *(uint64_t *)(uintptr_t)fp;
                uint64_t ret = *(uint64_t *)(uintptr_t)(fp + 8);
                if (!ret) break;
                struct nm_dl_info bdi;
                memset(&bdi, 0, sizeof(bdi));
                uint32_t boff = 0U;
                if (dladdr((const void *)(uintptr_t)ret, &bdi) && bdi.dli_saddr) {
                    boff = (uint32_t)(ret - (uint64_t)(uintptr_t)bdi.dli_saddr);
                }
                const char *bbn = bdi.dli_fname;
                if (bbn) {
                    for (const char *p = bbn; *p; p++) {
                        if (*p == '/') bbn = p + 1;
                    }
                }
                uint32_t bw[4];
                nm_pack_str16(bbn, bw);
                nm_send_note(g_nm_last_conn, 0x42543030U + i /* 'BT00'+i lib */, bw[0], bw[1], bw[2], bw[3]);
                nm_pack_str16(bdi.dli_sname, bw);
                nm_send_note(g_nm_last_conn, 0x42543130U + i /* 'BT10'+i sym */, bw[0], bw[1], bw[2], bw[3]);
                nm_send_note(g_nm_last_conn, 0x42543230U + i /* 'BT20'+i pc/off */,
                             (uint32_t)(ret & 0xFFFFFFFFULL), (uint32_t)(ret >> 32), boff, i);
                if (next_fp <= fp || (next_fp - fp) > 0x100000ULL) break;
                fp = next_fp;
            }
        }
    }
}

static void nm_install_sig_handler(void) {
    if (g_nm_sig_installed) return;
    g_nm_sig_installed = true;
    struct nm_sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = nm_sig_handler;
    sa.sa_flags = 0x0040 | 0x0010; /* SA_SIGINFO | SA_NODEFER */
    sigaction(11 /* SIGSEGV */, &sa, NULL);
    sigaction(10 /* SIGBUS  */, &sa, NULL);
    sigaction(6  /* SIGABRT */, &sa, NULL);
}

static uint64_t nm_zero_stub(id self __attribute__((unused)), SEL _cmd __attribute__((unused))) {
    return 0ULL;
}

static BOOL nm_resolve_stub(Class cls, SEL sel) {
    if (g_nm_last_conn && g_nm_sel_log_count < 48U) {
        const char *sn = sel ? sel_getName(sel) : "";
        uint32_t w[4];
        nm_pack_str16(sn, w);
        uint32_t idx = g_nm_sel_log_count++;
        nm_send_note(g_nm_last_conn, 0x53454C00U | idx, w[0], w[1], w[2], w[3]);
        const char *cn = cls ? class_getName(cls) : "";
        nm_pack_str16(cn, w);
        nm_send_note(g_nm_last_conn, 0x434C5300U | idx, w[0], w[1], w[2], w[3]);
    }
    /* Safe catch-all for private iOS 16.5 Metal SPI selectors so backboardd never throws unrecognized selector */
    class_addMethod(cls, sel, (IMP)(void *)nm_zero_stub, "Q16@0:8");
    return YES;
}

/* =========================================================================
 * NMA530Buffer
 * ========================================================================= */
@interface NMA530Buffer : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    void *_ptr;
    NSUInteger _length;
    bool _ownsMemory;
    NSString *_label;
    NSUInteger _storageMode;
    NSUInteger _cpuCacheMode;
    uint64_t _gpuAddress;
}
@end

@implementation NMA530Buffer
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (void *)contents { return _ptr; }
- (NSUInteger)length { return _length; }
- (NSUInteger)allocatedSize { return _length; }
- (NSUInteger)storageMode { return _storageMode; }
- (NSUInteger)cpuCacheMode { return _cpuCacheMode; }
- (NSUInteger)hazardTrackingMode { return 0; }
- (NSUInteger)resourceOptions { return (_storageMode << 4) | _cpuCacheMode; }
- (uint64_t)gpuAddress { return _gpuAddress; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (void)didModifyRange:(MTLRegion)r { (void)r; }
- (NSUInteger)setPurgeableState:(NSUInteger)s { return s == 1 ? 2 : s; }
- (void)dealloc {
    if (_ownsMemory && _ptr) {
        nm_invalidate_device_import(_device, (uint64_t)(uintptr_t)_ptr, 0U);
        free(_ptr);
    }
    if (_label) [_label release];
    [super dealloc];
}
@end

/* =========================================================================
 * NMA530Texture (supports IOSurfaceRef zero-copy backing for CARenderServer!)
 * ========================================================================= */
@interface NMA530Texture : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    IOSurfaceRef _surface;
    void *_cpuPixels;
    size_t _capacity;
    NMA530Texture *_owner;
    NSUInteger _width;
    NSUInteger _height;
    NSUInteger _depth;
    NSUInteger _pixelFormat;
    NSUInteger _textureType;
    NSUInteger _mipmapLevelCount;
    NSUInteger _sampleCount;
    NSUInteger _arrayLength;
    NSUInteger _usage;
    NSUInteger _storageMode;
    NSUInteger _bytesPerRow;
    NSUInteger _bpp;
    uint32_t _surfaceId;
    uint64_t _lastImportAddr;
    NSString *_label;
}
- (void *)lockBaseAddress:(NSUInteger *)outBpr;
- (void)unlockBaseAddress;
@end

static NSUInteger nm_bpp_for_format(NSUInteger fmt) {
    switch (fmt) {
        case 1: case 10: case 11: case 12: case 13: case 14: return 1; /* R8/A8 */
        case 20: case 22: case 23: case 24: case 25: case 30: case 40: case 41: case 42: case 43: return 2; /* R16/RG8/B5G6R5 */
        case 110: case 112: case 113: case 114: case 115: return 8; /* RGBA16 */
        case 120: case 123: case 124: case 125: return 16; /* RGBA32 */
        default: return 4; /* BGRA8Unorm(80), RGBA8Unorm(70), RGB10A2, D32F, etc. */
    }
}

@implementation NMA530Texture
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (IOSurfaceRef)iosurface { return _surface; }
- (NSUInteger)iosurfacePlane { return 0; }
- (NSUInteger)width { return _width ? _width : 1; }
- (NSUInteger)height { return _height ? _height : 1; }
- (NSUInteger)depth { return _depth ? _depth : 1; }
- (NSUInteger)pixelFormat { return _pixelFormat ? _pixelFormat : 80; }
- (NSUInteger)textureType { return _textureType ? _textureType : 2; }
- (NSUInteger)mipmapLevelCount { return _mipmapLevelCount ? _mipmapLevelCount : 1; }
- (NSUInteger)sampleCount { return _sampleCount ? _sampleCount : 1; }
- (NSUInteger)arrayLength { return _arrayLength ? _arrayLength : 1; }
- (NSUInteger)usage { return _usage; }
- (NSUInteger)storageMode { return _storageMode; }
- (NSUInteger)cpuCacheMode { return 0; }
- (NSUInteger)hazardTrackingMode { return 0; }
- (NSUInteger)bufferBytesPerRow { return _bytesPerRow; }
- (NSUInteger)allocatedSize { return _capacity; }
- (BOOL)isFramebufferOnly { return NO; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (NSUInteger)setPurgeableState:(NSUInteger)s { return s == 1 ? 2 : s; }

- (void *)lockBaseAddress:(NSUInteger *)outBpr {
    if (outBpr) *outBpr = 0;
    if (!_bytesPerRow || !_capacity) return NULL;
    if (_surface && IOSurfaceLock(_surface, 0, NULL) != 0) return NULL;
    void *base = _surface ? IOSurfaceGetBaseAddress(_surface) : _cpuPixels;
    if (!base) {
        if (_surface) IOSurfaceUnlock(_surface, 0, NULL);
        return NULL;
    }
    _lastImportAddr = (uint64_t)(uintptr_t)base;
    if (outBpr) *outBpr = _bytesPerRow;
    return base;
}

- (void)unlockBaseAddress {
    if (_surface) IOSurfaceUnlock(_surface, 0, NULL);
}

- (void)replaceRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level slice:(NSUInteger)slice
            withBytes:(const void *)pixelBytes bytesPerRow:(NSUInteger)bytesPerRow bytesPerImage:(NSUInteger)bytesPerImage {
    if (!pixelBytes || level || slice || region.origin.z || region.size.depth != 1 ||
        !nm::region(_width,_height,region.origin.x,region.origin.y,region.size.width,region.size.height) ||
        !nm::transfer(region.size.width,region.size.height,_bpp,bytesPerRow,bytesPerImage)) return;
    NSUInteger dstBpr = 0;
    uint8_t *dst = (uint8_t *)[self lockBaseAddress:&dstBpr];
    if (dst && dstBpr) {
        NSUInteger bpp = _bpp ? _bpp : 4;
        NSUInteger rowBytes = region.size.width * bpp;
        for (NSUInteger y = 0; y < region.size.height && (region.origin.y + y) < _height; y++) {
            uint8_t *drow = dst + (region.origin.y + y) * dstBpr + region.origin.x * bpp;
            const uint8_t *srow = (const uint8_t *)pixelBytes + y * bytesPerRow;
            if (_surface) nm::copy_bytes_scalar(drow, srow, rowBytes);
            else memcpy(drow, srow, rowBytes);
        }
    }
    if (dst) [self unlockBaseAddress];
}

- (void)replaceRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level
            withBytes:(const void *)pixelBytes bytesPerRow:(NSUInteger)bytesPerRow {
    [self replaceRegion:region mipmapLevel:level slice:0 withBytes:pixelBytes bytesPerRow:bytesPerRow bytesPerImage:0];
}

- (void)getBytes:(void *)pixelBytes bytesPerRow:(NSUInteger)bytesPerRow bytesPerImage:(NSUInteger)bytesPerImage
      fromRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level slice:(NSUInteger)slice {
    if (!pixelBytes || level || slice || region.origin.z || region.size.depth != 1 ||
        !nm::region(_width,_height,region.origin.x,region.origin.y,region.size.width,region.size.height) ||
        !nm::transfer(region.size.width,region.size.height,_bpp,bytesPerRow,bytesPerImage)) return;
    NSUInteger srcBpr = 0;
    uint8_t *src = (uint8_t *)[self lockBaseAddress:&srcBpr];
    if (src && srcBpr) {
        NSUInteger bpp = _bpp ? _bpp : 4;
        NSUInteger rowBytes = region.size.width * bpp;
        for (NSUInteger y = 0; y < region.size.height && (region.origin.y + y) < _height; y++) {
            const uint8_t *srow = src + (region.origin.y + y) * srcBpr + region.origin.x * bpp;
            uint8_t *drow = (uint8_t *)pixelBytes + y * bytesPerRow;
            if (_surface) nm::copy_bytes_scalar(drow, srow, rowBytes);
            else memcpy(drow, srow, rowBytes);
        }
    }
    if (src) [self unlockBaseAddress];
}

- (void)getBytes:(void *)pixelBytes bytesPerRow:(NSUInteger)bytesPerRow
      fromRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level {
    [self getBytes:pixelBytes bytesPerRow:bytesPerRow bytesPerImage:0 fromRegion:region mipmapLevel:level slice:0];
}

- (id)newTextureViewWithPixelFormat:(NSUInteger)pixelFormat {
    NMA530Texture *v = [[NMA530Texture alloc] init];
    v->_device = _device;
    v->_surface = _surface ? (IOSurfaceRef)CFRetain(_surface) : NULL;
    v->_owner = [self retain];
    v->_cpuPixels = _cpuPixels;
    v->_capacity = _capacity;
    v->_width = _width; v->_height = _height; v->_depth = _depth;
    v->_pixelFormat = pixelFormat; v->_textureType = _textureType;
    v->_mipmapLevelCount = _mipmapLevelCount; v->_sampleCount = _sampleCount;
    v->_arrayLength = _arrayLength; v->_usage = _usage;
    v->_bytesPerRow = _bytesPerRow; v->_bpp = nm_bpp_for_format(pixelFormat);
    v->_surfaceId = _surfaceId;
    if (v->_bpp != _bpp) v->_bytesPerRow = 0;
    return v;
}

- (id)newTextureViewWithPixelFormat:(NSUInteger)pixelFormat textureType:(NSUInteger)textureType
                             levels:(MTLOrigin)levelRange slices:(MTLOrigin)sliceRange {
    (void)levelRange; (void)sliceRange;
    NMA530Texture *v = (NMA530Texture *)[self newTextureViewWithPixelFormat:pixelFormat];
    v->_textureType = textureType;
    return v;
}

- (void)dealloc {
    if (!_owner) {
        uint64_t addr = _lastImportAddr ? _lastImportAddr : (uint64_t)(uintptr_t)_cpuPixels;
        if (addr || _surfaceId) nm_invalidate_device_import(_device, addr, _surfaceId);
    }
    if (_surface) CFRelease(_surface);
    if (_owner) [_owner release];
    else if (_cpuPixels) free(_cpuPixels);
    if (_label) [_label release];
    [super dealloc];
}
@end

/* =========================================================================
 * Lightweight Metal state / shader / sync objects
 * ========================================================================= */
@interface NMA530Function : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSString *_name;
    NSUInteger _functionType;
}
@end
@implementation NMA530Function
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)name { return _name; }
- (void)setLabel:(NSString *)l { (void)l; }
- (NSUInteger)functionType { return _functionType; }
- (NSArray *)vertexAttributes { return [NSArray array]; }
- (NSArray *)stageInputAttributes { return [NSArray array]; }
- (NSMutableDictionary *)functionConstantsDictionary { return [NSMutableDictionary dictionary]; }
- (void)dealloc { if (_name) [_name release]; [super dealloc]; }
@end

@interface NMA530Library : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSString *_label;
}
@end
static uint32_t g_nm_fn_log_count = 0U;
static uint32_t g_nm_ftex_log_count = 0U;
static uint32_t g_nm_tx3p_log_count = 0U;
static uint32_t g_nm_tx3a_log_count = 0U;
static uint32_t g_nm_clr_log_count = 0U;

@implementation NMA530Library
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (NSArray *)functionNames { return [NSArray array]; }
- (id)newFunctionWithName:(NSString *)name {
    NMA530Function *f = [[NMA530Function alloc] init];
    f->_device = _device;
    f->_name = name ? [name retain] : nil;
    f->_functionType = 2;
    if (g_nm_last_conn && name && g_nm_fn_log_count < 32U) {
        const char *cs = [name UTF8String];
        uint32_t w[4];
        nm_pack_str16(cs, w);
        nm_send_note(g_nm_last_conn, 0x464e3030U + g_nm_fn_log_count, w[0], w[1], w[2], w[3]);
        g_nm_fn_log_count++;
    }
    return f;
}
- (id)newFunctionWithName:(NSString *)name constantValues:(id)cv error:(id *)err {
    (void)cv; if (err) *err = nil;
    return [self newFunctionWithName:name];
}
- (void)newFunctionWithName:(NSString *)name constantValues:(id)cv completionHandler:(void (^)(id, id))handler {
    id f = [self newFunctionWithName:name constantValues:cv error:NULL];
    if (handler) handler(f, nil);
    [f release];
}
- (id)newFunctionWithDescriptor:(id)desc error:(id *)err {
    if (err) *err = nil;
    NSString *nm = nil;
    if (desc) {
        typedef id (*MsgId)(id, SEL);
        nm = (NSString *)((MsgId)objc_msgSend)(desc, sel_registerName("name"));
    }
    return [self newFunctionWithName:nm];
}
- (void)newFunctionWithDescriptor:(id)desc completionHandler:(void (^)(id, id))handler {
    id f = [self newFunctionWithDescriptor:desc error:NULL];
    if (handler) handler(f, nil);
    [f release];
}
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

@interface NMA530PipelineState : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSString *_fragment;
    NSUInteger _writeMask;
    uint32_t _blend;
    bool _solid;
    nm::Filter _filter;
    NSString *_label;
}
@end
@implementation NMA530PipelineState
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (NSUInteger)maxTotalThreadsPerThreadgroup { return 512; }
- (NSUInteger)threadExecutionWidth { return 64; }
- (NSUInteger)staticThreadgroupMemoryLength { return 0; }
- (NSUInteger)tileWidth { return 32; }
- (NSUInteger)tileHeight { return 32; }
- (NSUInteger)imageblockSampleLength { return 0; }
- (BOOL)supportIndirectCommandBuffers { return NO; }
- (void)dealloc { if (_fragment) [_fragment release]; if (_label) [_label release]; [super dealloc]; }
@end

@interface NMA530SamplerState : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSString *_label;
}
@end
@implementation NMA530SamplerState
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

@interface NMA530DepthStencilState : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSString *_label;
}
@end
@implementation NMA530DepthStencilState
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

@interface NMA530Event : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    uint64_t _signaledValue;
    NSString *_label;
}
@end
@implementation NMA530Event
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (uint64_t)signaledValue { return _signaledValue; }
- (void)setSignaledValue:(uint64_t)v { _signaledValue = v; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (void)notifyListener:(id)listener atValue:(uint64_t)value block:(void (^)(id, uint64_t))block {
    (void)listener;
    if (block) block(self, value);
}
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

@interface NMA530Fence : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSString *_label;
}
@end
@implementation NMA530Fence
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

@interface NMA530Heap : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSUInteger _size;
    NSString *_label;
}
@end
@implementation NMA530Heap
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSUInteger)size { return _size; }
- (NSUInteger)usedSize { return 0; }
- (NSUInteger)currentAllocatedSize { return _size; }
- (NSUInteger)storageMode { return 0; }
- (NSUInteger)cpuCacheMode { return 0; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (NSUInteger)setPurgeableState:(NSUInteger)s { return s == 1 ? 2 : s; }
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

/* =========================================================================
 * Encoders & CommandBuffer & CommandQueue
 * ========================================================================= */
@interface NMA530RenderEncoder : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NMA530CommandBuffer *_cb;
    NmGpuTransport *_gpu;
    NMA530Texture *_color0;
    NMA530Texture *_fragTex0;
    NMA530Texture *_fragTex3;
    NMA530PipelineState *_pipeline;
    MTLScissorRect _scissor;
    bool _hasScissor;
    bool _bound3;
    MTLViewport _vp;
    NMA530Buffer *_fbuff[12];
    NSUInteger _foff[12];
    NMA530Buffer *_vbuf[4];
    NSUInteger _voff[4];
    uint8_t _vbyt[4][64];
    uint32_t _vblen[4];
    uint32_t _fragTexMask;
    uint32_t _drawCount;
    NSString *_label;
}
@end

static uint32_t g_nm_draw_log_count = 0U;
static uint32_t g_nm_vb_log_count = 0U;
static uint32_t g_nm_batch_log_count = 0U;
static uint32_t g_nm_layer_log_count = 0U;
static uint32_t g_nm_effect_log_count = 0U;

static bool nm_has_prefix(const char *s, const char *prefix) {
    if (!s) return false;
    while (*prefix) if (*s++ != *prefix++) return false;
    return true;
}

static nm::Bytes nm_bytes(NMA530Buffer *b) {
    return b ? nm::Bytes{(const uint8_t *)b->_ptr,b->_length} : nm::Bytes{};
}

static nm::Image nm_image(NMA530Texture *t, void *base, size_t pitch) {
    return {(uint8_t *)base,t->_capacity,pitch,t->_width,t->_height,t->_pixelFormat,t->_surfaceId};
}

struct NmMapping {
    NMA530Texture *texture;
    nm::Image image;
    explicit NmMapping(NMA530Texture *t) : texture(t), image{} {
        if (!t) return;
        size_t pitch=0;
        void *base=[t lockBaseAddress:&pitch];
        image=nm_image(t,base,pitch);
    }
    NmMapping(const NmMapping &) = delete;
    NmMapping &operator=(const NmMapping &) = delete;
    ~NmMapping() { if (image.data) [texture unlockBaseAddress]; }
};

static uint32_t nm_pair(uint32_t x, uint32_t y) {
    return (x << 16) | (y & 0xffffU);
}

static void nm_log_texture(NMA530Texture *src, NMA530Texture *dst, const nm::Image &s,
                           const nm::Image &d, const nm::Quad &q) {
    if (!g_nm_last_conn || !src || !dst->_surface || s.alpha() || !q.pixels.written ||
        g_nm_tx3p_log_count>=24U) return;
    ++g_nm_tx3p_log_count;
    if (g_nm_tx3a_log_count<16U) {
        ++g_nm_tx3a_log_count;
        nm_send_note(g_nm_last_conn,0x54583341U /* TX3A */,
                     src->_surface ? (uint32_t)s.capacity : 0U,(uint32_t)d.capacity,
                     nm_pair((uint32_t)IOSurfaceGetBytesPerElement(dst->_surface),
                             src->_surface ? (uint32_t)IOSurfaceGetBytesPerElement(src->_surface) : 0U),
                     nm_pair((uint32_t)IOSurfaceGetBytesPerRow(dst->_surface),
                             src->_surface ? (uint32_t)IOSurfaceGetBytesPerRow(src->_surface) : (uint32_t)s.pitch));
    }
    const nm::Bounds &b=q.box;
    nm_send_note(g_nm_last_conn,0x54583351U /* TX3Q */,nm_pair(b.left,b.top),
                 nm_pair(b.right-b.left,b.bottom-b.top),q.pixels.written,q.pixels.first);
    nm_send_note(g_nm_last_conn,0x54583346U /* TX3F */,nm_pair(s.format,src->_bpp),
                 nm_pair(d.pitch,s.pitch),nm_pair(d.format,dst->_bpp),nm_pair(s.width,s.height));
    const size_t cx=s.width/2, cy=s.height/2;
    if (cx+3<s.width)
        nm_send_note(g_nm_last_conn,0x5458334dU /* TX3M */,s.raw(cx,cy),s.raw(cx+1,cy),s.raw(cx+2,cy),s.raw(cx+3,cy));
    // Record post-blend destination bytes rather than inferring a write from the binding.
    nm_send_note(g_nm_last_conn,0x5150584cU /* QPXL */,nm_pair(b.left,b.top),
                 s.raw(cx,cy),d.raw((b.left+b.right)/2,(b.top+b.bottom)/2),q.pixels.changed);
}

static void nm_render(NMA530RenderEncoder *e, NSUInteger type, NSUInteger count, NSUInteger start,
                      NMA530Buffer *ib, NSUInteger indexSize, NSUInteger indexOffset) {
    uint64_t draw_start=mach_absolute_time();
    bool bound=e->_bound3;
    e->_bound3=false;
    ++e->_drawCount;
    NMA530Texture *dst=e->_color0;
    if (!dst || (type!=3 && type!=1) || !e->_vbuf[1] || (indexSize && !ib)) return;
    nm::Stream stream{nm_bytes(e->_vbuf[1]),nm_bytes(ib),e->_voff[1],indexOffset,start,count,indexSize};
    nm::Clip clip={0,0,dst->_width,dst->_height};
    if (e->_hasScissor)
        clip={e->_scissor.x,e->_scissor.y,e->_scissor.width,e->_scissor.height};
    nm::Style style;
    style.backend=e->_gpu;
    style.raster=nm_gpu_rect;
    NMA530PipelineState *p=e->_pipeline;
    if (p) {
        style.writeMask=(uint32_t)p->_writeMask;
        style.blend=p->_blend!=0;
    }
    if (!(style.writeMask & 15)) return;
    const uint8_t *matrix=nm_bytes(e->_vbuf[2]).element(e->_voff[2],0,64);
    if (!matrix && e->_vblen[2]>=64) matrix=e->_vbyt[2];
    const MTLViewport &vp=e->_vp;
    if (!nm::project(style,matrix,(float)vp.originX,(float)vp.originY,
                     (float)(vp.width?vp.width:dst->_width),(float)(vp.height?vp.height:dst->_height))) return;
    if (type==1) {
        NmMapping output(dst);
        nm::Result line=nm::draw_spans(output.image,clip,stream,style);
        if (g_nm_last_conn && g_nm_layer_log_count<56) {
            ++g_nm_layer_log_count;
            nm_send_note(g_nm_last_conn,0x5350414eU /* SPAN */,count,nm_pair(dst->_width,dst->_height),
                         line.written,line.changed);
        }
        return;
    }
    if (!stream.valid()) return;
    style.corners=nm::perimeter(stream);
    if (style.corners==nm::Corners::None) {
        nm::Corners circ=nm::circular_shape(stream);
        if (circ!=nm::Corners::None) {
            style.corners=circ;
            style.circular=true;
        }
    }
    nm::Vertex v[6];
    bool haveVertices=nm::read_six(stream,0,v);
    NMA530Texture *src=e->_fragTex3;
    if (p) {
        style.filter=p->_filter;
        // QuartzCore leaves slot 3 live while switching back to the solid pipeline.
        if (!src && p->_filter==nm::Filter::Linear)
            __atomic_store_n(&p->_solid,true,__ATOMIC_RELAXED);
        if (__atomic_load_n(&p->_solid,__ATOMIC_RELAXED)) src=nil;
    }
    if (style.corners==nm::Corners::Primary ||
        (!bound && (!src || !src->_surface) &&
         ((haveVertices && nm::signed_center(v)) || nm::signed_unit_bounds(stream))))
        src=nil;
    if (!bound && src && haveVertices && count==6 && (v[0].color>>24) && !(v[0].color & 0xffffffU) &&
        !nm::normalized_coords(v)) src=nil;
    const uint8_t *uniforms=nm_bytes(e->_fbuff[1]).element(e->_foff[1],0,80);
    nm::ColorMatrix colorMatrix;
    if (!bound && src && src->_surface && !dst->_surface && style.filter==nm::Filter::Linear) {
        // Framebuffer-fetch effects must not resample the stale full screen at (0,0).
        const uint8_t *fx=nm_bytes(e->_fbuff[1]).element(e->_foff[1],0,128+24);
        if (count!=6 || !haveVertices || v[0].color!=0xffffffffU || style.blend ||
            !fx || !colorMatrix.parse(fx+128)) {
            if (count==6 && haveVertices && !style.blend && fx && v[0].color==0xbfbfbfbfU) {
                // R53c: Light-mode UIVisualEffectView chrome material (distinct from Dark Dock 0x80808080).
                NmMapping lightOut(dst);
                if (lightOut.image.valid()) lightOut.image.clear(0xfff4f4f7U);
            }
            return;
        }
        src=nil;
        style.matrix=&colorMatrix;
    }
    if (src && (src==dst || (src->_surface && src->_surface==dst->_surface) ||
                (src->_cpuPixels && src->_cpuPixels==dst->_cpuPixels))) return;
    NmMapping input(src);
    if (src) {
        if (!input.image.readable()) return;
        style.source=&input.image;
        style.normalized=haveVertices && nm::normalized_coords(v);
        nm::texture_coords(style,nm_bytes(e->_vbuf[3]).element(e->_voff[3],0,16));
        if (dst->_surface && count==6 && bound && style.normalized && haveVertices &&
            style.filter==nm::Filter::Linear && nm::coverage_layer(input.image,v)) style.blend=true;
        if (style.filter!=nm::Filter::Linear) {
            style.tint=false;
            if (!nm::filter_constants(style,uniforms)) return;
        }
        // The surface resolve's vertex layout has no color attribute.
        if (src->_surface && dst->_surface && !style.normalized) style.tint=false;
    }
    NmMapping output(dst);
    if (!output.image.valid()) return;
    const bool log=g_nm_last_conn && dst->_surface;
    const bool multi=log && count==48 && g_nm_batch_log_count<12;
    if (multi) ++g_nm_batch_log_count;
    if (g_nm_last_conn && g_nm_draw_log_count<16) {
        ++g_nm_draw_log_count;
        nm_send_note(g_nm_last_conn,indexSize?0x44525731U:0x44525730U,type,count,
                     nm_pair(dst->_width,dst->_height),nm_pair(dst->_surface?1:0,e->_fragTexMask));
    }
    nm::Batch batch=nm::draw(output.image,clip,stream,style,[&](size_t n,const nm::Quad &q) {
        const nm::Bounds &b=q.box;
        if (multi) {
            uint32_t tag=q.status==nm::Status::Invalid ? 0x49433445U /* IC4E */ :
                         q.status==nm::Status::Empty ? 0x49433444U /* IC4D */ : 0x49433438U /* IC48 */;
            nm_send_note(g_nm_last_conn,tag,(uint32_t)n,nm_pair(b.left,b.top),q.pixels.written,q.pixels.changed);
        } else if (log && q.status==nm::Status::Drawn && count==6) {
            if (src && input.image.half_rgba()) {
                if (g_nm_layer_log_count < 56) {
                    ++g_nm_layer_log_count;
                    const nm::Image &gradient=input.image;
                    nm_send_note(g_nm_last_conn,0x47313646U /* G16F */,gradient.read(0,0),
                                 gradient.read(gradient.width-1,0),q.pixels.written,q.pixels.changed);
                }
            } else if (src && !input.image.alpha()) nm_log_texture(src,dst,input.image,output.image,q);
            else if (g_nm_layer_log_count<56) {
                ++g_nm_layer_log_count;
                nm_send_note(g_nm_last_conn,src ? 0x4d534b38U /* MSK8 */ : 0x434f4c51U /* COLQ */,
                             nm_pair(b.left,b.top),haveVertices?v[0].color:0,q.pixels.written,q.pixels.changed);
            }
        }
    });
    nm_record_draw(g_nm_last_conn,draw_start,nm_pair(dst->_width,dst->_height),
        src?nm_pair(src->_width,src->_height):0,
        ((uint32_t)count<<16)|((uint32_t)style.filter<<8)|(style.blend?1U:0U)|
        (style.matrix?2U:0U)|(dst->_surface?4U:0U)|(src&&src->_surface?8U:0U));
    if (style.matrix && g_nm_last_conn && g_nm_effect_log_count<8) {
        ++g_nm_effect_log_count;
        nm_send_note(g_nm_last_conn,0x514d5458U /* QMTX */,nm_pair(dst->_width,dst->_height),
                     (uint32_t)batch.written,(uint32_t)batch.changed,
                     output.image.read(dst->_width/2,dst->_height/2));
    }
    if (multi) {
        // w1[31:16] counts malformed pieces. w1[15:0] is the source
        // MTLPixelFormat (0x0050 for the BGRA8 Dock material).
        nm_send_note(g_nm_last_conn,0x51423438U /* QB48 */,nm_pair(batch.drawn,batch.empty),
                     nm_pair(batch.invalid,src ? src->_pixelFormat : 0),(uint32_t)batch.written,(uint32_t)batch.changed);
    }
}

@implementation NMA530RenderEncoder
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (void)setRenderPipelineState:(id)p {
    NMA530PipelineState *next = p && object_getClass(p) == [NMA530PipelineState class] ? [p retain] : nil;
    if (_pipeline) [_pipeline release];
    _pipeline = next;
}
- (void)setDepthStencilState:(id)d { (void)d; }
- (void)setViewport:(MTLViewport)vp { _vp = vp; }
- (void)setScissorRect:(MTLScissorRect)sr { _hasScissor = true; _scissor = sr; }
- (void)setCullMode:(NSUInteger)m { (void)m; }
- (void)setFrontFacingWinding:(NSUInteger)w { (void)w; }
- (void)setVertexBuffer:(id)b offset:(NSUInteger)off atIndex:(NSUInteger)idx {
    if (idx < 4U) {
        if (_vbuf[idx]) [_vbuf[idx] release];
        _vbuf[idx] = (b && object_getClass(b) == [NMA530Buffer class]) ? [(NMA530Buffer *)b retain] : nil;
        _voff[idx] = off;
        _vblen[idx] = 0U;
        if (g_nm_last_conn && b && g_nm_vb_log_count < 16U) {
            g_nm_vb_log_count++;
            uint32_t bl = _vbuf[idx] ? (uint32_t)_vbuf[idx]->_length : 0U;
            nm_send_note(g_nm_last_conn, 0x56424d4bU /* 'VBMK' */,
                         (uint32_t)idx, (uint32_t)off, bl, 0U);
        }
    }
}
- (void)setVertexBufferOffset:(NSUInteger)off atIndex:(NSUInteger)idx {
    if (idx < 4U) _voff[idx] = off;
}
- (void)setVertexBytes:(const void *)bytes length:(NSUInteger)len atIndex:(NSUInteger)idx {
    if (idx < 4U && bytes && len) {
        if (_vbuf[idx]) { [_vbuf[idx] release]; _vbuf[idx] = nil; }
        uint32_t copy = len < 64U ? (uint32_t)len : 64U;
        memcpy(_vbyt[idx], bytes, copy);
        _vblen[idx] = (uint32_t)len;
        if (g_nm_last_conn && g_nm_vb_log_count < 16U) {
            g_nm_vb_log_count++;
            uint32_t w0 = 0U, w1 = 0U;
            if (copy >= 4U) memcpy(&w0, _vbyt[idx], 4);
            if (copy >= 8U) memcpy(&w1, _vbyt[idx] + 4, 4);
            nm_send_note(g_nm_last_conn, 0x56425954U /* 'VBYT' */,
                         (uint32_t)idx, (uint32_t)len, w0, w1);
        }
    }
}
- (void)setFragmentBuffer:(id)b offset:(NSUInteger)off atIndex:(NSUInteger)idx {
    if (idx >= 12) return;
    NMA530Buffer *next = b && object_getClass(b) == [NMA530Buffer class] ? [b retain] : nil;
    if (_fbuff[idx]) [_fbuff[idx] release];
    _fbuff[idx] = next; _foff[idx] = off;
}
- (void)setFragmentBufferOffset:(NSUInteger)off atIndex:(NSUInteger)idx { if (idx < 12) _foff[idx]=off; }
- (void)setFragmentBytes:(const void *)bytes length:(NSUInteger)len atIndex:(NSUInteger)idx { (void)bytes; (void)len; (void)idx; }
- (void)setFragmentTexture:(id)t atIndex:(NSUInteger)idx {
    if (idx == 3) _bound3 = true;
    if (!t && idx < 32U) _fragTexMask &= ~(1U << idx);
    if (t && idx < 32U) {
        _fragTexMask |= (1U << (uint32_t)idx);
        if (g_nm_last_conn && g_nm_ftex_log_count < 16U && object_getClass(t) == [NMA530Texture class]) {
            NMA530Texture *nt = (NMA530Texture *)t;
            g_nm_ftex_log_count++;
            nm_send_note(g_nm_last_conn, 0x46544558U /* 'FTEX' */,
                         (uint32_t)idx, (uint32_t)nt->_width, (uint32_t)nt->_height, nt->_surface ? 1U : 0U);
        }
    }
    if (idx == 0) {
        if (_fragTex0) [_fragTex0 release];
        _fragTex0 = (t && object_getClass(t) == [NMA530Texture class]) ? [(NMA530Texture *)t retain] : nil;
    } else if (idx == 3) {
        if (_fragTex3) [_fragTex3 release];
        _fragTex3 = (t && object_getClass(t) == [NMA530Texture class]) ? [(NMA530Texture *)t retain] : nil;
    }
}
- (void)setFragmentSamplerState:(id)s atIndex:(NSUInteger)idx { (void)s; (void)idx; }
- (void)drawPrimitives:(NSUInteger)type vertexStart:(NSUInteger)start vertexCount:(NSUInteger)cnt {
    nm_render(self,type,cnt,start,nil,0,0);
}
- (void)drawPrimitives:(NSUInteger)type vertexStart:(NSUInteger)start vertexCount:(NSUInteger)cnt instanceCount:(NSUInteger)ic {
    if (ic==1) [self drawPrimitives:type vertexStart:start vertexCount:cnt];
}
- (void)drawIndexedPrimitives:(NSUInteger)type indexCount:(NSUInteger)ic indexType:(NSUInteger)it indexBuffer:(id)ib indexBufferOffset:(NSUInteger)off {
    NMA530Buffer *indices=ib && object_getClass(ib)==[NMA530Buffer class] ? (NMA530Buffer *)ib : nil;
    nm_render(self,type,ic,0,indices,it==0 ? 2 : it==1 ? 4 : 1,off);
}
- (void)drawIndexedPrimitives:(NSUInteger)type indexCount:(NSUInteger)ic indexType:(NSUInteger)it
                 indexBuffer:(id)ib indexBufferOffset:(NSUInteger)off instanceCount:(NSUInteger)n {
    if (n==1) [self drawIndexedPrimitives:type indexCount:ic indexType:it indexBuffer:ib indexBufferOffset:off];
}
- (void)setTileTexture:(id)t atIndex:(NSUInteger)i { (void)t; (void)i; }
- (void)setTileBytes:(const void *)b length:(NSUInteger)l atIndex:(NSUInteger)i { (void)b; (void)l; (void)i; }
- (void)dispatchThreadsPerTile:(MTLSize)s { (void)s; }
- (NSUInteger)tileWidth { return 32U; }
- (NSUInteger)tileHeight { return 32U; }
- (void)endEncoding {}
- (void)dealloc {
    for (int i = 0; i < 4; i++) { if (_vbuf[i]) [_vbuf[i] release]; }
    for (int i = 0; i < 12; i++) { if (_fbuff[i]) [_fbuff[i] release]; }
    if (_pipeline) [_pipeline release];
    if (_fragTex3) [_fragTex3 release];
    if (_fragTex0) [_fragTex0 release];
    if (_color0) [_color0 release];
    if (_label) [_label release];
    [super dealloc];
}
@end

@interface NMA530BlitEncoder : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NmGpuTransport *_gpu;
    NSString *_label;
}
@end
@implementation NMA530BlitEncoder
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (void)copyFromTexture:(NMA530Texture *)src sourceSlice:(NSUInteger)ss sourceLevel:(NSUInteger)sl
           sourceOrigin:(MTLOrigin)so sourceSize:(MTLSize)sz
              toTexture:(NMA530Texture *)dst destinationSlice:(NSUInteger)ds destinationLevel:(NSUInteger)dl
      destinationOrigin:(MTLOrigin)do_ {
    if (!src || !dst || ss || sl || ds || dl || so.z || do_.z || sz.depth != 1 ||
        src->_bpp != dst->_bpp || (src->_surface && src->_surface == dst->_surface) ||
        (src->_cpuPixels && src->_cpuPixels == dst->_cpuPixels) ||
        !nm::region(src->_width,src->_height,so.x,so.y,sz.width,sz.height) ||
        !nm::region(dst->_width,dst->_height,do_.x,do_.y,sz.width,sz.height)) return;
    NSUInteger sbpr = 0, dbpr = 0;
    uint8_t *sp = (uint8_t *)[src lockBaseAddress:&sbpr];
    uint8_t *dp = (uint8_t *)[dst lockBaseAddress:&dbpr];
    bool copied=false;
    if (_gpu && sp && dp && src->_pixelFormat==dst->_pixelFormat && src->_bpp==4) {
        nm::Image input=nm_image(src,sp,sbpr), output=nm_image(dst,dp,dbpr);
        // A Metal blit preserves byte lanes, with no tint or blending.
        if (input.valid() && output.valid() && !input.alpha()) {
            nm::Style style{&input};
            style.blend=false;
            nm::Bounds box={(int)do_.x,(int)do_.y,(int)(do_.x+sz.width),(int)(do_.y+sz.height)};
            nm::Vertex tl={box.left*256,box.top*256,(float)so.x,(float)so.y,0,0,~0U};
            nm::Vertex br={box.right*256,box.bottom*256,(float)(so.x+sz.width),
                           (float)(so.y+sz.height),0,0,~0U};
            nm::Result result={};
            copied=nm_gpu_rect(_gpu,output,box,tl,br,style,result);
        }
    }
    if (!copied && sp && dp && sbpr && dbpr) {
        NSUInteger bpp = dst->_bpp ? dst->_bpp : 4;
        NSUInteger rowBytes = sz.width * bpp;
        for (NSUInteger y = 0; y < sz.height; y++) {
            if ((so.y + y) >= src->_height || (do_.y + y) >= dst->_height) break;
            uint8_t *drow = dp + (do_.y + y) * dbpr + do_.x * bpp;
            const uint8_t *srow = sp + (so.y + y) * sbpr + so.x * bpp;
            if (src->_surface || dst->_surface) nm::copy_bytes_scalar(drow, srow, rowBytes);
            else memcpy(drow, srow, rowBytes);
        }
    }
    if (dp) [dst unlockBaseAddress];
    if (sp) [src unlockBaseAddress];
}
- (void)copyFromBuffer:(NMA530Buffer *)src sourceOffset:(NSUInteger)soff
              toBuffer:(NMA530Buffer *)dst destinationOffset:(NSUInteger)doff size:(NSUInteger)sz {
    if (!src || !dst || !src->_ptr || !dst->_ptr) return;
    if (nm::fits(src->_length, soff, sz) && nm::fits(dst->_length, doff, sz))
        memcpy((uint8_t *)dst->_ptr + doff, (const uint8_t *)src->_ptr + soff, sz);
}
- (void)fillBuffer:(NMA530Buffer *)buf range:(MTLOrigin)range value:(uint8_t)val {
    if (!buf || !buf->_ptr) return;
    if (nm::fits(buf->_length, range.x, range.y))
        memset((uint8_t *)buf->_ptr + range.x, val, range.y);
}
- (void)synchronizeResource:(id)res { (void)res; }
- (void)generateMipmapsForTexture:(id)t { (void)t; if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x424c474dU /* 'BLGM' */, 1U, 0U, 0U, 0U); }
- (void)endEncoding { if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x424c454eU /* 'BLEN' */, 1U, 0U, 0U, 0U); }
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

@interface NMA530ComputeEncoder : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSString *_label;
}
@end
@implementation NMA530ComputeEncoder
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (void)endEncoding {}
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

/* =========================================================================
 * NativeAdrenoMetalDevice : _MTLDevice (Principal Class!)
 * ========================================================================= */
@interface NativeAdrenoMetalDevice : _MTLDevice {
@public
    io_service_t _accelPort;
    uint64_t _registryID;
    NmGpuTransport _tr;
    uint32_t _rpCount;
    uint32_t _cbCount;
    uint32_t _texCount;
    NSString *_name;
}
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end

static void nm_invalidate_device_import(NativeAdrenoMetalDevice *dev, uint64_t addr, uint32_t surface_id) {
    if (dev) nm_gpu_invalidate_import(&dev->_tr, addr, surface_id);
}

@interface NMA530CommandBuffer : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NMA530CommandQueue *_queue;
    NSUInteger _status;
    void (^_scheduledHandler)(id);
    void (^_completedHandler)(id);
    id _drawable;
    NSString *_label;
}
@end

@implementation NMA530CommandBuffer
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (id)commandQueue { return _queue; }
- (NSUInteger)status { return _status; }
- (id)error { return nil; }
- (BOOL)retainedReferences { return YES; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (NSMutableDictionary *)userDictionary { return [NSMutableDictionary dictionary]; }
- (NSUInteger)protectionOptions { return 0; }
- (void)setProtectionOptions:(NSUInteger)p { (void)p; }
- (void)enqueue { if (_status < 1) _status = 1; if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x43424551U /* 'CBEQ' */, 1U, 0U, 0U, 0U); }

- (void)addScheduledHandler:(void (^)(id))block {
    if (_scheduledHandler) _Block_release((const void *)_scheduledHandler);
    _scheduledHandler = block ? (void (^)(id))_Block_copy((const void *)block) : (void (^)(id))0;
}

- (void)addCompletedHandler:(void (^)(id))block {
    if (_completedHandler) _Block_release((const void *)_completedHandler);
    _completedHandler = block ? (void (^)(id))_Block_copy((const void *)block) : (void (^)(id))0;
    if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x43424348U /* 'CBCH' */, 1U, 0U, 0U, 0U);
}

- (void)presentDrawable:(id)drawable {
    if (_drawable) [_drawable release];
    _drawable = drawable ? [drawable retain] : nil;
}

- (void)presentDrawable:(id)drawable atTime:(double)t { (void)t; [self presentDrawable:drawable]; }
- (void)presentDrawable:(id)drawable afterMinimumDuration:(double)d { (void)d; [self presentDrawable:drawable]; }
- (void)encodeSignalEvent:(NMA530Event *)ev value:(uint64_t)val { if (ev) ev->_signaledValue = val; }
- (void)encodeWaitForEvent:(NMA530Event *)ev value:(uint64_t)val { (void)ev; (void)val; }

- (id)renderCommandEncoderWithDescriptor:(id)desc {
    NMA530RenderEncoder *enc = [[[NMA530RenderEncoder alloc] init] autorelease];
    enc->_device = _device;
    enc->_gpu = _device ? &_device->_tr : nullptr;
    enc->_cb = self;
    if (_device) _device->_rpCount++;
    if (g_nm_last_conn && _device && _device->_rpCount <= 16U) nm_send_note(g_nm_last_conn, 0x52434530U /* 'RCE0' */, _device->_rpCount, 0U, 0U, 0U);
    /* Handle MTLLoadActionClear (2) directly onto colorAttachments[0].texture if backed by IOSurface/CPU */
    if (desc) {
        typedef id (*MsgObj)(id, SEL);
        typedef id (*MsgIdx)(id, SEL, NSUInteger);
        typedef NSUInteger (*MsgUInt)(id, SEL);
        typedef MTLClearColor (*MsgClear)(id, SEL);
        id atts = ((MsgObj)objc_msgSend)(desc, sel_registerName("colorAttachments"));
        if (atts) {
            id a0 = ((MsgIdx)objc_msgSend)(atts, sel_registerName("objectAtIndexedSubscript:"), 0);
            if (a0) {
                id texObj = ((MsgObj)objc_msgSend)(a0, sel_registerName("texture"));
                NSUInteger loadAct = ((MsgUInt)objc_msgSend)(a0, sel_registerName("loadAction"));
                if (texObj && object_getClass(texObj) == [NMA530Texture class]) {
                    NMA530Texture *t = (NMA530Texture *)texObj;
                    enc->_color0 = [t retain];
                    if (loadAct == 2) {
                        MTLClearColor cc = ((MsgClear)objc_msgSend)(a0, sel_registerName("clearColor"));
                        uint32_t px=nm::argb(nm::byte((float)cc.red),nm::byte((float)cc.green),
                                             nm::byte((float)cc.blue),nm::byte((float)cc.alpha));
                        if (g_nm_last_conn && g_nm_clr_log_count < 16U) {
                            g_nm_clr_log_count++;
                            nm_send_note(g_nm_last_conn, 0x434c5230U /* 'CLR0' */,
                                         (uint32_t)t->_width, (uint32_t)t->_height, px, t->_surface ? 1U : 0U);
                        }
                        const uint64_t clear_start=mach_absolute_time();
                        NmMapping target(t);
                        if (!_device || !nm_gpu_clear(_device->_tr,target.image,px))
                            target.image.clear(px);
                        nm_record_draw(g_nm_last_conn,clear_start,nm_pair(t->_width,t->_height),0,0x8000U);
                    }
                }
            }
        }
    }
    return enc;
}

- (id)blitCommandEncoder {
    NMA530BlitEncoder *enc = [[[NMA530BlitEncoder alloc] init] autorelease];
    enc->_device = _device;
    enc->_gpu = _device ? &_device->_tr : nullptr;
    if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x424c4530U /* 'BLE0' */, 1U, 0U, 0U, 0U);
    return enc;
}

- (id)computeCommandEncoder {
    NMA530ComputeEncoder *enc = [[[NMA530ComputeEncoder alloc] init] autorelease];
    enc->_device = _device;
    if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x434d4530U /* 'CME0' */, 1U, 0U, 0U, 0U);
    return enc;
}

- (id)computeCommandEncoderWithDispatchType:(NSUInteger)dt {
    (void)dt;
    return [self computeCommandEncoder];
}

- (void)commit {
    if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x4342434dU /* 'CBCM' */, 1U, 0U, 0U, 0U);
    _status = 2; /* Committed */
    if (_device) {
        _device->_cbCount++;
        uint32_t cbIdx = _device->_cbCount;
        /* Pulse real Adreno 530v3 hardware ringbuffer + fence on every commit! */
        uint64_t fence = nm_submit_sync_pulse(&_device->_tr, 0xA5300000U | (cbIdx & 0xFFFFU));
        if (cbIdx <= 5U || (cbIdx % 60U) == 0U) {
            nm_send_note(_device->_tr.connect, 0x4342U /* 'CB' */,
                         cbIdx, _device->_rpCount, _device->_texCount, (uint32_t)fence);
        }
    }
    _status = 3; /* Scheduled */
    if (_scheduledHandler) {
        void (^sh)(id) = _scheduledHandler;
        _scheduledHandler = NULL;
        sh(self);
        _Block_release((const void *)sh);
    }
    if (_drawable) {
        typedef void (*MsgVoid)(id, SEL);
        SEL pSel = sel_registerName("present");
        if ([_drawable respondsToSelector:pSel]) ((MsgVoid)objc_msgSend)(_drawable, pSel);
    }
    _status = 4; /* Completed */
    if (_completedHandler) {
        void (^ch)(id) = _completedHandler;
        _completedHandler = NULL;
        ch(self);
        _Block_release((const void *)ch);
    }
}

- (BOOL)commitAndWaitUntilSubmitted {
    [self commit];
    return YES;
}

- (void)waitUntilScheduled {}
- (void)waitUntilCompleted { if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x43425743U /* 'CBWC' */, 1U, 0U, 0U, 0U); }

- (void)dealloc {
    if (_scheduledHandler) _Block_release((const void *)_scheduledHandler);
    if (_completedHandler) _Block_release((const void *)_completedHandler);
    if (_drawable) [_drawable release];
    if (_label) [_label release];
    [super dealloc];
}
@end

@interface NMA530CommandQueue : NSObject {
@public
    NativeAdrenoMetalDevice *_device;
    NSString *_label;
    NSUInteger _prio;
}
@end

@implementation NMA530CommandQueue
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }
- (id)device { return _device; }
- (NSString *)label { return _label; }
- (void)setLabel:(NSString *)l { if (_label) [_label release]; _label = l ? [l retain] : nil; }
- (NSUInteger)getGPUPriority { return _prio ? _prio : 1; }
- (BOOL)setGPUPriority:(NSUInteger)p { _prio = p; return YES; }
- (BOOL)setGPUPriority:(NSUInteger)p offset:(uint16_t)o { (void)o; _prio = p; return YES; }
- (id)commandBuffer {
    NMA530CommandBuffer *cb = [[[NMA530CommandBuffer alloc] init] autorelease];
    cb->_device = _device;
    cb->_queue = self;
    if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x43423030U /* 'CB00' */, 1U, 0U, 0U, 0U);
    return cb;
}
- (id)commandBufferWithUnretainedReferences { return [self commandBuffer]; }
- (id)commandBufferWithDescriptor:(id)d { (void)d; return [self commandBuffer]; }
- (void)dealloc { if (_label) [_label release]; [super dealloc]; }
@end

/* =========================================================================
 * NativeAdrenoMetalDevice implementation
 * ========================================================================= */
static void nm_add_proto(const char *clsName, const char *protoName) {
    Class c = objc_getClass(clsName);
    Protocol *p = objc_getProtocol(protoName);
    if (c && p) class_addProtocol(c, p);
}

static void nm_register_metal_protocols(void) {
    nm_add_proto("NativeAdrenoMetalDevice", "MTLDevice");
    nm_add_proto("NativeAdrenoMetalDevice", "MTLDeviceSPI");
    nm_add_proto("NMA530CommandQueue", "MTLCommandQueue");
    nm_add_proto("NMA530CommandBuffer", "MTLCommandBuffer");
    nm_add_proto("NMA530Buffer", "MTLBuffer");
    nm_add_proto("NMA530Buffer", "MTLResource");
    nm_add_proto("NMA530Texture", "MTLTexture");
    nm_add_proto("NMA530Texture", "MTLResource");
    nm_add_proto("NMA530Library", "MTLLibrary");
    nm_add_proto("NMA530Function", "MTLFunction");
    nm_add_proto("NMA530PipelineState", "MTLRenderPipelineState");
    nm_add_proto("NMA530PipelineState", "MTLComputePipelineState");
    nm_add_proto("NMA530SamplerState", "MTLSamplerState");
    nm_add_proto("NMA530DepthStencilState", "MTLDepthStencilState");
    nm_add_proto("NMA530Event", "MTLEvent");
    nm_add_proto("NMA530Event", "MTLSharedEvent");
    nm_add_proto("NMA530Fence", "MTLFence");
    nm_add_proto("NMA530Heap", "MTLHeap");
    nm_add_proto("NMA530RenderEncoder", "MTLRenderCommandEncoder");
    nm_add_proto("NMA530RenderEncoder", "MTLCommandEncoder");
    nm_add_proto("NMA530BlitEncoder", "MTLBlitCommandEncoder");
    nm_add_proto("NMA530BlitEncoder", "MTLCommandEncoder");
    nm_add_proto("NMA530ComputeEncoder", "MTLComputeCommandEncoder");
    nm_add_proto("NMA530ComputeEncoder", "MTLCommandEncoder");
}

@implementation NativeAdrenoMetalDevice

+ (void)load { nm_register_metal_protocols(); }
+ (BOOL)resolveInstanceMethod:(SEL)sel { return nm_resolve_stub(self, sel); }

- (instancetype)initWithAcceleratorPort:(io_service_t)port {
    nm_register_metal_protocols();
    self = [super init];
    if (!self) return nil;

    _accelPort = port;
    if (port) {
        IOObjectRetain(port);
        IORegistryEntryGetRegistryEntryID(port, &_registryID);
    }
    _name = [[NSString stringWithUTF8String:"Adreno 530v3 (UniXNU NativeMetal)"] retain];
    memset(&_tr, 0, sizeof(_tr));

    /* Open V282 G0345DAdreno530UserClient (NativeAdrenoABI v2) */
    kern_return_t okr = IOServiceOpen(port, nm_mach_task_self(), NATIVE_ADRENO_PLUGIN_OPEN_TYPE, &_tr.connect);
    if (okr == 0 && _tr.connect) {
        g_nm_last_conn = _tr.connect;
        g_nm_sel_log_count = 0U;
        g_nm_fam_log_count = 0U;
        nm_install_sig_handler();
        if (g_nm_last_conn) {
            Class hc0 = objc_getClass("HDRProcessor");
            void *hl = dlopen("/System/Library/PrivateFrameworks/HDRProcessing.framework/HDRProcessing", 1 /* RTLD_LAZY */);
            Class hc1 = objc_getClass("HDRProcessor");
            nm_send_note(g_nm_last_conn, 0x4844524cU /* 'HDRL' */, hl ? 1U : 0U, hc0 ? 1U : 0U, hc1 ? 1U : 0U, 0U);
            if (hc1) nm_patch_hdr_processor(hc1);
        }
        NmAbiParams qp;
        memset(&qp, 0, sizeof(qp));
        size_t qsz = sizeof(qp);
        IOConnectCallStructMethod(_tr.connect, NATIVE_ADRENO_METHOD_QUERY, NULL, 0, &qp, &qsz);

        NmAbiDeviceInfo di;
        memset(&di, 0, sizeof(di));
        size_t dsz = sizeof(di);
        IOConnectCallStructMethod(_tr.connect, NATIVE_ADRENO_METHOD_GET_DEVICE_INFO, NULL, 0, &di, &dsz);
        _tr.chip_id  = di.chip_id;
        _tr.va_start = di.va_start;
        _tr.va_size  = di.va_size;

        uint64_t qrep = 0;
        size_t qrsz = sizeof(qrep);
        IOConnectCallStructMethod(_tr.connect, NATIVE_ADRENO_METHOD_CREATE_QUEUE, NULL, 0, &qrep, &qrsz);
        _tr.queue_id = qrep ? qrep : 1ULL;

        nm_gpu_init(_tr,qp.abi_version,di.flags);
        if (_tr.copy_ready && nm_ready(_tr)) nm_probe_scaling(_tr);
    }
    return self;
}

- (NSString *)name { return _name; }
- (NSUInteger)featureProfile { return 3U; /* Apple3 / A9-class iOS profile */ }
- (void)initLimits {
    /* Subclass override: prevent _MTLDevice initLimits from asserting on zeroed _limits.maxColorAttachments.
     * Actual Adreno 530v3 limits are returned by the explicit getters below. */
}
- (NSUInteger)maxVertexAttributes { return 31U; }
- (NSUInteger)maxVertexBuffers { return 31U; }
- (NSUInteger)maxFragmentBuffers { return 31U; }
- (NSUInteger)maxComputeBuffers { return 31U; }
- (NSUInteger)maxVertexTextures { return 31U; }
- (NSUInteger)maxFragmentTextures { return 31U; }
- (NSUInteger)maxComputeTextures { return 31U; }
- (NSUInteger)maxVertexSamplers { return 16U; }
- (NSUInteger)maxFragmentSamplers { return 16U; }
- (NSUInteger)maxComputeSamplers { return 16U; }
- (NSUInteger)maxTextureWidth2D { return 8192U; }
- (NSUInteger)maxTextureHeight2D { return 8192U; }
- (NSUInteger)maxTextureDepth3D { return 2048U; }
- (NSUInteger)maxTextureLayers { return 2048U; }
- (NSUInteger)minConstantBufferAlignmentBytes { return 256U; }
- (NSUInteger)minBufferNoCopyAlignmentBytes { return 4096U; }
- (uint64_t)registryID { return _registryID ? _registryID : 0x53000001ULL; }
- (io_service_t)acceleratorPort { return _accelPort; }
- (BOOL)isLowPower { return NO; }
- (BOOL)isHeadless { return NO; }
- (BOOL)isRemovable { return NO; }
- (BOOL)hasUnifiedMemory { return YES; }
- (BOOL)isBuiltIn { return YES; }
- (NSUInteger)recommendedMaxWorkingSetSize { return 1024ULL * 1024ULL * 1024ULL; }
- (NSUInteger)maxBufferLength { return 256ULL * 1024ULL * 1024ULL; }
- (MTLSize)maxThreadsPerThreadgroup { MTLSize s = { 512, 512, 64 }; return s; }
- (NSUInteger)maxThreadgroupMemoryLength { return 32768U; }
- (NSUInteger)readWriteTextureSupport { return 0; }
- (NSUInteger)argumentBuffersSupport { return 1; }
- (BOOL)supportsFamily:(NSInteger)family {
    /* Claim Apple3 (A9-class, matching featureProfile=3) / Common2 baseline; do NOT claim Apple4+ HDR/A11 path */
    BOOL ok = (family >= 1001 && family <= 1003) || (family >= 3001 && family <= 3002);
    if (g_nm_last_conn && g_nm_fam_log_count < 32U) {
        g_nm_fam_log_count++;
        nm_send_note(g_nm_last_conn, 0x53555046U /* 'SUPF' */, (uint32_t)family, ok ? 1U : 0U, 0U, 0U);
    }
    return ok;
}
- (BOOL)supportsFeatureSet:(NSUInteger)fs { return fs <= 12; }
- (BOOL)supportsTextureSampleCount:(NSUInteger)sc { return sc == 1 || sc == 4; }
- (NSUInteger)minimumLinearTextureAlignmentForPixelFormat:(NSUInteger)fmt { (void)fmt; return 64; }
- (NSUInteger)minimumTextureBufferAlignmentForPixelFormat:(NSUInteger)fmt { (void)fmt; return 64; }
- (NSUInteger)minLinearTextureAlignmentForPixelFormat:(NSUInteger)fmt { (void)fmt; return 64U; } /* R25-ALIGN64 */
- (NSUInteger)deviceLinearTextureAlignmentBytes { return 64U; } /* R25-ALIGN64 */
- (NSUInteger)deviceLinearReadOnlyTextureAlignmentBytes { return 64U; } /* R25-ALIGN64 */
- (NSUInteger)iosurfaceTextureAlignmentBytes { return 64U; } /* R25-ALIGN64 */
- (NSUInteger)iosurfaceReadOnlyTextureAlignmentBytes { return 64U; } /* R25-ALIGN64 */
- (NSUInteger)maxColorAttachments { return 4; }
- (NSUInteger)gpuCoreCount { return 4; }
- (NSUInteger)tileWidth { return 32U; }
- (NSUInteger)tileHeight { return 32U; }

- (id)newCommandQueue {
    NMA530CommandQueue *q = [[NMA530CommandQueue alloc] init];
    q->_device = self;
    if (g_nm_last_conn) {
        uint64_t p = (uint64_t)(uintptr_t)q;
        uint64_t qisa = q ? *(uint64_t *)(uintptr_t)q : 0ULL;
        nm_send_note(g_nm_last_conn, 0x4E435130U /* 'NCQ0' */,
                     (uint32_t)(p & 0xFFFFFFFFULL), (uint32_t)(p >> 32),
                     (uint32_t)(qisa & 0xFFFFFFFFULL), (uint32_t)(qisa >> 32));
    }
    return q;
}
- (id)newCommandQueueWithMaxCommandBufferCount:(NSUInteger)c { (void)c; return [self newCommandQueue]; }

- (id)newBufferWithLength:(NSUInteger)length options:(NSUInteger)options {
    NMA530Buffer *b = [[NMA530Buffer alloc] init];
    b->_device = self;
    b->_length = length ? length : 64;
    b->_ptr = calloc(1, b->_length);
    b->_ownsMemory = true;
    b->_storageMode = (options >> 4) & 0xF;
    b->_cpuCacheMode = options & 0xF;
    b->_gpuAddress = (uint64_t)(uintptr_t)b->_ptr;
    if (g_nm_last_conn) {
        uint64_t p = (uint64_t)(uintptr_t)b;
        nm_send_note(g_nm_last_conn, 0x4E424630U /* 'NBF0' */,
                     (uint32_t)(p & 0xFFFFFFFFULL), (uint32_t)(p >> 32),
                     (uint32_t)length, (uint32_t)options);
    }
    return b;
}

- (id)newBufferWithBytes:(const void *)pointer length:(NSUInteger)length options:(NSUInteger)options {
    NMA530Buffer *b = (NMA530Buffer *)[self newBufferWithLength:length options:options];
    if (b && b->_ptr && pointer && length) memcpy(b->_ptr, pointer, length);
    return b;
}

- (id)newBufferWithBytesNoCopy:(void *)pointer length:(NSUInteger)length options:(NSUInteger)options deallocator:(void (^)(void *, NSUInteger))dealloc {
    (void)dealloc;
    NMA530Buffer *b = [[NMA530Buffer alloc] init];
    b->_device = self;
    b->_length = length;
    b->_ptr = pointer;
    b->_ownsMemory = false;
    b->_storageMode = (options >> 4) & 0xF;
    b->_cpuCacheMode = options & 0xF;
    b->_gpuAddress = (uint64_t)(uintptr_t)pointer;
    return b;
}

- (id)newTextureWithDescriptor:(id)desc iosurface:(IOSurfaceRef)iosurface plane:(NSUInteger)plane {
    (void)plane;
    typedef NSUInteger (*MsgUInt)(id, SEL);
    NMA530Texture *t = [[NMA530Texture alloc] init];
    t->_device = self;
    _texCount++;
    if (desc) {
        t->_width  = ((MsgUInt)objc_msgSend)(desc, sel_registerName("width"));
        t->_height = ((MsgUInt)objc_msgSend)(desc, sel_registerName("height"));
        t->_depth  = ((MsgUInt)objc_msgSend)(desc, sel_registerName("depth"));
        t->_pixelFormat = ((MsgUInt)objc_msgSend)(desc, sel_registerName("pixelFormat"));
        t->_textureType = ((MsgUInt)objc_msgSend)(desc, sel_registerName("textureType"));
        t->_mipmapLevelCount = ((MsgUInt)objc_msgSend)(desc, sel_registerName("mipmapLevelCount"));
        t->_sampleCount = ((MsgUInt)objc_msgSend)(desc, sel_registerName("sampleCount"));
        t->_arrayLength = ((MsgUInt)objc_msgSend)(desc, sel_registerName("arrayLength"));
        t->_usage = ((MsgUInt)objc_msgSend)(desc, sel_registerName("usage"));
        t->_storageMode = ((MsgUInt)objc_msgSend)(desc, sel_registerName("storageMode"));
    }
    t->_bpp = nm_bpp_for_format(t->_pixelFormat);
    if (iosurface) {
        t->_surface = (IOSurfaceRef)CFRetain(iosurface);
        t->_surfaceId = IOSurfaceGetID(iosurface);
        if (!t->_width)  t->_width  = IOSurfaceGetWidth(iosurface);
        if (!t->_height) t->_height = IOSurfaceGetHeight(iosurface);
        t->_capacity = IOSurfaceGetAllocSize(iosurface);
        t->_bytesPerRow = nm::row_stride(t->_width, t->_height, t->_bpp,
                                        IOSurfaceGetBytesPerRow(iosurface), t->_capacity, true);
    } else {
        if (!t->_width)  t->_width  = 1;
        if (!t->_height) t->_height = 1;
        if (t->_width > ((NSUInteger)-1 - 63U) / t->_bpp) { [t release]; return nil; }
        t->_bytesPerRow = ((t->_width * t->_bpp) + 63U) & ~63U;
        if (t->_height > (NSUInteger)-1 / t->_bytesPerRow) { [t release]; return nil; }
        t->_capacity = t->_bytesPerRow * t->_height;
        t->_cpuPixels = calloc(1, t->_capacity);
        if (!t->_cpuPixels) { [t release]; return nil; }
    }
    if (g_nm_last_conn && _texCount <= 24U) {
        nm_send_note(g_nm_last_conn, 0x4e545830U /* 'NTX0' */,
                     _texCount, (uint32_t)t->_width, (uint32_t)t->_height, (uint32_t)t->_pixelFormat);
    }
    return t;
}

- (id)newTextureWithDescriptor:(id)desc {
    return [self newTextureWithDescriptor:desc iosurface:NULL plane:0];
}

- (id)newDefaultLibrary {
    NMA530Library *lib = [[NMA530Library alloc] init];
    lib->_device = self;
    if (g_nm_last_conn) {
        uint64_t p = (uint64_t)(uintptr_t)lib;
        nm_send_note(g_nm_last_conn, 0x4E4C4230U /* 'NLB0' */,
                     (uint32_t)(p & 0xFFFFFFFFULL), (uint32_t)(p >> 32), 0U, 0U);
    }
    return lib;
}
- (id)newDefaultLibraryWithBundle:(id)b error:(id *)e { (void)b; if (e) *e = nil; return [self newDefaultLibrary]; }
- (id)newLibraryWithFile:(NSString *)p error:(id *)e { (void)p; if (e) *e = nil; if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x4e4c4232U /* 'NLB2' */, 1U, 0U, 0U, 0U); return [self newDefaultLibrary]; }
- (id)newLibraryWithURL:(id)u error:(id *)e {
    (void)u; if (e) *e = nil;
    if (g_nm_last_conn) {
        nm_send_note(g_nm_last_conn, 0x4E4C4231U /* 'NLB1' */, 1U, 0U, 0U, 0U);
    }
    return [self newDefaultLibrary];
}
- (id)newLibraryWithData:(dispatch_data_t)d error:(id *)e { (void)d; if (e) *e = nil; if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x4e4c4233U /* 'NLB3' */, 1U, 0U, 0U, 0U); return [self newDefaultLibrary]; }
- (id)newLibraryWithSource:(NSString *)s options:(id)o error:(id *)e { (void)s; (void)o; if (e) *e = nil; if (g_nm_last_conn) nm_send_note(g_nm_last_conn, 0x4e4c4234U /* 'NLB4' */, 1U, 0U, 0U, 0U); return [self newDefaultLibrary]; }
- (void)newLibraryWithSource:(NSString *)s options:(id)o completionHandler:(void (^)(id, id))h {
    id lib = [self newLibraryWithSource:s options:o error:NULL];
    if (h) h(lib, nil);
    [lib release];
}

- (id)newRenderPipelineStateWithDescriptor:(id)d error:(id *)e {
    if (e) *e = nil;
    NMA530PipelineState *p = [[NMA530PipelineState alloc] init];
    p->_device = self;
    p->_writeMask = 15;
    if (d) {
        typedef id (*GetObj)(id, SEL);
        typedef id (*GetAt)(id, SEL, NSUInteger);
        typedef NSUInteger (*GetInt)(id, SEL);
        id f = ((GetObj)objc_msgSend)(d, sel_registerName("fragmentFunction"));
        if (f && object_getClass(f) == [NMA530Function class])
            p->_fragment = [((NMA530Function *)f)->_name retain];
        const char *fn=[p->_fragment UTF8String];
        if (nm_has_prefix(fn,"downsample_4_frag_")) p->_filter=nm::Filter::Box4;
        if (nm_has_prefix(fn,"downsample_8_frag_")) p->_filter=nm::Filter::Box8;
        if (nm_has_prefix(fn,"narrow_blur_19_frag_")) p->_filter=nm::Filter::Blur19;
        id atts = ((GetObj)objc_msgSend)(d, sel_registerName("colorAttachments"));
        id a = atts ? ((GetAt)objc_msgSend)(atts, sel_registerName("objectAtIndexedSubscript:"), 0) : nil;
        if (a) p->_writeMask = ((GetInt)objc_msgSend)(a, sel_registerName("writeMask"));
        if (a && ((BOOL (*)(id, SEL))objc_msgSend)(a, sel_registerName("isBlendingEnabled"))) {
            p->_blend = 0x80000000U |
                ((uint32_t)((GetInt)objc_msgSend)(a, sel_registerName("sourceRGBBlendFactor")) << 16) |
                ((uint32_t)((GetInt)objc_msgSend)(a, sel_registerName("destinationRGBBlendFactor")) << 8) |
                ((uint32_t)((GetInt)objc_msgSend)(a, sel_registerName("rgbBlendOperation")));
        }
    }
    return p;
}
- (id)newRenderPipelineStateWithDescriptor:(id)d options:(NSUInteger)o reflection:(id *)r error:(id *)e {
    (void)o; if (r) *r = nil;
    return [self newRenderPipelineStateWithDescriptor:d error:e];
}
- (void)newRenderPipelineStateWithDescriptor:(id)d completionHandler:(void (^)(id, id))h {
    id p = [self newRenderPipelineStateWithDescriptor:d error:NULL];
    if (h) h(p, nil);
    [p release];
}
- (void)newRenderPipelineStateWithDescriptor:(id)d options:(NSUInteger)o completionHandler:(void (^)(id, id, id))h {
    id r = nil;
    id p = [self newRenderPipelineStateWithDescriptor:d options:o reflection:&r error:NULL];
    if (h) h(p, r, nil);
    [p release];
}
- (id)newRenderPipelineStateWithTileDescriptor:(id)d options:(NSUInteger)o reflection:(id *)r error:(id *)e {
    (void)d; (void)o; if (r) *r = nil; if (e) *e = nil;
    NMA530PipelineState *p = [[NMA530PipelineState alloc] init];
    p->_device = self;
    return p;
}
- (void)newRenderPipelineStateWithTileDescriptor:(id)d options:(NSUInteger)o completionHandler:(void (^)(id, id, id))h {
    id r = nil;
    id p = [self newRenderPipelineStateWithTileDescriptor:d options:o reflection:&r error:NULL];
    if (h) h(p, r, nil);
    [p release];
}
- (id)newComputePipelineStateWithFunction:(id)f error:(id *)e {
    (void)f; if (e) *e = nil;
    NMA530PipelineState *p = [[NMA530PipelineState alloc] init];
    p->_device = self;
    return p;
}
- (id)newComputePipelineStateWithFunction:(id)f options:(NSUInteger)o reflection:(id *)r error:(id *)e {
    (void)o; if (r) *r = nil;
    return [self newComputePipelineStateWithFunction:f error:e];
}
- (void)newComputePipelineStateWithFunction:(id)f completionHandler:(void (^)(id, id))h {
    id p = [self newComputePipelineStateWithFunction:f error:NULL];
    if (h) h(p, nil);
    [p release];
}
- (void)newComputePipelineStateWithFunction:(id)f options:(NSUInteger)o completionHandler:(void (^)(id, id, id))h {
    id r = nil;
    id p = [self newComputePipelineStateWithFunction:f options:o reflection:&r error:NULL];
    if (h) h(p, r, nil);
    [p release];
}
- (void)newComputePipelineStateWithDescriptor:(id)d options:(NSUInteger)o completionHandler:(void (^)(id, id, id))h {
    id r = nil;
    id p = [self newComputePipelineStateWithDescriptor:d options:o reflection:&r error:NULL];
    if (h) h(p, r, nil);
    [p release];
}
- (id)newComputePipelineStateWithDescriptor:(id)d options:(NSUInteger)o reflection:(id *)r error:(id *)e {
    (void)d; (void)o; if (r) *r = nil; if (e) *e = nil;
    NMA530PipelineState *p = [[NMA530PipelineState alloc] init];
    p->_device = self;
    return p;
}

- (id)newSamplerStateWithDescriptor:(id)d {
    (void)d;
    NMA530SamplerState *s = [[NMA530SamplerState alloc] init];
    s->_device = self;
    return s;
}
- (id)newDepthStencilStateWithDescriptor:(id)d {
    (void)d;
    NMA530DepthStencilState *s = [[NMA530DepthStencilState alloc] init];
    s->_device = self;
    return s;
}
- (id)newEvent {
    NMA530Event *ev = [[NMA530Event alloc] init];
    ev->_device = self;
    return ev;
}
- (id)newSharedEvent { return [self newEvent]; }
- (id)newSharedEventWithHandle:(id)h { (void)h; return [self newEvent]; }
- (id)newFence {
    NMA530Fence *f = [[NMA530Fence alloc] init];
    f->_device = self;
    return f;
}
- (id)newHeapWithDescriptor:(id)d {
    (void)d;
    NMA530Heap *h = [[NMA530Heap alloc] init];
    h->_device = self;
    h->_size = 16ULL * 1024ULL * 1024ULL;
    return h;
}

- (void)dealloc {
    if (_tr.connect) nm_gpu_close(_tr);
    if (_accelPort) IOObjectRelease(_accelPort);
    if (_name) [_name release];
    [super dealloc];
}

@end
