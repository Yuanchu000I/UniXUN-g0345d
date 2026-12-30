#ifndef NM_QUAD_HPP
#define NM_QUAD_HPP
// Self-contained CPU compositor shared by the iOS plugin and host tests.
// The caller provides fixed width integer types, size_t, memcpy and memset.
namespace nm {
static inline size_t row_stride(size_t w, size_t h, size_t bpp,
                                size_t reported, size_t capacity, bool surface) {
    if (!w || !h || !bpp || !reported || w > (size_t)-1 / bpp) return 0;
    const size_t minimum = w * bpp;
    const size_t limit = capacity / h;
    if (reported >= minimum) return reported <= limit ? reported : 0;
    // The 20F66 display surfaces advertise a byte-wide plane even when
    // QuartzCore has bound a four-byte color attachment. Use the same
    // layout as the G0345D blitter. Never overlap two adjacent scanlines.
    if (!surface || bpp != 4 || reported < w || reported / w != 1) return 0;
    if (reported <= limit / 4) return reported * 4;
    return minimum <= limit ? minimum : 0;
}

static inline bool fits(size_t limit, size_t offset, size_t count) {
    return offset <= limit && count <= limit - offset;
}

static inline bool region(size_t width, size_t height, size_t x, size_t y, size_t w, size_t h) {
    return w && h && fits(width, x, w) && fits(height, y, h);
}

static inline bool transfer(size_t w, size_t h, size_t bpp, size_t pitch, size_t length) {
    if (!w || !h || !bpp || w > (size_t)-1 / bpp) return false;
    const size_t bytes = w * bpp;
    if (!length) length = (size_t)-1; // Single-plane API doesn't supply an image size.
    return length >= bytes && (h == 1 || (pitch >= bytes && h - 1 <= (length - bytes) / pitch));
}

// The QuartzCore triangle stream has a 48-byte slot-1 stride. Indices are
// relative to the current binding, not to the beginning of the buffer.
struct Bytes {
    const uint8_t *data;
    size_t length;

    const uint8_t *element(size_t offset, size_t index, size_t stride) const {
        if (!data || !stride || offset > length || index >= (length - offset) / stride) return nullptr;
        return data + offset + index * stride;
    }
};

struct Stream {
    Bytes vertices, indices;
    size_t vertexOffset, indexOffset, start, count;
    size_t indexSize; // 0 for drawPrimitives, 2 or 4 for drawIndexedPrimitives.

    bool valid() const {
        if (count == 0 || count % 6 || count > 6 * 1024) return false;
        if (indexSize == 0)
            return vertexOffset <= vertices.length && fits((vertices.length - vertexOffset) / 48, start, count);
        return (indexSize == 2 || indexSize == 4) && indices.element(indexOffset, count-1, indexSize);
    }
    const uint8_t *at(size_t n) const {
        if (n >= count) return nullptr;
        if (!indexSize) {
            if (n > (size_t)-1 - start) return nullptr;
            return vertices.element(vertexOffset, start + n, 48);
        }
        const uint8_t *p = indices.element(indexOffset, n, indexSize);
        uint32_t index = 0;
        if (!p || (indexSize != 2 && indexSize != 4)) return nullptr;
        memcpy(&index, p, indexSize);
        return vertices.element(vertexOffset, index, 48);
    }
};

static inline uint32_t byte(float f) {
    if (!(f > 0.0f)) return 0;
    return f >= 1.0f ? 255U : (uint32_t)(f * 255.0f + 0.5f);
}
static inline uint32_t half_byte(uint16_t h) {
    // All positive half subnormals round to zero in UNORM8.
    if (h < 0x0400 || h >= 0x7c01) return 0;
    if (h >= 0x3c00) return 255;
    uint32_t bits = ((uint32_t)h << 13) + (112U << 23);
    float value;
    memcpy(&value, &bits, 4);
    return byte(value);
}

static inline uint32_t argb(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    return (a << 24) | (r << 16) | (g << 8) | b;
}
static inline uint32_t swizzle(uint32_t px, uint32_t fmt) {
    if (fmt != 70 && fmt != 71) return px;
    return (px & 0xff00ff00U) | ((px & 255U) << 16) | ((px >> 16) & 255U);
}
static inline uint32_t color_mask(uint32_t mask) {
    // MTLColorWriteMaskRed is bit 3, Alpha is bit 0.
    return argb(mask & 8 ? 255 : 0, mask & 4 ? 255 : 0, mask & 2 ? 255 : 0, mask & 1 ? 255 : 0);
}
static inline uint32_t mul255(uint32_t a, uint32_t b) {
    return (a*b + 127U) / 255U;
}
static inline uint32_t channel(uint32_t c, int bit) { return (c >> bit) & 255U; }
static inline uint32_t modulate(uint32_t a, uint32_t b) {
    if (b == 0xffffffffU) return a;
    uint32_t result = 0;
    for (int bit=0; bit<32; bit+=8)
        result |= mul255(channel(a,bit), channel(b,bit)) << bit;
    return result;
}
static inline uint32_t over(uint32_t src, uint32_t dst) {
    // Both QuartzCore textures and vertex tints use premultiplied RGBA.
    const uint32_t a = src >> 24;
    if (!a) return dst;
    if (a == 255) return src;
    uint32_t result = 0;
    for (int bit=0; bit<32; bit+=8) {
        uint32_t v = channel(src,bit) + mul255(channel(dst,bit), 255U-a);
        result |= (v < 255U ? v : 255U) << bit;
    }
    return result;
}


struct Image {
    uint8_t *data;
    size_t capacity, pitch, width, height, format;
    uint32_t surface_id = 0;

