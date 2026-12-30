#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "../nm_quad.hpp"

using namespace nm;
using Data = std::vector<uint8_t>;

static Data load(const std::string &path) {
    std::ifstream file(path,std::ios::binary);
    assert(file.is_open());
    return {std::istreambuf_iterator<char>(file),{}};
}

struct Recorded {
    Data vb,ib;
    Stream stream;
    Recorded(const std::string &dir, int seq) :
        vb(load(dir+"/"+std::to_string(seq)+".vb")), ib(load(dir+"/"+std::to_string(seq)+".ib")),
        stream{{vb.data(),vb.size()},{ib.data(),ib.size()},0,0,0,
               ib.empty()?vb.size()/48:ib.size()/2,ib.empty()?0U:2U} {}
};

struct Surface {
    Data storage;
    Image view;
    Clip clip;
    Surface(size_t w, size_t h, size_t pitch, size_t fmt=80)
        : storage(pitch*h+32,0xa5),view{storage.data()+16,pitch*h,pitch,w,h,fmt},clip{0,0,w,h} {
        assert(view.valid());
        view.clear(0);
    }
    ~Surface() {
        for (int i=0;i<16;++i) {
            assert(storage[i]==0xa5 && storage[storage.size()-1-i]==0xa5);
        }
        for (size_t y=0;y<view.height;++y)
            for (size_t x=view.width*(view.alpha()?1:4);x<view.pitch;++x)
                assert(view.data[y*view.pitch+x]==0xa5);
    }
};

struct Raw {
    float x,y,z=0,w=1,u=0,v=0,s=0,t=0;
    uint16_t cr=0x3c00,cg=0x3c00,cb=0x3c00,ca=0x3c00;
    uint64_t extra=0;
};
static_assert(sizeof(Raw)==48);
static void layout() {
    assert(row_stride(1242,2208,4,1280,0xb00000,true)==5120);
    assert(row_stride(1080,1920,4,1152,0x800000,true)==4320);
    assert(row_stride(1080,1920,4,1152,4608*1920,true)==4608);
    assert(!row_stride(1080,1920,4,1152,4320*1920-1,true));
    assert(!row_stride(1080,1920,4,1152,0x800000,false));
    assert(row_stride(451,62,1,512,512*62,true)==512);
    assert(!row_stride(SIZE_MAX,2,4,1,SIZE_MAX,true));
    assert(!row_stride(4,0,1,4,4,true));
    assert(!region(4,4,SIZE_MAX,0,3,1));
    assert(region(4,4,1,1,3,3));
    assert(!transfer(24,2,4,95,0));
    assert(transfer(24,2,4,104,200));
    assert(!transfer(24,2,4,104,199));
    assert(!transfer(24,2,4,SIZE_MAX,0));
    assert(transfer(24,1,4,0,0));
    assert(half_byte(0x3c00)==255 && half_byte(0x3800)==128 && half_byte(0xbc00)==0);
    assert(half_byte(0x7e00)==0 && half_byte(0x0001)==0 && half_byte(0x7c00)==255);
    assert(color_mask(8)==0xff0000 && color_mask(1)==0xff000000);
    assert(over(0xff000000,0xffffffff)==0xff000000);
    assert(over(0x80000000,0xffffffff)==0xff7f7f7f);
    assert(over(0x80800000,0xff0000ff)==0xff80007f);
    assert(interpolate(0xff00ff00,0xffff0000,128)==0xff808000);
    puts("PASS surface capacities, clipping, half colors, premultiplied source-over");
}

