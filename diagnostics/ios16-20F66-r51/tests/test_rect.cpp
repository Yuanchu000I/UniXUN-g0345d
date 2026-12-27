// Exercise the actual staged rectangle callback against the unmodified CPU
// path. Only command execution is simulated. No device evidence is inferred.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../nm_quad.hpp"
#include "../../nm_a530.hpp"

struct Bo { a530::Buffer mapping; uint32_t *cpu; };
static uint32_t input[1280*2208+8192], output[1280*2208+a530::StampBytes/4];
struct NmGpuTransport {
    Bo control={{0x40104000,8192},nullptr};
    Bo target={{0x40107000,sizeof output},output};
    Bo source={{0x41000000,sizeof input},input};
    uint32_t connect=1, draw_busy=0, rect_count[6]={};
    uint32_t zc_hits=0, zc_miss_pitch=0, zc_miss_other=0;
    uint32_t sync_src_calls=0, sync_dst_calls=0;
    bool allow_zc=false, fail_src_sync=false, last_nearest=false;
    float last_u0=0, last_v0=0, last_u1=0, last_v1=0;
    uint32_t last_src_w=0, last_src_h=0;
    uint64_t zc_dst_va=0x48000000ULL, zc_src_va=0x49000000ULL;
    uint8_t *zc_dst_cpu=nullptr;
    const uint8_t *zc_src_cpu=nullptr;
    bool scale_ready[2]={true,true};
    bool fill_ready=true, copy_ready=true, blend_ready=true, copy_over_ready=true;
    int failure=0;
};
struct NmTryLock {
    bool word;
    explicit NmTryLock(uint32_t &busy) : word(!busy) {}
};
static bool nm_ready(NmGpuTransport &) { return true; }
static uint32_t *nm_target(NmGpuTransport &t) { return t.target.cpu+a530::StampBytes/4; }
static bool nm_gpu_cache_sync(NmGpuTransport &t, Bo &bo, unsigned off, unsigned n) {
    assert(off+n<=bo.mapping.bytes);
    return t.failure!=1;
}
static bool nm_gpu_cache_sync_handle(NmGpuTransport &t, uint64_t handle, uint64_t total,
                                     uint64_t off, uint64_t n) {
    assert(handle && off<=total && n<=total-off);
    if (handle==101ULL) {
        if (t.fail_src_sync) return false;
        ++t.sync_src_calls;
        return true;
    }
    if (handle==100ULL) {
        ++t.sync_dst_calls;
        return t.failure!=1;
    }
    return false;
}
static bool nm_gpu_import_bo(NmGpuTransport &t, uint64_t cpu_addr, uint64_t raw_bytes,
                             uint32_t surface_id, bool writable,
                             a530::Buffer &out_buf, uint64_t &out_handle) {
    (void)surface_id;
    if (!t.allow_zc) return false;
    const uint64_t bytes=(raw_bytes+4095ULL)&~4095ULL;
    if (writable) {
        t.zc_dst_cpu=(uint8_t *)(uintptr_t)cpu_addr;
        out_buf={t.zc_dst_va,bytes};
        out_handle=100ULL;
    } else {
        t.zc_src_cpu=(const uint8_t *)(uintptr_t)cpu_addr;
        out_buf={t.zc_src_va,bytes};
        out_handle=101ULL;
    }
    return out_buf.valid();
}
static void nm_send_note(unsigned,unsigned tag,unsigned a,unsigned b,unsigned c,unsigned d) {
    if (tag==0x47355343) printf("Scale probe reference %u %u %u %08x\n",a,b,c,d);
}
static uint32_t nm_execute(NmGpuTransport &t, a530::Job j, bool scale) {
    j.stamp=1;
    assert(j.valid());
    t.last_nearest=j.nearest;
    t.last_u0=j.u0; t.last_v0=j.v0; t.last_u1=j.u1; t.last_v1=j.v1;
    t.last_src_w=j.src.width; t.last_src_h=j.src.height;
    if (t.failure==2) return 0;
    if (j.stamp_va) {
        // Simulated zero-copy direct IOSurface render inside scissor box
        assert(t.zc_dst_cpu && j.dst.bo.va==t.zc_dst_va);
        const unsigned rw=j.scissor.x1-j.scissor.x0, rh=j.scissor.y1-j.scissor.y0;
        for (unsigned y=j.scissor.y0;y<j.scissor.y1;++y) {
            for (unsigned x=j.scissor.x0;x<j.scissor.x1;++x) {
                uint32_t *dp=(uint32_t *)(t.zc_dst_cpu+(size_t)y*j.dst.pitch+(size_t)x*4);
                uint32_t c=j.color;
                if (j.textured()) {
                    const uint8_t *sbase=(j.src.bo.va==t.zc_src_va)?t.zc_src_cpu:(const uint8_t *)input;
                    if (j.nearest) {
                        unsigned sx=(j.src.bo.va==t.zc_src_va)?((unsigned)(j.u0*j.src.width+0.5f)+(x-j.scissor.x0)):(x-j.scissor.x0);
                        unsigned sy=(j.src.bo.va==t.zc_src_va)?((unsigned)(j.v0*j.src.height+0.5f)+(y-j.scissor.y0)):(y-j.scissor.y0);
                        c=*(const uint32_t *)(sbase+(size_t)sy*j.src.pitch+(size_t)sx*4);
                    } else {
                        // Simulate Adreno 530 hardware 0x12a BILINEAR + CLAMP_TO_EDGE sampling
                        const float u=(j.u0+((float)(x-j.scissor.x0)+0.5f)/(float)rw*(j.u1-j.u0))*(float)j.src.width;
                        const float v=(j.v0+((float)(y-j.scissor.y0)+0.5f)/(float)rh*(j.v1-j.v0))*(float)j.src.height;
                        nm::Image sim{(uint8_t *)sbase,(size_t)j.src.pitch*j.src.height,j.src.pitch,j.src.width,j.src.height,80};
                        c=nm::sample(sim,u,v);
                    }
                }
                *dp=j.blend?nm::over(c,*dp):c;
            }
        }
        return 1;
    }
    auto *p=nm_target(t);
    for (unsigned y=0;y<j.dst.height;y++) for (unsigned x=0;x<j.dst.width;x++) {
        unsigned i=y*j.dst.pitch/4+x;
        uint32_t c=j.textured()?input[i]:j.color;
        if (scale) {
            auto xx=input[x], yy=input[j.dst.width+y];
            unsigned x0=xx>>9,y0=yy>>9,fx=xx&511,fy=yy&511;
            assert(x0<j.src.width && y0<j.src.height && fx<=256 && fy<=256);
            auto at=[&](unsigned u,unsigned v) {
                return input[j.dst.width+j.dst.height+std::min(v,j.src.height-1)*j.src.pitch/4+
                             std::min(u,j.src.width-1)];
            };
            auto mix=[](uint32_t a,uint32_t b,unsigned f) {
                uint32_t r=0;
                for (int n=0;n<32;n+=8)
                    r|=(((a>>n&255)*(256-f)+(b>>n&255)*f+128)>>8)<<n;
                return r;
            };
            c=mix(mix(at(x0,y0),at(x0+1,y0),fx),mix(at(x0,y0+1),at(x0+1,y0+1),fx),fy);
        }
        p[i]=j.blend?nm::over(c,p[i]):c;
    }
    if (t.failure==3) p[0]^=1;
    if (t.failure==4) p[j.dst.width]^=1;
    if (t.failure==5) p[j.dst.layer_bytes()/4-1]^=1;
    return 1;
}
#include "../../nm_a530_rect.inc"