    bool alpha() const { return format == 1 || format == 10; }
    bool half_rgba() const { return format == 115; }
    // RGBA16Float is sampled by QuartzCore's single-row gradient. Keep
    // stores restricted to the implemented 8-bit attachment formats.
    bool readable() const {
        return half_rgba() ? (data && width <= 16384 && height <= 16384 &&
                              row_stride(width,height,8,pitch,capacity,false)) : valid();
    }
    bool valid() const {
        const bool color = format == 70 || format == 71 || format == 80 || format == 81;
        return data && (color || alpha()) && width <= 16384 && height <= 16384 &&
               row_stride(width,height,alpha()?1:4,pitch,capacity,false);
    }
    uint32_t raw(size_t x, size_t y) const {
        const uint8_t *row = data + y * pitch;
        if (alpha()) return row[x] * 0x01010101U;
        if (half_rgba()) {
            // Convert to the same canonical UNORM8 space as half vertex
            // tints before bilinear filtering into the SDR attachment.
            uint16_t c[4];
            memcpy(c,row+x*8,sizeof c);
            return argb(half_byte(c[0]),half_byte(c[1]),half_byte(c[2]),half_byte(c[3]));
        }
        uint32_t c;
        memcpy(&c, row + x * 4, 4);
        return c;
    }
    uint32_t read(size_t x, size_t y) const {
        return swizzle(raw(x,y), (uint32_t)format);
    }
    void write(size_t x, size_t y, uint32_t c) const {
        if (half_rgba()) return;
        uint8_t *row = data + y * pitch;
        if (alpha()) {
            row[x] = (uint8_t)(format == 1 ? c >> 24 : c >> 16);
            return;
        }
        c = swizzle(c, (uint32_t)format);
        memcpy(row + x * 4, &c, 4);
    }
    void clear(uint32_t c) const {
        if (!valid()) return;
        if (!alpha() && width<=2048) {
            const uint32_t raw=swizzle(c,(uint32_t)format);
            for (size_t y=0; y<height; ++y) {
                uint8_t *row = data + y * pitch;
                if ((((uintptr_t)row) & 7U) == 0U) {
                    const uint64_t r64 = (uint64_t)raw | ((uint64_t)raw << 32);
                    volatile uint64_t *p64 = (volatile uint64_t *)row;
                    size_t i = 0, n64 = width >> 1;
                    for (; i + 4 <= n64; i += 4) {
                        p64[i] = r64; p64[i+1] = r64; p64[i+2] = r64; p64[i+3] = r64;
                    }
                    for (; i < n64; ++i) p64[i] = r64;
                    if (width & 1U) ((volatile uint32_t *)row)[width - 1] = raw;
                } else if ((((uintptr_t)row) & 3U) == 0U) {
                    volatile uint32_t *p32 = (volatile uint32_t *)row;
                    for (size_t x=0; x<width; ++x) p32[x] = raw;
                } else {
                    volatile uint8_t *b = row;
                    for (size_t x=0; x<width; ++x) {
                        b[x*4]   = (uint8_t)(raw & 0xffU);
                        b[x*4+1] = (uint8_t)((raw >> 8) & 0xffU);
                        b[x*4+2] = (uint8_t)((raw >> 16) & 0xffU);
                        b[x*4+3] = (uint8_t)((raw >> 24) & 0xffU);
                    }
                }
            }
            return;
        }
        for (size_t y=0; y<height; ++y)
            for (size_t x=0; x<width; ++x)
                write(x,y,c);
    }
};

struct Clip { size_t x, y, width, height; };
static inline int clip_end(size_t origin, size_t size, size_t bound) {
    return (int)(fits(bound, origin, size) ? origin + size : bound);
}


// 8 subpixel bits keep shared edges identical even when oppositely wound.
struct Vertex {
    int32_t x, y;
    float u, v, s, t;
    uint32_t color;
};
static inline int32_t fixed(float v) {
    return (int32_t)(v * 256.0f + (v < 0.0f ? -0.5f : 0.5f));
}
static inline bool decode(const uint8_t *p, Vertex &v) {
    if (!p) return false;
    float xy[2], uv[4];
    uint16_t rgba[4];
    memcpy(xy, p, 8);
    memcpy(uv, p+16, 16);
    memcpy(rgba, p+32, 8);
    if (!(xy[0] >= -65536 && xy[0] <= 65536 && xy[1] >= -65536 && xy[1] <= 65536))
        return false;
    v = {fixed(xy[0]),fixed(xy[1]),uv[0],uv[1],uv[2],uv[3],
         argb(half_byte(rgba[0]),half_byte(rgba[1]),half_byte(rgba[2]),half_byte(rgba[3]))};
    return true;
}
static inline bool usable_uv(float u) { return u >= -65536.0f && u <= 65536.0f; }

static inline int64_t cross(const Vertex &a, const Vertex &b, int32_t x, int32_t y) {
    return (int64_t)(b.x-a.x)*(y-a.y) - (int64_t)(b.y-a.y)*(x-a.x);
}
static inline bool top_left(const Vertex &a, const Vertex &b) {
    return a.y > b.y || (a.y == b.y && a.x < b.x);
}
static inline int32_t smaller(int32_t a, int32_t b) { return a < b ? a : b; }
static inline int32_t larger(int32_t a, int32_t b) { return a > b ? a : b; }
static inline int32_t first_pixel(int32_t fixed_coord) {
    // First visible pixel whose center lies on or beyond the edge.
    return fixed_coord <= 128 ? 0 : (fixed_coord + 127) / 256;
}

struct Bounds { int32_t left, top, right, bottom; };
static inline Bounds clipped(const Image &dst, Clip clip) {
    if (clip.x >= dst.width || clip.y >= dst.height) return {};
    return {(int32_t)clip.x, (int32_t)clip.y, clip_end(clip.x,clip.width,dst.width),
            clip_end(clip.y,clip.height,dst.height)};
}
static inline Bounds bounds(const Vertex *v, unsigned n, Bounds clip) {
    int32_t x0=v[0].x, x1=x0, y0=v[0].y, y1=y0;
    for (unsigned i=1;i<n;++i) {
        x0=smaller(x0,v[i].x); x1=larger(x1,v[i].x);
        y0=smaller(y0,v[i].y); y1=larger(y1,v[i].y);
    }
    return {larger(clip.left,first_pixel(x0)), larger(clip.top,first_pixel(y0)),
            smaller(clip.right,first_pixel(x1)), smaller(clip.bottom,first_pixel(y1))};
}

struct Result {
    uint32_t written, changed;
    uint32_t first, last;
};
struct Batch {
    uint32_t drawn, empty, invalid;
    uint64_t written, changed;
};
static inline uint32_t interpolate(uint32_t a, uint32_t b, unsigned f) {
    // Independent lanes. Weights add to 256, so there is no cross-lane carry.
    const uint32_t mask = 0x00ff00ffU;
    uint32_t rb = ((a & mask)*(256U-f) + (b & mask)*f + 0x800080U) >> 8;
    uint32_t ag = (((a >> 8) & mask)*(256U-f) + ((b >> 8) & mask)*f + 0x800080U) >> 8;
    return (rb & mask) | ((ag & mask) << 8);
}

static inline float limit_texel(float v, size_t dim) {
    if (!(v > 0.0f)) return 0;
    return v >= (float)(dim-1) ? (float)(dim-1) : v;
}
static inline uint32_t sample(const Image &src, float u, float v) {
    // Texture coordinates here are in pixels, with the first center at 0.5.
    float x=limit_texel(u-0.5f,src.width), y=limit_texel(v-0.5f,src.height);
    size_t x0=(size_t)x, y0=(size_t)y;
    unsigned fx=(unsigned)((x-(float)x0)*256.0f+0.5f);
    unsigned fy=(unsigned)((y-(float)y0)*256.0f+0.5f);
    uint32_t a=src.read(x0,y0);
    if (fx) a=interpolate(a,src.read(x0+1,y0),fx);
    if (!fy) return a;
    uint32_t b=src.read(x0,y0+1);
    if (fx) b=interpolate(b,src.read(x0+1,y0+1),fx);
    return interpolate(a,b,fy);
}


enum class Corners { None, Primary, Secondary };
enum class Filter { Linear, Box4, Box8, Blur19 };
static inline bool read_six(const Stream &stream, size_t offset, Vertex v[6]) {
    for (size_t i=0; i<6; ++i)
        if (!decode(stream.at(offset+i),v[i])) return false;
    return true;
}
static inline bool signed_corner(const Vertex &v, int x, int y, bool secondary) {
    return (secondary?v.s:v.u)==(float)x && (secondary?v.t:v.v)==(float)y;
}

// QuartzCore's 4x4 perimeter has four corner pairs of triangles followed
// by four edge pairs. Ordinary eight-quad batches must not be treated as
// round rects. An unused second UV may contain stale data, so test UV0 first.
static inline Corners perimeter(const Stream &stream) {
    if (stream.count != 48 || !stream.indexSize || !stream.valid()) return Corners::None;
    Vertex a,b,c,d;
    if (!decode(stream.at(0),a) || !decode(stream.at(6),b) ||
        !decode(stream.at(14),c) || !decode(stream.at(20),d)) return Corners::None;
    if (a.x >= b.x || a.y >= d.y || a.x != d.x || b.x != c.x || a.y != b.y || d.y != c.y)
        return Corners::None;
    for (int dir=0; dir<2; ++dir) {
        if (signed_corner(a,-1,-1,dir) && signed_corner(b,1,-1,dir) &&
            signed_corner(c,1,1,dir) && signed_corner(d,-1,1,dir))
            return dir ? Corners::Secondary : Corners::Primary;
    }
    return Corners::None;
}

// Recognize circular/capsule buttons & UISwitch tracks using signed-unit
// coordinates (-1..1) across count==6, 24, or 36 vertex streams.
// Never matches widget interiors (|u|=0.774) or 48-index squircles.
static inline bool near_unit(float x, int sign) {
    float d = x - (float)sign;
    return (d < 0.0f ? -d : d) <= 0.005f;
}
static inline bool signed_corner_near(const Vertex &v, int x, int y, bool secondary) {
    return near_unit(secondary ? v.s : v.u, x) && near_unit(secondary ? v.t : v.v, y);
}
static inline Corners circular_shape(const Stream &stream) {
    if (!stream.valid()) return Corners::None;
    if (stream.count == 6) {
        Vertex v[6];
        if (!read_six(stream, 0, v)) return Corners::None;
        int32_t x0 = v[0].x, y0 = v[0].y, x1 = x0, y1 = y0;
        for (int i = 1; i < 6; ++i) {
            x0 = smaller(x0, v[i].x); x1 = larger(x1, v[i].x);
            y0 = smaller(y0, v[i].y); y1 = larger(y1, v[i].y);
        }
        if (x0 >= x1 || y0 >= y1) return Corners::None;
        const Vertex *p[4] = {};
        for (int i = 0; i < 6; ++i) {
            if ((v[i].x != x0 && v[i].x != x1) || (v[i].y != y0 && v[i].y != y1)) return Corners::None;
            int k = (v[i].x == x1) + 2 * (v[i].y == y1);
            p[k] = v + i;
        }
        if (!p[0] || !p[1] || !p[2] || !p[3]) return Corners::None;
        for (int dir = 0; dir < 2; ++dir) {
            if (signed_corner_near(*p[0], -1, -1, dir) && signed_corner_near(*p[1], 1, -1, dir) &&
                signed_corner_near(*p[2], -1, 1, dir) && signed_corner_near(*p[3], 1, 1, dir))
                return dir ? Corners::Secondary : Corners::Primary;
        }
        return Corners::None;
    }
    if ((stream.count == 24 || stream.count == 36 || stream.count == 54) && stream.indexSize) {
        for (int dir = 0; dir < 2; ++dir) {
            bool hit[4] = {};
            int hits = 0;
            for (size_t q = 0; q < stream.count; q += 6) {
                Vertex v[6];
                if (!read_six(stream, q, v)) return Corners::None;
                for (int i = 0; i < 6; ++i) {
                    if (signed_corner_near(v[i], -1, -1, dir) && !hit[0]) { hit[0] = true; ++hits; }
                    if (signed_corner_near(v[i],  1, -1, dir) && !hit[1]) { hit[1] = true; ++hits; }
                    if (signed_corner_near(v[i], -1,  1, dir) && !hit[2]) { hit[2] = true; ++hits; }
                    if (signed_corner_near(v[i],  1,  1, dir) && !hit[3]) { hit[3] = true; ++hits; }
                }
            }
            if (hits == 4) return dir ? Corners::Secondary : Corners::Primary;
        }
    }
    return Corners::None;
}

static inline bool is_outer_corner_quad(const Stream &stream, size_t offset, Corners c) {
    if (c == Corners::None) return false;
    bool secondary = (c == Corners::Secondary);
    Vertex v[6];
    if (!read_six(stream, offset, v)) return false;
    for (int i = 0; i < 6; ++i) {
        float x = secondary ? v[i].s : v[i].u;
        float y = secondary ? v[i].t : v[i].v;
        float ax = x < 0.0f ? -x : x;
        float ay = y < 0.0f ? -y : y;
        if (ax >= 0.99f && ay >= 0.99f) return true;
    }
    return false;
}

// True when a stream carries signed-unit coordinates spanning both negative
// and positive quadrants (e.g. rounded rects, circles, capsules, outlines),
// so a stale non-surface A8 glyph texture must never be sampled.
static inline bool signed_unit_bounds(const Stream &stream) {
    if (!stream.valid() || stream.count > 60) return false;
    float min_u = 1e9f, max_u = -1e9f, min_v = 1e9f, max_v = -1e9f;
    for (size_t i = 0; i < stream.count; ++i) {
        Vertex v;
        if (!decode(stream.at(i), v)) return false;
        if (!(v.u >= -1.01f && v.u <= 1.01f && v.v >= -1.01f && v.v <= 1.01f)) return false;
        if (v.u < min_u) min_u = v.u;
        if (v.u > max_u) max_u = v.u;
        if (v.v < min_v) min_v = v.v;
        if (v.v > max_v) max_v = v.v;
    }
    return (min_u < -0.5f && max_u > 0.5f && min_v < -0.5f && max_v > 0.5f);
}

// 20F66's framebuffer-fetch color pass packs a column-major half3x3
// and a half3 offset at byte 128 of fragment buffer 1. Only take the
// saturation form (equal row sums of one), never unrelated uniforms.
struct ColorMatrix {
    float values[12];
    bool parse(const uint8_t *data) {
        if (!data) return false;
        for (int i=0;i<12;++i) {
            uint16_t raw;
            memcpy(&raw,data+i*2,2);
            uint32_t mag=raw&0x7fff;
            if (mag>(i<9 ? 0x4800U : 0x3c00U)) return false;
            uint32_t bits=((uint32_t)(raw&0x8000U)<<16) | ((mag<<13)+(112U<<23));
            memcpy(&values[i],&bits,4);
            if (mag<0x400) values[i]=(raw&0x8000U?-1.f:1.f)*mag/16777216.f;
        }
        for (int i=0;i<3;++i) {
            float sum=values[i]+values[3+i]+values[6+i];
            if (sum<0.997f || sum>1.003f) return false;
        }
        return true;
    }
    uint32_t apply(uint32_t c) const {
        const uint32_t a=c>>24;
        uint32_t result=a<<24;
        for (int i=0;i<3;++i) {
            float x=channel(c,16)*values[i]+channel(c,8)*values[i+3]+
                    channel(c,0)*values[i+6]+a*values[i+9];
            uint32_t v=x<=0?0:x>=a?a:(uint32_t)(x+0.5f);
            result|=v<<(16-8*i);
        }
        return result;
    }
};

struct Style {
    const Image *source = nullptr;
    Corners corners = Corners::None;
    bool circular = false;
    uint32_t writeMask = 15;
    bool blend = true;
    bool tint = true;
    bool normalized = true;
    float dx = 0, dy = 0, du = 0, dv = 0;
    float sx = 1, sy = 1;
    Filter filter = Filter::Linear;
    float tap[5][3] = {}; // x, y and weight for paired bilinear blur samples
    const ColorMatrix *matrix = nullptr;
    // At this point colors/coordinates are prepared and the shared diagonal
    // is validated. A declined job must leave both dst and result untouched.
    void *backend = nullptr;
    bool (*raster)(void *, const Image &, Bounds, const Vertex &, const Vertex &,
                   const Style &, Result &) = nullptr;
};

// The fixed, unblended display shader can read the previous attachment
// itself. An A8 shadow or RGBA16F gradient with transparent texels must
// preserve the underlying layer even if hardware blending is disabled.
static inline bool coverage_layer(const Image &source, const Vertex v[6]) {
    if (source.half_rgba()) return source.height == 1;
    if (!source.alpha()) return false;
    for (size_t i=0;i<6;++i)
        if (v[i].color != 0xff000000U) return false;
    return true;
}

static inline float magnitude(float x) { return x < 0 ? -x : x; }
static inline bool project(Style &style, const uint8_t *matrix, float x, float y,
                           float width, float height) {
    if (!matrix) return true;
    float m[16];
    memcpy(m,matrix,sizeof m);
    // The measured orthographic matrix maps UI coordinates into the
    // viewport. Small backing textures frequently have nonzero origins.
    if (m[1] || m[4] || m[3] || m[7] || m[15]!=1) return false;
    style.sx=m[0]*width*0.5f;
    style.sy=-m[5]*height*0.5f;
    style.dx=x+(1.0f+m[12])*width*0.5f;
    style.dy=y+(1.0f-m[13])*height*0.5f;
    return usable_uv(style.dx) && usable_uv(style.dy) && usable_uv(style.sx) &&
           usable_uv(style.sy) && style.sx && style.sy;
}

static inline void texture_coords(Style &style, const uint8_t *data) {
    if (!data || !style.source) return;
    float f[4];
    memcpy(f,data,sizeof f);
    if (f[0]==1 && f[1]==1) style.normalized=true;
    else if (magnitude(f[0]*style.source->width-1)<0.001f &&
             magnitude(f[1]*style.source->height-1)<0.001f) style.normalized=false;
    else return;
    style.du=f[2]*style.source->width;
    style.dv=f[3]*style.source->height;
}

static inline float half_weight(uint16_t h) {
    if (h<0x400 || h>0x3c00) return 0;
    uint32_t bits=((uint32_t)h << 13) + (112U << 23);
    float value;
    memcpy(&value,&bits,sizeof value);
    return value;
}

static inline bool filter_constants(Style &style,const uint8_t *data) {
    if (!style.source || !data) return false;
    if (style.filter==Filter::Blur19) {
        float offsets[10];
        uint16_t weights[5];
        memcpy(offsets,data,sizeof offsets);
        memcpy(weights,data+64,sizeof weights);
        float sum=0;
        for (int i=0;i<5;++i) {
            float dx=offsets[i*2]*style.source->width, dy=offsets[i*2+1]*style.source->height;
            if (!(magnitude(dx)<=10 && magnitude(dy)<=10)) return false;
            style.tap[i][0]=dx;
            style.tap[i][1]=dy;
            style.tap[i][2]=half_weight(weights[i]);
            sum+=2*style.tap[i][2];
        }
        return magnitude(sum-1)<0.002f;
    }
    return true;
}

static inline uint32_t filtered(const Style &style, float x, float y) {
    const Image &src=*style.source;
    if (style.filter==Filter::Linear) return sample(src,x,y);
    float out[4]={};
    auto add=[&](float dx,float dy,float weight) {
        uint32_t c=sample(src,x+dx,y+dy);
        for (int k=0;k<4;++k) out[k]+=weight*channel(c,k*8);
    };
    if (style.filter==Filter::Blur19) {
        for (const auto &tap:style.tap) {
            add(tap[0],tap[1],tap[2]); add(-tap[0],-tap[1],tap[2]);
        }
    } else {
        int radius=(style.filter==Filter::Box8?3:1);
        float weight=radius==3?1.0f/16.0f:1.0f/4.0f;
        for (int j=-radius;j<=radius;j+=2)
            for (int i=-radius;i<=radius;i+=2) add((float)i,(float)j,weight);
    }
    uint32_t result=0;
    for (int k=0;k<4;++k) {
        float val=out[k]<out[3]?out[k]:out[3];
        result|=byte(val*(1.0f/255.0f))<<(8*k);
    }
    return result;
}

static inline bool prepare(Vertex &v, const Style &style) {
    float x = v.x / 256.0f * style.sx + style.dx, y = v.y / 256.0f * style.sy + style.dy;
    if (!usable_uv(x) || !usable_uv(y)) return false;
    v.x = fixed(x); v.y = fixed(y);
    if (style.corners == Corners::Primary) { v.s = v.u; v.t = v.v; }
    if (style.corners == Corners::None) v.s = v.t = 0;
    if (!(v.s >= -1.001f && v.s <= 1.001f && v.t >= -1.001f && v.t <= 1.001f)) return false;
    if (!style.tint) v.color = 0xffffffffU;
    if (style.source) {
        if (style.normalized) {
            v.u *= style.source->width;
            v.v *= style.source->height;
        }
        v.u += style.du; v.v += style.dv;
        if (!usable_uv(v.u) || !usable_uv(v.v)) return false;
    } else {
        v.u = v.v = 0;
    }
    return true;
}

static inline uint32_t coverage(float s, float t, float scale, bool circular=false) {
    if (circular) {
        // Exact unit-disk signed distance approximation (1 px AA bevel) without libm.
        float d = 1.0f - (s*s + t*t);
        return byte(d * (scale * 0.75f) + 0.5f);
    }
    // Approximate the continuous corner using its signed unit coordinates.
    // The 20F66 interior corners are around (+/-0.774, +/-0.774).
    float d = 1.0f - s*s*magnitude(s) - t*t*magnitude(t);
    return byte(d * scale + 0.5f);
}

static inline void put(const Image &dst, int x, int y, uint32_t c,
                       bool blend, uint32_t mask, Result &result) {
    if (blend && !(c >> 24)) return;
    const uint32_t prev=dst.read(x,y);
    if (blend) c=over(c,prev);
    c = (c & mask) | (prev & ~mask);
    dst.write(x,y,c);
    if (!result.written) result.first=c;
    result.last=c;
    ++result.written;
    result.changed += c != prev;
}

static inline uint32_t mix_colors(const Vertex &a, const Vertex &b, const Vertex &c,
                                  float u, float v) {
    if (a.color == b.color && a.color == c.color) return a.color;
    uint32_t result=0;
    for(int shift=0; shift<32; shift+=8) {
        float av=(float)channel(a.color,shift);
        float value=av+u*((float)channel(b.color,shift)-av)+v*((float)channel(c.color,shift)-av);
        result |= byte(value * (1.0f/255.0f)) << shift;
    }
    return result;
}

static inline void triangle(const Image &dst, const Vertex &a, Vertex b, Vertex c,
                            Bounds box, const Style &style, float scale, Result &result) {
    int64_t area = cross(a,b,c.x,c.y);
    if (!area) return;
    if (area < 0) { Vertex tmp=b; b=c; c=tmp; area=-area; }
    const bool ab=top_left(a,b), bc=top_left(b,c), ca=top_left(c,a);
    const float inv=1.0f/(float)area;
    const uint32_t mask=color_mask(style.writeMask);
    for (int y=box.top;y<box.bottom;++y) {
        const int32_t py=y*256+128;
        for (int x=box.left;x<box.right;++x) {
            const int32_t px=x*256+128;
            const int64_t e0=cross(b,c,px,py), e1=cross(c,a,px,py), e2=cross(a,b,px,py);
            if (e0 < !bc || e1 < !ca || e2 < !ab) continue;
            float u=(float)e1*inv, v=(float)e2*inv;
            uint32_t color=mix_colors(a,b,c,u,v);
            if (style.corners != Corners::None) {
                const float sx=a.s+u*(b.s-a.s)+v*(c.s-a.s);
                const float sy=a.t+u*(b.t-a.t)+v*(c.t-a.t);
                const uint32_t alpha=coverage(sx,sy,scale,style.circular);
                if (!alpha) continue;
                color=modulate(color,alpha*0x01010101U);
            }
            if (style.source) {
                const float tx=a.u+u*(b.u-a.u)+v*(c.u-a.u);
                const float ty=a.v+u*(b.v-a.v)+v*(c.v-a.v);
                color=modulate(filtered(style,tx,ty),color);
            }
            if (style.matrix) color=style.matrix->apply(dst.read(x,y));
            put(dst,x,y,color,style.blend,mask,result);
        }
    }
}


// An exact 1:1 texel window for staging. Called only after
// rectangle() checked both triangles and prepare() converted UVs to pixels.
static inline bool direct_texels(const Style &style, Bounds box, const Vertex &tl,
                                 const Vertex &br, uint32_t &x, uint32_t &y) {
    const Image *src=style.source;
    if (!src || !src->valid() || style.filter!=Filter::Linear ||
        style.matrix || br.color!=tl.color ||
        box.left>=box.right || box.top>=box.bottom ||
        tl.x>=br.x || tl.y>=br.y || ((tl.x|tl.y|br.x|br.y)&255)) return false;
    if (!(tl.u>=0 && tl.v>=0 && tl.u<src->width && tl.v<src->height &&
          br.u<=src->width && br.v<=src->height &&
          br.u-tl.u==(br.x-tl.x)/256 && br.v-tl.v==(br.y-tl.y)/256 &&
          tl.u==(int)tl.u && tl.v==(int)tl.v)) return false;
    const int left=(int)tl.u+box.left-tl.x/256, top=(int)tl.v+box.top-tl.y/256;
    if (left<0 || top<0 || !region(src->width,src->height,left,top,
                                    box.right-box.left,box.bottom-box.top)) return false;
    x=(uint32_t)left; y=(uint32_t)top;
    return true;
}

// Exact scalar bilinear fallback for the 32-bit display resolve. Derive
// horizontal weights once per column. Native channel order is safe through
// both interpolations. Masked, tinted and effect draws use the general code.
__attribute__((noinline)) static void load_row_scalar(uint32_t *dst_buf, const uint8_t *src_ptr, int width) {
    if (width <= 0) return;
    if ((((uintptr_t)src_ptr) & 3U) == 0U) {
        int i = 0;
        const volatile uint32_t *p32 = (const volatile uint32_t *)src_ptr;
        if ((((uintptr_t)src_ptr) & 7U) != 0U) {
            dst_buf[0] = p32[0];
            i = 1;
        }
        const volatile uint64_t *p64 = (const volatile uint64_t *)(p32 + i);
        int rem = width - i;
        int n64 = rem >> 1;
        int j = 0;
        for (; j + 4 <= n64; j += 4) {
            uint64_t v0 = p64[j], v1 = p64[j+1], v2 = p64[j+2], v3 = p64[j+3];
            int o = i + (j << 1);
            dst_buf[o] = (uint32_t)v0; dst_buf[o+1] = (uint32_t)(v0 >> 32);
            dst_buf[o+2] = (uint32_t)v1; dst_buf[o+3] = (uint32_t)(v1 >> 32);
            dst_buf[o+4] = (uint32_t)v2; dst_buf[o+5] = (uint32_t)(v2 >> 32);
            dst_buf[o+6] = (uint32_t)v3; dst_buf[o+7] = (uint32_t)(v3 >> 32);
        }
        for (; j < n64; ++j) {
            uint64_t v = p64[j];
            int o = i + (j << 1);
            dst_buf[o] = (uint32_t)v;
            dst_buf[o+1] = (uint32_t)(v >> 32);
        }
        if (rem & 1) dst_buf[width - 1] = p32[width - 1];
    } else {
        for (int i = 0; i < width; ++i) {
            const volatile uint8_t *b = src_ptr + (size_t)i * 4;
            dst_buf[i] = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
        }
    }
}
__attribute__((noinline)) static void store_row_scalar(uint8_t *dst_ptr, const uint32_t *src_buf, int width) {
    if (width <= 0) return;
    if ((((uintptr_t)dst_ptr) & 3U) == 0U) {
        int i = 0;
        volatile uint32_t *p32 = (volatile uint32_t *)dst_ptr;
        if ((((uintptr_t)dst_ptr) & 7U) != 0U) {
            p32[0] = src_buf[0];
            i = 1;
        }
        volatile uint64_t *p64 = (volatile uint64_t *)(p32 + i);
        int rem = width - i;
        int n64 = rem >> 1;
        int j = 0;
        for (; j + 4 <= n64; j += 4) {
            int o = i + (j << 1);
            p64[j]   = (uint64_t)src_buf[o]   | ((uint64_t)src_buf[o+1] << 32);
            p64[j+1] = (uint64_t)src_buf[o+2] | ((uint64_t)src_buf[o+3] << 32);
            p64[j+2] = (uint64_t)src_buf[o+4] | ((uint64_t)src_buf[o+5] << 32);
            p64[j+3] = (uint64_t)src_buf[o+6] | ((uint64_t)src_buf[o+7] << 32);
        }
        for (; j < n64; ++j) {
            int o = i + (j << 1);
            p64[j] = (uint64_t)src_buf[o] | ((uint64_t)src_buf[o+1] << 32);
        }
        if (rem & 1) p32[width - 1] = src_buf[width - 1];
    } else {
        for (int i = 0; i < width; ++i) {
            volatile uint8_t *b = dst_ptr + (size_t)i * 4;
            uint32_t v = src_buf[i];
            b[0] = (uint8_t)(v & 0xffU);
            b[1] = (uint8_t)((v >> 8) & 0xffU);
            b[2] = (uint8_t)((v >> 16) & 0xffU);
            b[3] = (uint8_t)((v >> 24) & 0xffU);
        }
    }
}
__attribute__((noinline, unused)) static void copy_bytes_scalar(uint8_t *dst_ptr, const uint8_t *src_ptr, size_t bytes) {
    if (!bytes || !dst_ptr || !src_ptr) return;
    size_t i = 0;
    if (((((uintptr_t)dst_ptr) | ((uintptr_t)src_ptr)) & 7U) == 0U) {
        volatile uint64_t *d64 = (volatile uint64_t *)dst_ptr;
        const volatile uint64_t *s64 = (const volatile uint64_t *)src_ptr;
        size_t n64 = bytes >> 3;
        for (size_t j = 0; j < n64; ++j) d64[j] = s64[j];
        i = n64 << 3;
    } else if (((((uintptr_t)dst_ptr) | ((uintptr_t)src_ptr)) & 3U) == 0U) {
        volatile uint32_t *d32 = (volatile uint32_t *)dst_ptr;
        const volatile uint32_t *s32 = (const volatile uint32_t *)src_ptr;
        size_t n32 = bytes >> 2;
        for (size_t j = 0; j < n32; ++j) d32[j] = s32[j];
        i = n32 << 2;
    }
    volatile uint8_t *d8 = (volatile uint8_t *)dst_ptr;
    const volatile uint8_t *s8 = (const volatile uint8_t *)src_ptr;
    for (; i < bytes; ++i) d8[i] = s8[i];
}
static inline bool linear_resolve(const Image &dst, const Image &src,
                                  Bounds b, const Vertex &tl, float du, float dv,
                                  bool blend, Result &r, bool track_changed = true) {
    const int width=b.right-b.left, height=b.bottom-b.top;
    if (width<32 || width>2048 || height<8 || dst.alpha() || src.alpha() ||
        src.half_rgba() || !dst.valid() || !src.valid() || dst.data==src.data ||
        b.left<0 || b.top<0 || (size_t)b.right>dst.width || (size_t)b.bottom>dst.height)
        return false;
    const bool exchange = (src.format==70 || src.format==71) != (dst.format==70 || dst.format==71);
    auto coord=[](float v, size_t n) {
        const float px=limit_texel(v-0.5f,n);
        const uint32_t a=(uint32_t)px;
        return (a<<9)|(uint32_t)((px-(float)a)*256.0f+0.5f);
    };
    uint32_t xmap[2048];
    for (int i=0;i<width;++i)
        xmap[i]=coord(tl.u+((b.left+i)*256+128-tl.x)*du,src.width);

    if (!blend && src.width<=2048) {
        // Cache two decoded source rows in stack (L1 cacheable) RAM to avoid
        // repeated scalar reads from non-cacheable / write-combining IOSurface memory.
        uint32_t row_buf[2][2048];
        int cached_y[2]={-1,-1};
        auto get_row=[&](int sy) -> const uint32_t* {
            if (cached_y[0]==sy) return row_buf[0];
            if (cached_y[1]==sy) return row_buf[1];
            int slot=sy&1;
            const uint8_t *sp=src.data+(size_t)sy*src.pitch;
            load_row_scalar(row_buf[slot],sp,(int)src.width);
            cached_y[slot]=sy;
            return row_buf[slot];
        };
        uint32_t out_row[2048];
        uint32_t first_c=0, last_c=0;
        const bool need_diff=track_changed;
        uint32_t changed=0;
        for (int y=b.top;y<b.bottom;++y) {
            const unsigned yy=coord(tl.v+(y*256+128-tl.y)*dv,src.height);
            const unsigned fy=yy&511;
            const int sy=(int)(yy>>9);
            const uint32_t *top=get_row(sy);
            const uint32_t *bottom=fy?get_row(sy+1):top;
            if (!fy) {
                for (int i=0;i<width;++i) {
                    const unsigned xx=xmap[i], fx=xx&511, sx=xx>>9;
                    uint32_t a=top[sx];
                    if (fx) a=interpolate(a,top[sx+1],fx);
                    if (exchange) a=swizzle(a,70);
                    out_row[i]=a;
                }
            } else {
                const uint32_t inv_fy=256U-fy;
                for (int i=0;i<width;++i) {
                    const unsigned xx=xmap[i], fx=xx&511, sx=xx>>9;
                    uint32_t t=top[sx], bt=bottom[sx];
                    if (fx) {
                        t=interpolate(t,top[sx+1],fx);
                        bt=interpolate(bt,bottom[sx+1],fx);
                    }
                    const uint32_t mask=0x00ff00ffU;
                    uint32_t rb=((t&mask)*inv_fy+(bt&mask)*fy+0x800080U)>>8;
                    uint32_t ag=(((t>>8)&mask)*inv_fy+((bt>>8)&mask)*fy+0x800080U)>>8;
                    uint32_t c=(rb&mask)|((ag&mask)<<8);
                    if (exchange) c=swizzle(c,70);
                    out_row[i]=c;
                }
            }
            if (y==b.top) first_c=out_row[0];
            if (y==b.bottom-1) last_c=out_row[width-1];
            uint8_t *out=dst.data+y*dst.pitch+b.left*4;
            if (need_diff) {
                for (int i=0;i<width;++i) {
                    uint32_t prev;
                    __builtin_memcpy(&prev,out+4*i,4);
                    changed+=prev!=out_row[i];
                }
            }
            store_row_scalar(out,out_row,width);
        }
        r.written=(uint32_t)(width*height);
        r.changed=need_diff?changed:r.written;
        r.first=swizzle(first_c,(uint32_t)dst.format);
        r.last=swizzle(last_c,(uint32_t)dst.format);
        return true;
    }

    if (blend && src.width<=2048) {
        // R18: 2-row L1 source cache + 1-row L1 destination cache for blended resolves
        // (eliminates scalar uncached/WC IOSurface reads for flags=0x60005).
        uint32_t row_buf[2][2048];
        int cached_y[2]={-1,-1};
        auto get_row=[&](int sy) -> const uint32_t* {
            if (cached_y[0]==sy) return row_buf[0];
            if (cached_y[1]==sy) return row_buf[1];
            int slot=sy&1;
            const uint8_t *sp=src.data+(size_t)sy*src.pitch;
            load_row_scalar(row_buf[slot],sp,(int)src.width);
            cached_y[slot]=sy;
            return row_buf[slot];
        };
        uint32_t src_out[2048];
        uint32_t dst_row[2048];
        int first=0x7fffffff,last=-1;
        uint32_t written=0, changed=0;
        for (int y=b.top;y<b.bottom;++y) {
            const unsigned yy=coord(tl.v+(y*256+128-tl.y)*dv,src.height);
            const unsigned fy=yy&511;
            const int sy=(int)(yy>>9);
            const uint32_t *top=get_row(sy);
            const uint32_t *bottom=fy?get_row(sy+1):top;
            bool any_nz=false;
            if (!fy) {
                for (int i=0;i<width;++i) {
                    const unsigned xx=xmap[i], fx=xx&511, sx=xx>>9;
                    uint32_t c=top[sx];
                    if (fx) c=interpolate(c,top[sx+1],fx);
                    if (c>>24) {
                        if (exchange) c=swizzle(c,70);
                        any_nz=true;
                    } else {
                        c=0;
                    }
                    src_out[i]=c;
                }
            } else {
                const uint32_t inv_fy=256U-fy;
                for (int i=0;i<width;++i) {
                    const unsigned xx=xmap[i], fx=xx&511, sx=xx>>9;
                    uint32_t t=top[sx], bt=bottom[sx];
                    if (fx) {
                        t=interpolate(t,top[sx+1],fx);
                        bt=interpolate(bt,bottom[sx+1],fx);
                    }
                    const uint32_t mask=0x00ff00ffU;
                    uint32_t rb=((t&mask)*inv_fy+(bt&mask)*fy+0x800080U)>>8;
                    uint32_t ag=(((t>>8)&mask)*inv_fy+((bt>>8)&mask)*fy+0x800080U)>>8;
                    uint32_t c=(rb&mask)|((ag&mask)<<8);
                    if (c>>24) {
                        if (exchange) c=swizzle(c,70);
                        any_nz=true;
                    } else {
                        c=0;
                    }
                    src_out[i]=c;
                }
            }
            if (!any_nz) continue;
            uint8_t *out=dst.data+(size_t)y*dst.pitch+(size_t)b.left*4;
            load_row_scalar(dst_row,out,width);
            const int row_base=(y-b.top)*width;
            for (int i=0;i<width;++i) {
                uint32_t c=src_out[i];
                const uint32_t a=c>>24;
                if (!a) continue;
                const uint32_t prev=dst_row[i];
                if (a!=255U) c=over(c,prev);
                dst_row[i]=c;
                ++written;
                changed+=prev!=c;
                const int pos=row_base+i;
                if (pos<first) {first=pos;r.first=swizzle(c,(uint32_t)dst.format);}
                if (pos>last) {last=pos;r.last=swizzle(c,(uint32_t)dst.format);}
            }
            store_row_scalar(out,dst_row,width);
        }
        r.written=written;
        r.changed=changed;
        return true;
    }

    int first=0x7fffffff,last=-1;
    for (int y=b.top;y<b.bottom;++y) {
        const unsigned yy=coord(tl.v+(y*256+128-tl.y)*dv,src.height);
        const unsigned fy=yy&511;
        const uint8_t *top=src.data+(yy>>9)*src.pitch;
        const uint8_t *bottom=fy?top+src.pitch:top;
        uint8_t *out=dst.data+y*dst.pitch+b.left*4;
        for (int i=0;i<width;++i) {
            const unsigned xx=xmap[i], fx=xx&511, off=(xx>>9)*4;
            auto row=[&](const uint8_t *p) {
                uint32_t a,z;
                __builtin_memcpy(&a,p+off,4);
                if (!fx) return a;
                __builtin_memcpy(&z,p+off+4,4);
                return interpolate(a,z,fx);
            };
            uint32_t c=row(top);
            if (fy) c=interpolate(c,row(bottom),fy);
            if (!(c>>24)) continue;
            if (exchange) c=swizzle(c,70);
            uint32_t prev;
            __builtin_memcpy(&prev,out+4*i,4);
            if ((c>>24)!=255U) c=over(c,prev);
            __builtin_memcpy(out+4*i,&c,4);
            ++r.written;
            r.changed+=prev!=c;
            const int pos=(y-b.top)*width+i;
            if (pos<first) {first=pos;r.first=swizzle(c,(uint32_t)dst.format);}
            if (pos>last) {last=pos;r.last=swizzle(c,(uint32_t)dst.format);}
        }
    }
    return true;
}

// Fast path for the full-screen solid/resolve and axis-aligned sprites.
// Check all six vertices, including which diagonal the two triangles share.
static inline bool rectangle(const Image &dst, const Vertex v[6], Bounds box,
                             const Style &style, Result &result) {
    int32_t x0=v[0].x, y0=v[0].y, x1=x0, y1=y0;
    for (int i=1;i<6;++i) {
        if (v[i].color!=v[0].color) return false;
        x0=smaller(x0,v[i].x); x1=larger(x1,v[i].x);
        y0=smaller(y0,v[i].y); y1=larger(y1,v[i].y);
    }
    if (x0==x1 || y0==y1) return false;
    const Vertex *p[4]={};
    unsigned tri[2]={};
    for (int i=0;i<6;++i) {
        if ((v[i].x!=x0 && v[i].x!=x1) || (v[i].y!=y0 && v[i].y!=y1)) return false;
        int k=(v[i].x==x1) + 2*(v[i].y==y1);
        if (p[k] && (p[k]->u!=v[i].u || p[k]->v!=v[i].v)) return false;
        if (tri[i/3] & (1U << k)) return false;
        tri[i/3]|=1U << k;
        p[k]=v+i;
    }
    unsigned shared=tri[0]&tri[1];
    if (shared!=9 && shared!=6) return false;
    if (p[0]->u!=p[2]->u || p[1]->u!=p[3]->u || p[0]->v!=p[1]->v || p[2]->v!=p[3]->v) {
        // 90-degree rotated 1D texture (e.g. 256x1 RGBA16Float vertical status/wallpaper gradient):
        // transpose into a 1xN column so GPU hardware bilinear (and scalar fallback) can render it.
        if (style.source && style.source->height==1 && style.source->width<=4096 &&
            !style.source->alpha() && !style.matrix && style.filter==Filter::Linear &&
            p[0]->color==0xffffffffU && color_mask(style.writeMask)==0xffffffffU && !dst.alpha() &&
            p[0]->u==p[1]->u && p[2]->u==p[3]->u && p[0]->v==p[2]->v && p[1]->v==p[3]->v &&
            usable_uv(p[0]->u) && usable_uv(p[2]->u)) {
            const Image &src=*style.source;
            const size_t sw=src.width;
            uint32_t lut[4096];
            for (size_t i=0;i<sw;++i) lut[i]=swizzle(src.read(i,0),(uint32_t)dst.format);
            Image tsrc{(uint8_t *)lut,sw*4,4,1,sw,dst.format};
            Style tstyle=style;
            tstyle.source=&tsrc;
            Vertex ttl=*p[0], tbr=*p[3];
            ttl.u=0.f; ttl.v=p[0]->u;
            tbr.u=1.f; tbr.v=p[2]->u;
            if (tstyle.raster && tstyle.backend &&
                tstyle.raster(tstyle.backend,dst,box,ttl,tbr,tstyle,result)) return true;
            const int width=box.right-box.left;
            if (width>0 && width<=2048) {
                const float dv=(p[2]->u-p[0]->u)/(float)(y1-y0);
                uint32_t dst_row[2048], fill_row[2048];
                uint32_t written=0, changed=0, first_c=0, last_c=0;
                bool have_first=false;
                for (int y=box.top;y<box.bottom;++y) {
                    const float ty=limit_texel(p[0]->u+(y*256+128-y0)*dv-0.5f,sw);
                    const size_t k=(size_t)ty;
                    const uint32_t f=(uint32_t)((ty-(float)k)*256.0f+0.5f);
                    const uint32_t c=f?interpolate(lut[k],lut[k+1<sw?k+1:k],f):lut[k];
                    const uint32_t a=c>>24;
                    if (style.blend && !a) continue;
                    uint8_t *out=dst.data+(size_t)y*dst.pitch+(size_t)box.left*4;
                    if (!style.blend || a==255U) {
                        for (int i=0;i<width;++i) fill_row[i]=c;
                        if (dst.surface_id!=0U) {
                            store_row_scalar(out,fill_row,width);
                            changed+=(uint32_t)width;
                        } else {
                            load_row_scalar(dst_row,out,width);
                            for (int i=0;i<width;++i) changed+=(dst_row[i]!=c);
                            store_row_scalar(out,fill_row,width);
                        }
                        if (!have_first) { have_first=true; first_c=c; }
                        last_c=c;
                    } else {
                        load_row_scalar(dst_row,out,width);
                        for (int i=0;i<width;++i) {
                            const uint32_t prev=dst_row[i];
                            const uint32_t nc=over(c,prev);
                            dst_row[i]=nc;
                            changed+=(prev!=nc);
                        }
                        store_row_scalar(out,dst_row,width);
                        if (!have_first) { have_first=true; first_c=dst_row[0]; }
                        last_c=dst_row[width-1];
                    }
                    written+=(uint32_t)width;
                }
                result.written=written;
                result.changed=changed;
                if (have_first) {
                    result.first=swizzle(first_c,(uint32_t)dst.format);
                    result.last=swizzle(last_c,(uint32_t)dst.format);
                }
                return true;
            }
        }
        return false;
    }
    if (style.raster && style.backend &&
        style.raster(style.backend,dst,box,*p[0],*p[3],style,result)) return true;
    const float du=(p[1]->u-p[0]->u)/(float)(x1-x0);
    const float dv=(p[2]->v-p[0]->v)/(float)(y1-y0);
    uint32_t tint=p[0]->color, mask=color_mask(style.writeMask);
    if (style.source && !style.matrix && style.filter==Filter::Linear &&
        tint==0xffffffffU && mask==0xffffffffU &&
        linear_resolve(dst,*style.source,box,*p[0],du,dv,style.blend,result,style.blend)) return true;
    if (!style.source && !style.matrix && mask==0xffffffffU && !dst.alpha()) {
        const uint32_t alpha=tint>>24;
        const int width=box.right-box.left, height=box.bottom-box.top;
        if (style.blend && !alpha) return true;
        if ((!style.blend || alpha==255U) && width<=2048) {
            // R18: write-only burst scalar fill for WC IOSurface; track exact changed count on CPU buffers.
            const uint32_t raw=swizzle(tint,(uint32_t)dst.format);
            uint32_t fill_row[2048];
            for (int i=0;i<width;++i) fill_row[i]=raw;
            uint32_t changed=0;
            if (dst.surface_id != 0U) {
                for (int y=box.top;y<box.bottom;++y)
                    store_row_scalar(dst.data+(size_t)y*dst.pitch+(size_t)box.left*4,fill_row,width);
                changed=(uint32_t)(width*height);
            } else {
                uint32_t dst_row[2048];
                for (int y=box.top;y<box.bottom;++y) {
                    uint8_t *out=dst.data+(size_t)y*dst.pitch+(size_t)box.left*4;
                    load_row_scalar(dst_row,out,width);
                    for (int i=0;i<width;++i) changed+=(dst_row[i]!=raw);
                    store_row_scalar(out,fill_row,width);
                }
            }
            result.written=(uint32_t)(width*height);
            result.changed=changed;
            result.first=result.last=tint;
            return true;
        }
        if (style.blend && alpha>0U && alpha<255U && width<=2048) {
            // R18: L1-cached row blend for translucent solid fills (flags=0x60005 w1=0).
            const uint32_t raw=swizzle(tint,(uint32_t)dst.format);
            uint32_t dst_row[2048];
            uint32_t changed=0;
            uint32_t first_c=0, last_c=0;
            for (int y=box.top;y<box.bottom;++y) {
                uint8_t *out=dst.data+(size_t)y*dst.pitch+(size_t)box.left*4;
                load_row_scalar(dst_row,out,width);
                for (int i=0;i<width;++i) {
                    const uint32_t prev=dst_row[i];
                    const uint32_t c=over(raw,prev);
                    dst_row[i]=c;
                    changed+=prev!=c;
                }
                if (y==box.top) first_c=dst_row[0];
                if (y==box.bottom-1) last_c=dst_row[width-1];
                store_row_scalar(out,dst_row,width);
            }
            result.written=(uint32_t)(width*height);
            result.changed=changed;
            result.first=swizzle(first_c,(uint32_t)dst.format);
            result.last=swizzle(last_c,(uint32_t)dst.format);
            return true;
        }
    }
    for (int y=box.top;y<box.bottom;++y) {
        float ty=p[0]->v+(y*256+128-y0)*dv;
        for (int x=box.left;x<box.right;++x) {
            uint32_t c=tint;
            if (style.source) {
                float tx=p[0]->u+(x*256+128-x0)*du;
                c=modulate(filtered(style,tx,ty),tint);
            }
            if (style.matrix) c=style.matrix->apply(dst.read(x,y));
            put(dst,x,y,c,style.blend,mask,result);
        }
    }
    return true;
}

enum class Status { Drawn, Empty, Invalid };
struct Quad {
    Status status;
    Bounds box;
    Result pixels;
};
static inline Quad draw_quad(const Image &dst, Bounds clip, const Stream &stream,
                             size_t offset, const Style &style) {
    Vertex v[6];
    Quad q={Status::Invalid,{},{}};
    if (!read_six(stream,offset,v)) return q;
    for (Vertex &vertex:v)
        if (!prepare(vertex,style)) return q;
    q.box=bounds(v,6,clip);
    q.status=Status::Empty;
    if (q.box.left>=q.box.right || q.box.top>=q.box.bottom ||
        (!cross(v[0],v[1],v[2].x,v[2].y) && !cross(v[3],v[4],v[5].x,v[5].y))) return q;
    q.status=Status::Drawn;
    if (style.corners==Corners::None && rectangle(dst,v,q.box,style,q.pixels)) return q;
    const Bounds full=bounds(v,6,{0,0,65536,65536});
    const float scale=larger(1,smaller(full.right-full.left,full.bottom-full.top))/3.0f;
    for (int i=0;i<6;i+=3) {
        triangle(dst,v[i],v[i+1],v[i+2],bounds(v+i,3,q.box),style,scale,q.pixels);
    }
    return q;
}

struct NoTrace { void operator()(size_t, const Quad &) const {} };
template<typename Trace=NoTrace>
static inline Batch draw(const Image &dst, Clip scissor, const Stream &stream, const Style &style,
                         Trace trace=Trace{}) {
    Batch batch={};
    if (!dst.valid() || !stream.valid() ||
        (style.source && (!style.source->readable() || style.source->data==dst.data))) {
        batch.invalid=1;
        return batch;
    }
    if (!(style.writeMask & 15)) return batch;
    const Bounds clip=clipped(dst,scissor);
    for (size_t n=0;n<stream.count;n+=6) {
        // Only the four corner groups need the curve. The straight edges and
        // 9-slice interior use full coverage.
        Style piece=style;
        if (stream.count==54 && style.corners!=Corners::None) {
            if (!is_outer_corner_quad(stream,n,style.corners)) piece.corners=Corners::None;
        } else if (n >= 24) {
            piece.corners=Corners::None;
        }
        Quad q=draw_quad(dst,clip,stream,n,piece);
        if (q.status==Status::Invalid) ++batch.invalid;
        else if (q.status==Status::Empty) ++batch.empty;
        else ++batch.drawn;
        batch.written+=q.pixels.written;
        batch.changed+=q.pixels.changed;
        trace(n/6,q);
    }
    return batch;
}


// The fixed program reuses a texture binding for multiple draw calls.
// A signed unit pair on an untextured center piece describes the rounded
// contour. Sampling the previous A8 label at these coordinates is incorrect.
static inline bool signed_center(const Vertex v[6]) {
    bool left=false,right=false,top=false,bottom=false;
    for (size_t i=0;i<6;++i) {
        if (!(magnitude(v[i].u)<=1 && magnitude(v[i].v)<=1)) return false;
        left|=v[i].u<0; right|=v[i].u>0; top|=v[i].v<0; bottom|=v[i].v>0;
    }
    return left && right && top && bottom;
}

static inline bool normalized_coords(const Vertex v[6]) {
    for (size_t i=0;i<6;++i) {
        if (!(v[i].u>=-0.001f && v[i].u<=1.001f && v[i].v>=-0.001f && v[i].v<=1.001f))
            return false;
    }
    return true;
}


// The status indicator uses a distinct slot-1 layout: pairs of float2
// endpoints followed by a straight half4 color at each endpoint.
static inline Result draw_spans(const Image &dst, Clip scissor, const Stream &stream,
                                const Style &style) {
    Result result={};
    const uint32_t mask=color_mask(style.writeMask);
    if (!mask || !dst.valid() || stream.indexSize || !stream.count || (stream.count&1) ||
        stream.vertexOffset>stream.vertices.length ||
        !fits((stream.vertices.length-stream.vertexOffset)/16,stream.start,stream.count)) return result;
    const Bounds clip=clipped(dst,scissor);
    for (size_t i=0;i<stream.count;i+=2) {
        const uint8_t *p=stream.vertices.element(stream.vertexOffset,stream.start+i,16);
        if (!p) return result;
        float a[2],b[2];
        uint16_t color[4],color2[4];
        memcpy(a,p,8); memcpy(b,p+16,8);
        memcpy(color,p+8,8); memcpy(color2,p+24,8);
        if (a[1]!=b[1] || color[0]!=color2[0] || color[1]!=color2[1] ||
            color[2]!=color2[2] || color[3]!=color2[3]) continue;
        float x0=a[0]*style.sx+style.dx,x1=b[0]*style.sx+style.dx,y=a[1]*style.sy+style.dy;
        if (!usable_uv(x0) || !usable_uv(x1) || !(y>=clip.top && y<clip.bottom)) continue;
        int left=first_pixel(smaller(fixed(x0),fixed(x1)));
        int right=first_pixel(larger(fixed(x0),fixed(x1)));
        uint32_t alpha=half_byte(color[3]);
        uint32_t c=argb(mul255(half_byte(color[0]),alpha),mul255(half_byte(color[1]),alpha),
                        mul255(half_byte(color[2]),alpha),alpha);
        for (int x=larger(left,clip.left);x<smaller(right,clip.right);++x)
            put(dst,x,(int)y,c,style.blend,mask,result);
    }
    return result;
}
}
#endif