static void simple() {
    Surface dst(4,4,21), src(2,2,12,70), mask(2,2,3,1);
    src.view.write(0,0,0xff1b9cf7);
    assert(src.view.raw(0,0)==0xfff79c1b);
    src.view.write(1,0,0xff00ff00);
    src.view.write(0,1,0xff000000);
    src.view.write(1,1,0x00000000);
    assert(sample(src.view,1.5,1.5)==0 && sample(src.view,-40,-99)==0xff1b9cf7);
    assert(sample(src.view,40,1)==0x80008000);
    Raw v[]={{0,0,0,1,1,0},{2,0,0,1,0,0},{2,2,0,1,0,1},{0,2,0,1,1,1}};
    uint32_t ix[]={0,1,2,2,3,0};
    Data vb(1+sizeof v),ib(3+sizeof ix);
    memcpy(vb.data()+1,v,sizeof v);
    memcpy(ib.data()+3,ix,sizeof ix);
    Stream s{{vb.data(),vb.size()},{ib.data(),ib.size()},1,3,0,6,4};
    Style style{&src.view};
    dst.view.clear(0xffffffff);
    Batch b=draw(dst.view,dst.clip,s,style);
    assert(b.drawn==1 && b.written==3 && b.changed==3);
    assert(dst.view.read(0,0)==0xff00ff00 && dst.view.read(1,0)==0xff1b9cf7);
    assert(dst.view.read(0,1)==0xffffffff && dst.view.read(1,1)==0xff000000);
    mask.view.clear(0x80000000);
    style.source=&mask.view;
    for (Raw &r:v) r.cr=r.cg=r.cb=0;
    memcpy(vb.data()+1,v,sizeof v);
    dst.view.clear(0xffffffff);
    b=draw(dst.view,{1,0,5,1},s,style);
    assert(b.written==1 && dst.view.read(1,0)==0xff7f7f7f && dst.view.read(0,0)==0xffffffff);
    assert(!draw(dst.view,{SIZE_MAX,0,2,2},s,style).written);
    style.source=nullptr;
    style.writeMask=8;
    assert(draw(dst.view,dst.clip,s,style).written==4);
    assert(dst.view.read(0,0)==0xff00ffff);
    style.writeMask=0;
    assert(!draw(dst.view,dst.clip,s,style).written);
    style.writeMask=15;
    style.source=&dst.view;
    assert(draw(dst.view,dst.clip,s,style).invalid==1);
    style.source=nullptr;
    s.indexOffset=SIZE_MAX;
    assert(!s.valid());
    s.indexOffset=3;
    --s.indices.length;
    assert(!s.valid());
    ++s.indices.length;
    s.indexSize=3;
    assert(!s.valid());
    s.indexSize=4;
    ix[5]=UINT32_MAX;
    memcpy(ib.data()+3,ix,sizeof ix);
    assert(draw(dst.view,dst.clip,s,style).invalid==1);
    ix[5]=0;
    memcpy(ib.data()+3,ix,sizeof ix);
    v[3].x=NAN;
    memcpy(vb.data()+1,v,sizeof v);
    assert(draw(dst.view,dst.clip,s,style).invalid==1);
    v[3].x=0; v[3].u=NAN;
    memcpy(vb.data()+1,v,sizeof v);
    assert(draw(dst.view,dst.clip,s,style).written==4);
    style.source=&src.view;
    assert(draw(dst.view,dst.clip,s,style).invalid==1);
    puts("PASS unaligned offsets, UInt32, flipped UVs, A8, scissor, write masks, invalid streams");
}