int main() {
    constexpr unsigned w=87,h=41,pitch=4*w+13;
    std::vector<uint8_t> src(pitch*h,0x77), a(pitch*h,0x89), b;
    for (unsigned sf : {1,10,70,80}) for (unsigned fmt : {70,80}) for (unsigned mode=1;mode<=4;++mode) {
        nm::Image source{src.data(),src.size(),pitch,w,h,sf};
        nm::Image cpu{a.data(),a.size(),pitch,w,h,fmt};
        for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
            unsigned alpha=(x+17*y)%256;
            source.write(x,y,nm::argb(alpha/4,alpha/2,alpha,alpha));
            cpu.write(x,y,0xffab1122+x+y);
        }
        nm::Style style;
        style.blend=mode>=3;
        if (mode%2==0) style.source=&source;
        const uint32_t color=style.source?(source.alpha()?0xff542400U:~0U):
                             style.blend?0x80402010U:0xffbc5719U;
        auto vertex=[&](int x,int y) {
            return nm::Vertex{x*256,y*256,float(x+2),float(y+1),0,0,color};
        };
        auto tl=vertex(1,1), tr=vertex(82,1), bl=vertex(1,38), br=vertex(82,38);
        nm::Vertex v[]={tl,tr,bl,tr,br,bl};
        nm::Bounds box{4,2,78,35};
        b=a;
        nm::Image staged{b.data(),b.size(),pitch,w,h,fmt};
        for (int fail=1;fail<=4;++fail) {
            NmGpuTransport transport;
            transport.failure=fail;
            nm::Result r={0,0,1,2};
            assert(!nm_gpu_rect(&transport,staged,box,tl,br,style,r));
            assert(a==b && r.first==1 && r.last==2 && !r.written && !r.changed);
            if (fail>=3) {
                bool still_ready[]={transport.fill_ready,transport.copy_ready,
                                    transport.blend_ready,transport.copy_over_ready};
                assert(!still_ready[mode-1]);
            }
        }
        NmGpuTransport t;
        nm::Result expected={},actual={};
        assert(nm::rectangle(cpu,v,box,style,expected));
        style.backend=&t;
        style.raster=nm_gpu_rect;
        assert(nm::rectangle(staged,v,box,style,actual));
        assert(t.rect_count[mode-1]==1 && a==b);
        assert(actual.written==expected.written && actual.changed==expected.changed &&
               actual.first==expected.first && actual.last==expected.last);
        style.writeMask=1;
        assert(!nm_gpu_rect(&t,staged,box,tl,br,style,actual));
        style.writeMask=15;
        t.draw_busy=1;
        assert(!nm_gpu_rect(&t,staged,box,tl,br,style,actual));
    }
    puts("PASS staged RGBA/BGRA, clip, blend, row padding and atomic fallback on simulated failure");
    {
        constexpr unsigned width=1242, height=2208, stride=1280;
        std::vector<uint32_t> target(stride*height,0xdeadbeef);
        nm::Image surface{(uint8_t*)target.data(),4*target.size(),4*stride,width,height,80};
        NmGpuTransport t;
        nm::Style style;
        nm::Bounds box{0,0,width,height};
        nm::Vertex tl={0,0,0,0,0,0,0xff010203}, br={width*256,height*256,0,0,0,0,0xff010203};
        nm::Result r={};
        t.target.mapping.bytes-=4096;
        assert(!nm_gpu_rect(&t,surface,box,tl,br,style,r));
        t.target.mapping.bytes+=4096;
        assert(nm_gpu_rect(&t,surface,box,tl,br,style,r));
        assert(r.written==width*height && r.changed==width*height);
        tl.color=br.color=0x80402010;
        assert(nm_gpu_rect(&t,surface,box,tl,br,style,r));
        assert(r.written==width*height && r.changed==width*height);
        const unsigned expected=nm::over(tl.color,0xff010203);
        for (unsigned y=0;y<height;++y) for (unsigned x=0;x<stride;++x)
            assert(target[y*stride+x]==(x<width?expected:0xdeadbeef));
        assert(t.rect_count[0]==1 && t.rect_count[2]==1);
    }
    puts("PASS 1242x2208 fill and source-over, 5120-byte pitch, short allocation fallback");
    NmGpuTransport tr;
    nm_probe_scaling(tr);
    assert(tr.scale_ready[0] && tr.scale_ready[1]);
    auto scaled=[&](unsigned sw,unsigned sh,unsigned dw,unsigned dh,bool blend) {
        std::vector<uint32_t> source(sw*sh), a(dw*dh,0xff531230), b=a;
        for(unsigned i=0;i<sw*sh;++i)
            source[i]=nm::modulate(0xff000000|((i*4372107)&0xffffff),((i*61)&255)*0x01010101);
        nm::Image src{(uint8_t*)source.data(),source.size()*4,sw*4,sw,sh,70};
        nm::Image cpu{(uint8_t*)a.data(),a.size()*4,dw*4,dw,dh,80};
        nm::Image staged{(uint8_t*)b.data(),b.size()*4,dw*4,dw,dh,80};
        auto vert=[&](int x,int y) {
            return nm::Vertex{x*(int)dw*256,y*(int)dh*256,float(x*sw),float(y*sh),0,0,~0U};
        };
        nm::Vertex q[]={vert(0,0),vert(1,0),vert(0,1),vert(1,0),vert(1,1),vert(0,1)};
        nm::Bounds box{0,0,(int)dw,(int)dh};
        nm::Style style{&src}; style.blend=blend;
        nm::Result r={},s={};
        assert(nm::rectangle(cpu,q,box,style,r));
        assert(nm_gpu_rect(&tr,staged,box,q[0],q[4],style,s));
        assert(a==b && r.first==s.first && r.last==s.last && r.changed==s.changed && r.written==s.written);
    };
    scaled(180,180,168,168,true);
    scaled(1242,2208,1080,1920,false);
    assert(tr.rect_count[4]==2 && tr.rect_count[5]==2);
    puts("PASS scaled icon and full display with separate horizontal and vertical rounding");
    scaled(1,1,39,29,true);
    scaled(1,19,39,29,false);
    assert(nm_scale_axis(1.499f,2)==256);
    assert(nm_scale_axis(-2.0f,2)==0 && nm_scale_axis(99.0f,2)==512);
    {
        // Flipped and clipped. The backing rows are wider than the visible
        // area and so is the private GPU stride. Never publish on any fault.
        constexpr unsigned sw=54,sh=32,dw=45,dh=41,stride=53;
        std::vector<uint32_t> texels(sw*sh), baseline(stride*dh,0xff354152), cpu=baseline, gpu=baseline;
        for(unsigned i=0;i<sw*sh;++i)
            texels[i]=nm::modulate(0xff000000|((i*55555)&0xffffff),((19+i*59)&255)*0x01010101);
        nm::Image src{(uint8_t*)texels.data(),texels.size()*4,sw*4,sw,sh,80};
        nm::Image reference{(uint8_t*)cpu.data(),cpu.size()*4,stride*4,dw,dh,70};
        nm::Image actual{(uint8_t*)gpu.data(),gpu.size()*4,stride*4,dw,dh,70};
        auto vert=[](int x,int y) {
            return nm::Vertex{x*45*256,y*41*256,60.0f-x*65.25f,39.0f-y*46.5f,0,0,~0U};
        };
        nm::Vertex q[]={vert(0,0),vert(1,0),vert(0,1),vert(1,0),vert(1,1),vert(0,1)};
        nm::Bounds box{3,2,44,37};
        for (bool blend : {false,true}) {
            nm::Style style{&src}; style.blend=blend;
            nm::Result result={};
            for(int failure=1;failure<=5;++failure) {
                NmGpuTransport t;
                t.failure=failure;
                assert(!nm_gpu_rect(&t,actual,box,q[0],q[4],style,result));
                assert(gpu==baseline && !result.written && !result.changed);
                if(failure>=3) {
                    assert(!t.scale_ready[blend] && t.scale_ready[!blend] && t.copy_over_ready);
                    t.failure=0;
                    assert(!nm_gpu_rect(&t,actual,box,q[0],q[4],style,result));
                }
            }
            NmGpuTransport t;
            t.source.mapping.bytes=8192; // pixels fit but the axis tables do not
            assert(!nm_gpu_rect(&t,actual,box,q[0],q[4],style,result) && gpu==baseline);
            t.source.mapping.bytes=sizeof input;
            nm::Result expected={};
            assert(nm::rectangle(reference,q,box,style,expected));
            assert(nm_gpu_rect(&t,actual,box,q[0],q[4],style,result));
            assert(cpu==gpu && result.first==expected.first && result.last==expected.last &&
                   result.written==expected.written && result.changed==expected.changed);
            std::copy(baseline.begin(),baseline.end(),cpu.begin());
            std::copy(baseline.begin(),baseline.end(),gpu.begin());
        }
        puts("PASS clipped and reversed scaling, weight 256, channel order, axis bounds and fail-closed writes");
    }
    {
        // Zero-copy sub-rect copy/blend: verify src & dst cache sync, NEAREST flag, and fallback on src sync failure.
        constexpr unsigned w=192, h=128, pitch=1024;
        alignas(4096) uint8_t src_buf[pitch*h]={};
        alignas(4096) uint8_t dst_buf[pitch*h]={};
        alignas(4096) uint8_t ref_buf[pitch*h]={};
        nm::Image src{src_buf,sizeof src_buf,pitch,w,h,80,7U};
        nm::Image dst{dst_buf,sizeof dst_buf,pitch,w,h,80,8U};
        nm::Image ref{ref_buf,sizeof ref_buf,pitch,w,h,80,8U};
        for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
            src.write(x,y,nm::argb((x*3)&255,(y*5)&255,(x+y)&255,0xc0));
            dst.write(x,y,0xff203040U);
            ref.write(x,y,0xff203040U);
        }
        auto vert=[](int x,int y) {
            return nm::Vertex{x*256,y*256,float(x-16),float(y-12),0,0,~0U};
        };
        nm::Vertex q[]={vert(20,16),vert(148,16),vert(20,96),vert(148,16),vert(148,96),vert(20,96)};
        nm::Bounds box{20,16,148,96};
        nm::Style style{&src}; style.blend=true;
        nm::Result er={}, ar={};
        assert(nm::rectangle(ref,q,box,style,er));
        NmGpuTransport zt;
        zt.allow_zc=true;
        assert(nm_gpu_rect(&zt,dst,box,q[0],q[4],style,ar));
        assert(zt.zc_hits==1 && zt.sync_src_calls==1 && zt.sync_dst_calls==2 && zt.last_nearest);
        assert(memcmp(dst_buf,ref_buf,sizeof dst_buf)==0);
        // Verify graceful fallback to staging source when imported src sync fails
        memcpy(dst_buf,ref_buf,sizeof dst_buf);
        for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
            dst.write(x,y,0xff203040U);
            ref.write(x,y,0xff203040U);
        }
        assert(nm::rectangle(ref,q,box,style,er));
        zt.fail_src_sync=true;
        assert(nm_gpu_rect(&zt,dst,box,q[0],q[4],style,ar));
        assert(zt.zc_hits==2 && zt.sync_src_calls==1 && zt.sync_dst_calls==4);
        assert(memcmp(dst_buf,ref_buf,sizeof dst_buf)==0);
        puts("PASS zero-copy sub-rect cache sync, NEAREST flag, and src sync fallback");
    }
    {
        // Stage A2: Zero-copy hardware bilinear scaling (CopyFS + 0x12a) works even when
        // compute scaling scale_ready={false,false}, including RGBA16Float 256x1 horizontal
        // & 90-degree rotated vertical (reversed) gradients and Y-flipped 2D textures.
        constexpr unsigned dw=192, dh=128, dpitch=1024;
        alignas(4096) uint8_t dst_buf[dpitch*dh]={}, ref_buf[dpitch*dh]={};
        nm::Image dst{dst_buf,sizeof dst_buf,dpitch,dw,dh,80,9U};
        nm::Image ref{ref_buf,sizeof ref_buf,dpitch,dw,dh,80,9U};
        // 1) 2D upscaling (Y-flipped, blended) with scale_ready={false,false}
        constexpr unsigned sw=48, sh=32;
        std::vector<uint32_t> tex(sw*sh);
        for (unsigned i=0;i<sw*sh;++i)
            tex[i]=nm::modulate(0xff000000U|((i*1315423911U)&0xffffffU),((40+(i*29))&255U)*0x01010101U);
        nm::Image src{(uint8_t*)tex.data(),tex.size()*4,sw*4,sw,sh,80};
        dst.clear(0xff102030U); ref.clear(0xff102030U);
        auto v2d=[](int x,int y,float u,float v){ return nm::Vertex{x*256,y*256,u,v,0,0,~0U}; };
        nm::Vertex q2[]={v2d(16,12,0.f,(float)sh),v2d(176,12,(float)sw,(float)sh),v2d(16,108,0.f,0.f),
                         v2d(176,12,(float)sw,(float)sh),v2d(176,108,(float)sw,0.f),v2d(16,108,0.f,0.f)};
        nm::Bounds b2{16,12,176,108};
        nm::Style st{&src}; st.blend=true;
        nm::Result er={}, ar={};
        assert(nm::rectangle(ref,q2,b2,st,er));
        NmGpuTransport zt;
        zt.allow_zc=true;
        zt.scale_ready[0]=zt.scale_ready[1]=false;
        st.backend=&zt; st.raster=nm_gpu_rect;
        assert(nm::rectangle(dst,q2,b2,st,ar));
        assert(zt.zc_hits==1 && !zt.last_nearest && zt.last_src_w==sw && zt.last_src_h==sh);
        assert(memcmp(dst_buf,ref_buf,sizeof dst_buf)==0);
        // 2) 256x1 RGBA16Float (format 115) 90-degree rotated reversed vertical gradient
        uint16_t grad[256*4]={};
        for (unsigned i=0;i<256;++i) {
            // Simple half-float encoding for 0.0 .. 0.5 alpha ramp
            uint16_t a16=(i==0)?0x0000U:(uint16_t)(0x3800U-(255U-i)*4U);
            grad[i*4+0]=0x0000U; grad[i*4+1]=0x0000U; grad[i*4+2]=0x0000U; grad[i*4+3]=a16;
        }
        nm::Image g16{(uint8_t*)grad,sizeof grad,sizeof grad,256,1,115};
        assert(g16.readable() && !g16.valid());
        dst.clear(0xff8899aaU); ref.clear(0xff8899aaU);
        // Rotated 90 deg reversed: top edge u=256, bottom edge u=0 (dark at top, transparent at bottom)
        nm::Vertex qr[]={v2d(0,0,256.f,0.f),v2d((int)dw,0,256.f,1.f),v2d(0,(int)dh,0.f,0.f),
                         v2d((int)dw,0,256.f,1.f),v2d((int)dw,(int)dh,0.f,1.f),v2d(0,(int)dh,0.f,0.f)};
        nm::Bounds br{0,0,(int)dw,(int)dh};
        nm::Style sg{&g16}; sg.blend=true;
        // Reference via general triangle() directly (without rectangle transpose)
        nm::Result tr_ref={}, tr_gpu={}, tr_cpu={};
        nm::triangle(ref,qr[0],qr[1],qr[2],br,sg,1.f,tr_ref);
        nm::triangle(ref,qr[3],qr[4],qr[5],br,sg,1.f,tr_ref);
        // GPU hardware bilinear path via rectangle() transpose
        sg.backend=&zt; sg.raster=nm_gpu_rect;
        assert(nm::rectangle(dst,qr,br,sg,tr_gpu));
        assert(zt.zc_hits==2 && !zt.last_nearest && zt.last_src_w==1 && zt.last_src_h==256);
        assert(memcmp(dst_buf,ref_buf,sizeof dst_buf)==0);
        // CPU 1D LUT fallback (no GPU)
        dst.clear(0xff8899aaU);
        sg.backend=nullptr; sg.raster=nullptr;
        assert(nm::rectangle(dst,qr,br,sg,tr_cpu));
        assert(memcmp(dst_buf,ref_buf,sizeof dst_buf)==0);
        puts("PASS Stage A2 zero-copy HW bilinear scaling (0x12a), Y-flip, and 256x1 RGBA16Float vertical gradient");
    }
}