static void independent() {
    Surface dst(16,2,72), src(8,1,32,70);
    Raw vertices[32]={};
    uint16_t ix[49]={};
    for (int i=0;i<8;++i) {
        float x=(float)(i*2), u=(float)i/8;
        Raw *v=vertices+i*4;
        v[0]={x,0,0,1,u,0}; v[1]={x+2,0,0,1,u+0.125f,0};
        v[2]={x+2,2,0,1,u+0.125f,1}; v[3]={x,2,0,1,u,1};
        uint16_t ids[6]={0,1,2,2,3,0};
        for (int j=0;j<6;++j) ix[1+i*6+j]=ids[j]+i*4;
        src.view.write(i,0,argb(i*32,0,0,255));
    }
    Stream stream{{(uint8_t *)vertices,sizeof vertices},{(uint8_t *)ix,sizeof ix},0,2,0,48,2};
    Style texture{&src.view};
    assert(perimeter(stream)==Corners::None);
    auto b=draw(dst.view,dst.clip,stream,texture);
    assert(b.drawn==8 && b.written==32 && b.changed==32 && !b.invalid && !b.empty);
    assert(dst.view.read(0,0)==0xff000000 && dst.view.read(15,0)==0xffe00000);
    for (int x=1;x<16;++x) assert(dst.view.read(x,1)>=dst.view.read(x-1,1));
    // Corrupt only the last reference in quad 2, keeping group 7 valid.
    ix[1+2*6+5]=32;
    b=draw(dst.view,dst.clip,stream,texture);
    assert(b.invalid==1 && b.drawn==7 && b.written==28 && !b.changed);
    stream.count=47;
    assert(!stream.valid());
    stream.count=48;
    stream.vertexOffset=SIZE_MAX;
    assert(draw(dst.view,dst.clip,stream,texture).invalid==8);
    puts("PASS generic eight-sprite atlas, shared binding and independent invalid index recovery");
}

static void edges() {
    Surface dst(8,8,32);
    Raw v[]={{50,50},{4,0},{8,4},{4,8},{4,8},{0,4},{4,0}};
    for (Raw &r:v) { r.ca=r.cr=0x3800; r.cg=r.cb=0; }
    Stream s{{(uint8_t *)v,sizeof v},{},0,0,1,6,0};
    auto b=draw(dst.view,dst.clip,s,Style{});
    assert(b.drawn==1 && b.written==32 && b.changed==32);
    for (int y=0;y<8;++y)
        for (int x=0;x<8;++x) {
            uint32_t px=dst.view.read(x,y);
            assert(px==0 || px==0x80800000);
        }
    std::swap(v[1],v[3]); std::swap(v[4],v[6]);
    dst.view.clear(0);
    b=draw(dst.view,dst.clip,s,Style{});
    assert(b.written==32 && b.changed==32);
    s.start=SIZE_MAX;
    assert(!s.valid());
    s.start=2;
    assert(!s.valid());
    puts("PASS non-indexed vertexStart, both windings, sloping edges and single alpha coverage");
}

static void effects(const std::string &dir) {
    Surface indicator(96,64,384);
    auto fixture=[&](int seq,const char *kind) {
        return load(dir+"/"+std::to_string(seq)+"-"+kind+".vb");
    };
    for(int seq:{1,3}) {
        Style style;
        assert(project(style,fixture(seq,"matrix").data(),0,0,96,64));
        assert(magnitude(style.dx-4)<0.001f && magnitude(style.dy-4)<0.001f);
        Data spans=fixture(seq,"spans");
        Stream s{{spans.data(),spans.size()},{},0,0,0,spans.size()/16,0};
        auto result=draw_spans(indicator.view,{0,0,93,64},s,style);
        assert(result.written && result.changed);
        s.count+=2;
        assert(!draw_spans(indicator.view,indicator.clip,s,style).written);
    }
    assert(indicator.view.read(10,4)==0x05050505);
    assert(indicator.view.read(81,17)==0 && indicator.view.read(82,17)!=0);
    Surface plane(304,64,1216), small(64,64,256);
    Style style{&plane.view};
    assert(project(style,fixture(25,"matrix").data(),0,0,304,64));
    assert(magnitude(style.dx+4)<0.001f && magnitude(style.dy+485)<0.001f);
    texture_coords(style,fixture(36,"texture").data());
    assert(!style.normalized && style.du==0 && style.dv==-60);
    assert(project(style,fixture(31,"matrix").data(),0,0,64,64));
    assert(magnitude(style.dx-1)<0.001f && magnitude(style.dy+59)<0.001f);
    style.filter=Filter::Box8;
    assert(filter_constants(style,fixture(31,"uniforms").data()));
    plane.view.clear(0xff000000);
    // The Box8 constants after the offsets may hold a stale color
    // matrix. Only the preceding framebuffer-fetch draw should apply it.
    assert(filtered(style,10,10)==0xff000000);
    ColorMatrix m;
    uint32_t matrix[]={0xb1713e85,0xb894b171,0xb8943ce9,0xab65ab65,0x2d1f3ef8,0x2d1f2d1f};
    assert(m.parse((uint8_t*)matrix));
    assert(m.apply(0xff000000)==0xff141414 && m.apply(0xff808080)==0xff949494);
    assert(m.apply(0)==0 && m.apply(0x80800000)==0x80800000);
    assert(m.apply(0xff00ff00)==0xff00ff00);
    matrix[0]=0x7c003e85;
    assert(!m.parse((uint8_t*)matrix));
    memset(matrix,0,sizeof matrix);
    assert(!m.parse((uint8_t*)matrix));
    style.source=&small.view;
    small.view.clear(0xff554433);
    style.filter=Filter::Blur19;
    for (int n:{33,34}) {
        auto data=fixture(n,"uniforms");
        assert(filter_constants(style,data.data()));
        assert(style.tap[0][n==33?0:1]>0.6f && style.tap[0][n==33?1:0]==0);
        assert(filtered(style,30,30)==0xff554433);
        assert(filtered(style,-1,71)==0xff554433);
        memset(data.data(),0,data.size());
        assert(!filter_constants(style,data.data()));
    }
    puts("PASS recorded line spans, orthographic projection, texture origin, box and paired blur samples");
}

static void coverage_layers(const std::string &dir) {
    // The observed gradient uses U for screen Y, running from 1 to 0.
    // Use deliberately unaligned storage and a nonblack background.
    Recorded ramp(dir,7), shadow(dir,8), glyph(dir,9);
    Data bytes(2049,0);
    uint16_t first[] = {0,0,0,0}, last[] = {0x3800,0,0,0x3800};
    memcpy(bytes.data()+1,first,8);
    memcpy(bytes.data()+1+255*8,last,8);
    Image gradient{bytes.data()+1,2048,2048,256,1,115};
    assert(gradient.readable() && !gradient.valid());
    assert(gradient.read(255,0)==0x80800000);
    assert(sample(gradient,255,0.5f)==0x40400000);
    gradient.capacity--;
    assert(!gradient.readable());
    gradient.capacity++;
    gradient.pitch--;
    assert(!gradient.readable());
    gradient.pitch++;
    Surface dst(1242,710,5120), mask(523,134,576,1);
    const uint32_t bg=0xff204080;
    dst.view.clear(bg);
    Vertex v[6];
    assert(read_six(ramp.stream,0,v) && coverage_layer(gradient,v));
    auto b=draw(dst.view,dst.clip,ramp.stream,Style{&gradient});
    assert(b.drawn==1 && b.changed>0 && !b.invalid);
    assert(dst.view.read(621,0)==over(0x80800000,bg));
    assert(dst.view.read(621,299)==bg);
    assert(read_six(shadow.stream,0,v) && coverage_layer(mask.view,v));
    assert(read_six(glyph.stream,0,v) && !coverage_layer(mask.view,v));
    mask.view.write(1,0,0x4d000000);
    b=draw(dst.view,dst.clip,shadow.stream,Style{&mask.view});
    assert(b.changed==1 && dst.view.read(134,576)==bg);
    assert(dst.view.read(135,576)==over(0x4d000000,bg));
    assert(draw(gradient,dst.clip,ramp.stream,Style{}).invalid);
    puts("PASS recorded gradient, RGBA16Float source bounds and shadow coverage over color");
}

static void replay(const std::string &dir) {
    Surface dst(1242,2208,5120), final(1080,1920,4320);
    Recorded black(dir,4), label(dir,9), interior(dir,10), frame(dir,11), dock(dir,36), flat(dir,35), resolve(dir,43);
    Style solid;
    auto b=draw(dst.view,dst.clip,black.stream,solid);
    assert(b.written==1242*2208 && b.changed==b.written && dst.view.read(1241,2207)==0xff000000);
    assert(draw(dst.view,dst.clip,black.stream,solid).changed==0);
    assert(perimeter(frame.stream)==Corners::Primary && perimeter(dock.stream)==Corners::Secondary);
    Vertex actual[6];
    assert(read_six(interior.stream,0,actual) && signed_center(actual) && !normalized_coords(actual));
    assert(circular_shape(interior.stream)==Corners::None);
    assert(circular_shape(frame.stream)==Corners::None);
    assert(circular_shape(dock.stream)==Corners::None);
    assert(read_six(label.stream,0,actual) && !signed_center(actual) && normalized_coords(actual));
    assert(read_six(resolve.stream,0,actual) && !normalized_coords(actual));
    assert(draw(dst.view,dst.clip,interior.stream,solid).written==381*381);
    solid.corners=perimeter(frame.stream);
    b=draw(dst.view,dst.clip,frame.stream,solid);
    assert(b.drawn==8 && !b.invalid && !b.empty && b.changed==b.written && b.written>20000);
    assert(dst.view.read(183,183)==0xff000000 && dst.view.read(394,183)==0xffffffff);
    for (int y=183;y<606;++y) {
        bool seen=false, past=false;
        for (int x=183;x<606;++x) {
            bool hasColor=dst.view.read(x,y)!=0xff000000;
            if (hasColor) { assert(!past); seen=true; }
            else if (seen) past=true;
        }
        assert(seen);
    }
    for (int x=183;x<606;++x) assert(dst.view.read(x,395)==0xffffffff);
    for (int y=183;y<606;++y) assert(dst.view.read(395,y)==0xffffffff);
    printf("PASS actual widget: %u quads, %llu pixels incl. corners and sloped edges\n",b.drawn,(unsigned long long)b.changed);
    assert(draw(dst.view,dst.clip,flat.stream,Style{}).empty==1);
    solid.corners=perimeter(dock.stream);
    uint32_t degenerate=0;
    b=draw(dst.view,dst.clip,dock.stream,solid,[&](size_t n,const Quad &q) {
        if (q.status==Status::Empty) {
            Vertex piece[6];
            assert(read_six(dock.stream,6*n,piece));
            for (const auto &pt:piece) assert(pt.y==2067*256);
            assert(q.box.top==q.box.bottom && q.box.top==2067);
            degenerate|=1U<<n;
        }
        else assert(q.pixels.changed>0);
    });
    assert(b.drawn==6 && b.empty==2 && !b.invalid && degenerate==0x60);
    assert(dst.view.read(21,1947)==0xff000000 && dst.view.read(620,2186)==0xffffffff);
    assert(dst.view.read(620,2067)==0xffffffff && dst.view.read(620,2066)==0xffffffff);
    printf("PASS actual Dock: 6 visible, 2 collapsed, %llu pixels incl. last edge\n",(unsigned long long)b.changed);
    frame.ib[10]=0xff; frame.ib[11]=0xff;
    b=draw(dst.view,dst.clip,frame.stream,Style{});
    assert(b.invalid==1 && b.drawn==7);
    Surface glyph(451,62,512,1);
    glyph.view.write(24,17,0xff000000);
    Style textStyle{&glyph.view};
    b=draw(dst.view,dst.clip,label.stream,textStyle);
    assert(b.written==1 && b.changed==1 && dst.view.read(194,629)==0xffffffff);
    Style blit{&dst.view};
    blit.tint=false; blit.normalized=false; blit.blend=false;
    b=draw(final.view,final.clip,resolve.stream,blit);
    assert(b.written==1080*1920 && final.view.read(1079,1919)==0xff000000);
    assert(final.view.read(343,343)==0xffffffff && final.view.read(300,1800)==0xffffffff);
    puts("PASS real index lists, exact 16-vertex buffers, late bad index isolation and 5120 -> 4320 resolve");
}
static void circular_shapes() {
    // 1. Single indexed quad (-1,-1)..(1,1) representing a Calculator circular button
    Surface dst(64,64,256);
    dst.view.clear(0xff000000);
    Raw cv[] = {
        {0,0,0,1,-1,-1}, {64,0,0,1,1,-1}, {64,64,0,1,1,1}, {0,64,0,1,-1,1}
    };
    uint16_t ci[] = {0,1,2,2,3,0};
    Stream cs{{(uint8_t*)cv,sizeof cv},{(uint8_t*)ci,sizeof ci},0,0,0,6,2};
    assert(perimeter(cs)==Corners::None);
    assert(circular_shape(cs)==Corners::Primary);
    Style style;
    style.corners=circular_shape(cs);
    style.circular=true;
    auto b=draw(dst.view,dst.clip,cs,style);
    assert(b.drawn==1 && !b.invalid && b.changed>2000 && b.changed<4096);
    assert(dst.view.read(32,32)==0xffffffff); // center filled
    assert(dst.view.read(0,0)==0xff000000 && dst.view.read(63,0)==0xff000000);
    assert(dst.view.read(0,63)==0xff000000 && dst.view.read(63,63)==0xff000000);
    // Symmetry
    assert(dst.view.read(32,4)==dst.view.read(32,59));
    assert(dst.view.read(4,32)==dst.view.read(59,32));

    // 2. Non-indexed count==6 secondary UV (-1..1) capsule/circle
    Raw cv2[] = {
        {0,0,0,1,0,0,-1,-1}, {64,0,0,1,0,0,1,-1}, {64,32,0,1,0,0,1,1},
        {64,32,0,1,0,0,1,1}, {0,32,0,1,0,0,-1,1}, {0,0,0,1,0,0,-1,-1}
    };
    Stream cs2{{(uint8_t*)cv2,sizeof cv2},{},0,0,0,6,0};
    assert(circular_shape(cs2)==Corners::Secondary);

    // 3. 4-corner indexed count==24 circle/capsule
    Raw qv[] = {
        {0,0,0,1,-1,-1}, {32,0,0,1,0,-1}, {32,32,0,1,0,0}, {0,32,0,1,-1,0},
        {32,0,0,1,0,-1}, {64,0,0,1,1,-1}, {64,32,0,1,1,0}, {32,32,0,1,0,0},
        {32,32,0,1,0,0}, {64,32,0,1,1,0}, {64,64,0,1,1,1}, {32,64,0,1,0,1},
        {0,32,0,1,-1,0}, {32,32,0,1,0,0}, {32,64,0,1,0,1}, {0,64,0,1,-1,1},
    };
    uint16_t qi[24];
    for (int q=0;q<4;++q) {
        uint16_t o=q*4;
        qi[q*6+0]=o; qi[q*6+1]=o+1; qi[q*6+2]=o+2;
        qi[q*6+3]=o+2; qi[q*6+4]=o+3; qi[q*6+5]=o;
    }
    Stream qs{{(uint8_t*)qv,sizeof qv},{(uint8_t*)qi,sizeof qi},0,0,0,24,2};
    assert(circular_shape(qs)==Corners::Primary);
    dst.view.clear(0xff000000);
    style.corners=Corners::Primary;
    style.circular=true;
    b=draw(dst.view,dst.clip,qs,style);
    assert(b.drawn==4 && !b.invalid && b.changed>2000 && b.changed<4096);
    assert(dst.view.read(32,32)==0xffffffff);
    assert(dst.view.read(0,0)==0xff000000 && dst.view.read(63,63)==0xff000000);

    // 4. 6-quad indexed count==36 capsule (4 corners + 2 middle edges)
    Raw pv[24]={};
    memcpy(pv, qv, sizeof qv);
    pv[16]={32,0,0,1,0,-1}; pv[17]={64,0,0,1,0,-1}; pv[18]={64,64,0,1,0,1}; pv[19]={32,64,0,1,0,1};
    pv[20]={64,0,0,1,0,-1}; pv[21]={96,0,0,1,0,-1}; pv[22]={96,64,0,1,0,1}; pv[23]={64,64,0,1,0,1};
    uint16_t pi[36];
    for (int q=0;q<6;++q) {
        uint16_t o=q*4;
        pi[q*6+0]=o; pi[q*6+1]=o+1; pi[q*6+2]=o+2;
        pi[q*6+3]=o+2; pi[q*6+4]=o+3; pi[q*6+5]=o;
    }
    Stream ps{{(uint8_t*)pv,sizeof pv},{(uint8_t*)pi,sizeof pi},0,0,0,36,2};
    assert(circular_shape(ps)==Corners::Primary);

    // 5. 9-slice indexed count==54 capsule/rounded rect (UISwitch track & Calc circle!)
    Raw ns9[16]={};
    float xs[4]={0, 12, 52, 64}, ys[4]={0, 12, 24, 36};
    float us[4]={-1, -0.655f, 0.655f, 1}, vs[4]={-1, -0.655f, 0.655f, 1};
    for (int j=0;j<4;++j)
        for (int i=0;i<4;++i)
            ns9[j*4+i]={xs[i],ys[j],0,1,us[i],vs[j]};
    uint16_t ni9[54];
    int nidx=0;
    for (int j=0;j<3;++j) {
        for (int i=0;i<3;++i) {
            uint16_t a=j*4+i, b1=a+1, c=a+5, d=a+4;
            ni9[nidx++]=a; ni9[nidx++]=b1; ni9[nidx++]=c;
            ni9[nidx++]=c; ni9[nidx++]=d;  ni9[nidx++]=a;
        }
    }
    Stream s9{{(uint8_t*)ns9,sizeof ns9},{(uint8_t*)ni9,sizeof ni9},0,0,0,54,2};
    assert(circular_shape(s9)==Corners::Primary);
    assert(signed_unit_bounds(s9));
    Surface sw(64,36,256);
    sw.view.clear(0xff000000);
    style.corners=Corners::Primary;
    style.circular=true;
    b=draw(sw.view,sw.clip,s9,style);
    assert(b.drawn==9 && !b.invalid && b.changed>1500);
    assert(sw.view.read(32,18)==0xffffffff); // center solid
    assert(sw.view.read(0,0)==0xff000000 && sw.view.read(63,35)==0xff000000); // outer corners clipped

    // 6. Reject ordinary normalized [0,1] quad and interior |u|=0.774
    Raw nv[] = {
        {0,0,0,1,0,0}, {64,0,0,1,1,0}, {64,64,0,1,1,1}, {0,64,0,1,0,1}
    };
    Stream ns{{(uint8_t*)nv,sizeof nv},{(uint8_t*)ci,sizeof ci},0,0,0,6,2};
    assert(circular_shape(ns)==Corners::None);
    assert(!signed_unit_bounds(ns));
    puts("PASS circular buttons (6/24/36/54), secondary UV, symmetry and negative guards");
}

int main(int argc,char **argv) {
    assert(argc==2);
    {
        uint8_t data[64*32*4]={};
        Image src{data,sizeof data,256,64,32,70};
        Style style; style.source=&src;
        Vertex a={-512,0,2,1,0,0,~0U}, b={2560,2048,14,9,0,0,~0U};
        uint32_t x=0,y=0;
        auto check=[&] { return direct_texels(style,{0,2,9,8},a,b,x,y); };
        assert(check() && x==4 && y==3);
        a.u=2.5f; b.u=14.5f; assert(!check());
        a.u=14; b.u=2; assert(!check());
        a.u=2; b.u=15; assert(!check());
        b.u=14; a.x++; assert(!check());
        a.x--; style.filter=Filter::Box4; assert(!check());
        style.filter=Filter::Linear; a.u=NAN; assert(!check());
    }
    layout(); simple(); independent(); edges(); effects(argv[1]); coverage_layers(argv[1]); replay(argv[1]); circular_shapes();
}
