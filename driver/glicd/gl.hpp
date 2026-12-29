// pntgl.dll, the OpenGL driver that Windows' opengl32.dll loads for what comes after OpenGL 1.1. It draws with Direct3D 11,
// so that windows, textures and the way to the screen are those of all other programs, with the phone's GPU or without.
//
// Rows are kept as OpenGL has them, the lowest first, in the pictures of windows as in textures: vertex shaders turn y
// around, and only the way to the window turns it back.
#pragma once
#include <windows.h>

#include <GL/gl.h>
#include <GL/glext.h>
#include <d3d11_1.h>

#include "glsl.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gl {

void say(const char* f, ...);

template <typename T>
class Com {  // holds one reference
public:
    Com() = default;
    Com(const Com& o) : p_(o.p_) { if (p_) p_->AddRef(); }
    Com(Com&& o) : p_(o.p_) { o.p_ = nullptr; }
    ~Com() { reset(); }
    Com& operator=(Com o) { std::swap(p_, o.p_); return *this; }
    void reset() { if (p_) p_->Release(); p_ = nullptr; }
    T** put() { reset(); return &p_; }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_; }

private:
    T* p_ = nullptr;
};

// Direct3D's side, one for the process. Whoever uses it holds the lock.
struct Device {
    CRITICAL_SECTION lock;
    Com<ID3D11Device> device;
    Com<ID3D11DeviceContext> context;
    Com<ID3D11DeviceContext1> context1;  // null: before 11.1
    Com<IDXGIFactory> factory;
    std::string name;                    // of the GPU
    const void* last = nullptr;          // the context whose state is set
    Com<ID3D11VertexShader> over_all;    // a triangle over everything
    Com<ID3D11PixelShader> turned;       // the picture upside down
    Com<ID3D11PixelShader> part, part_of_depth;  // from another place of another picture
    static Device* get();                // null: there is no Direct3D
};

struct Lock {
    Device& d;
    explicit Lock(Device& d) : d(d) { EnterCriticalSection(&d.lock); }
    ~Lock() { LeaveCriticalSection(&d.lock); }
};

struct Format {
    bool twice;         // two buffers
    u_char depth, stencil;
};
extern const Format formats[];
extern const int format_count;

// What a window has for OpenGL, with whatever context is used on it.
struct Surface {
    HWND window = nullptr;
    int format = 0, width = 0, height = 0, interval = 1;
    Com<IDXGISwapChain> chain;
    Com<ID3D11Texture2D> color, depth;
    Com<ID3D11RenderTargetView> target;
    Com<ID3D11ShaderResourceView> view;
    Com<ID3D11DepthStencilView> depth_view;
    Com<ID3D11ShaderResourceView> depth_seen;
    bool fit(Device& d);      // to the window
    void present(Device& d);
};
std::shared_ptr<Surface> surface_of(HWND window, bool make);

struct Buffer {
    std::vector<u_char> data;             // always here too: indices are looked at, and all may be asked for again
    GLenum usage = GL_STATIC_DRAW;
    size_t dirty_from = 0, dirty_to = 0;  // not yet on the GPU
    GLbitfield mapped = 0;                // how; 0: not
    size_t map_at = 0, map_size = 0;
    Com<ID3D11Buffer> gpu;
    void touch(size_t from, size_t to) {
        if (dirty_from == dirty_to) dirty_from = from, dirty_to = to;
        else dirty_from = std::min(dirty_from, from), dirty_to = std::max(dirty_to, to);
    }
    ID3D11Buffer* on_gpu(Device& d);
};

struct ShaderObject {
    GLenum type;
    std::string source, log;
    bool compiled = false, deleted = false;
    glsl::Shader parts;
};
struct Program {
    std::vector<GLuint> attached;
    std::map<std::string, int> wanted;    // glBindAttribLocation
    bool linked = false, deleted = false;
    std::string log;
    glsl::Linked l;
    struct Location { int leaf = -1, sampler = -1, element = 0; };
    std::vector<Location> locations;
    std::vector<int> leaf_at, sampler_at; // the first location of each
    std::vector<u_char> uniforms;
    std::vector<int> units;               // of each register for pictures
    std::vector<int> block_binding;
    bool dirty = true;
    Com<ID3D11VertexShader> vertex;
    Com<ID3D11PixelShader> fragment;
    Com<ID3D11Buffer> constants;
    Com<ID3DBlob> code;                   // of the vertex shader, for the layouts
    std::map<std::string, Com<ID3D11InputLayout>> layouts;
};

struct Attribute {
    bool on = false, integer = false, normalized = false;
    int size = 4, stride = 0;
    GLenum type = GL_FLOAT;
    GLuint divisor = 0;
    const u_char* pointer = nullptr;      // in the buffer, or without one in memory
    std::shared_ptr<Buffer> buffer;
};
struct VertexArray {
    Attribute a[16];
    std::shared_ptr<Buffer> elements;
};

// ---- pictures ---------------------------------------------------------------------------------

struct Context;
constexpr GLenum DEPTH_LOW = 1;  // a type of our own: Direct3D's 24 bits of depth, the lower ones, and 8 of stencil
struct Pixels { GLenum format, type; };
struct TextureFormat {
    GLenum internal, base;           // base: what OpenGL says is in it
    DXGI_FORMAT resource, view, target;
    GLenum format, type;             // as pixels in memory
    int block;                       // bytes for 4 x 4 pixels, 0: not compressed
    bool depth() const { return base == GL_DEPTH_COMPONENT || base == GL_DEPTH_STENCIL; }
    bool whole() const { return (base >= GL_RED_INTEGER && base <= GL_BGRA_INTEGER) || base == GL_RG_INTEGER; }
};
const TextureFormat* texture_format(GLenum internal, GLenum type = 0);  // null: not known
int pixel_bytes(GLenum format, GLenum type);                            // 0: they do not go together
void convert(Pixels a, const u_char* from, Pixels b, u_char* to, int n, GLenum base);
float half(u_short h);

struct Sampling {
    GLenum min = GL_NEAREST_MIPMAP_LINEAR, mag = GL_LINEAR, wrap[3] = {GL_REPEAT, GL_REPEAT, GL_REPEAT}, compare_mode = GL_NONE, compare = GL_LEQUAL;
    float min_lod = -1000, max_lod = 1000, bias = 0, anisotropy = 1, border[4] = {};
};
struct Texture {                     // or a renderbuffer
    GLenum target = 0;
    const TextureFormat* f = nullptr;
    int w = 0, h = 0, d = 0;         // of level 0; for arrays the last one has the layers
    int levels = 0, samples = 1;     // that there is room for
    u_int present = 0;               // levels that have been given
    int base = 0, max = 1000;
    bool fixed = false;              // glTexStorage
    Sampling s;
    Com<ID3D11Resource> gpu;
    std::shared_ptr<Buffer> buffer;  // GL_TEXTURE_BUFFER: what is looked at
    ID3D11Buffer* seen = nullptr;    // the view is of this one
    std::map<ULONGLONG, Com<ID3D11ShaderResourceView>> views;
    std::map<ULONGLONG, Com<ID3D11RenderTargetView>> targets;
    std::map<ULONGLONG, Com<ID3D11DepthStencilView>> depths;

    int width(int l) const { return std::max(1, w >> l); }
    int height(int l) const { return target == GL_TEXTURE_1D_ARRAY ? h : std::max(1, h >> l); }
    int depth(int l) const { return target == GL_TEXTURE_3D ? std::max(1, d >> l) : d; }
    int layers() const { return target == GL_TEXTURE_CUBE_MAP ? 6 : target == GL_TEXTURE_1D_ARRAY ? h : target == GL_TEXTURE_3D ? 1 : d; }
    int all_levels() const;
    bool make(Device& d, const TextureFormat* f, int w, int h, int depth, int levels, int samples = 1);
    ID3D11ShaderResourceView* view(Device& d);                                  // for shaders
    ID3D11ShaderResourceView* view(Device& d, int level, int layer);            // of one picture, as 2D
    ID3D11RenderTargetView* draw_on(Device& d, int level, int layer, bool srgb);  // layer -1: all
    ID3D11DepthStencilView* depth_of(Device& d, int level, int layer);
};
constexpr int kTargets = 11;
int target_slot(GLenum target);      // -1: none
GLenum target_of(const std::string& sampler);
struct Unit { std::shared_ptr<Texture> t[kTargets]; std::shared_ptr<Sampling> sampler; GLuint name[kTargets] = {}, sampler_name = 0; };
ID3D11SamplerState* sampler(Device& d, const Sampling& s, bool compares, bool rectangle);
void release_textures(Context& c, const std::shared_ptr<Texture>& t);

struct Attachment { std::shared_ptr<Texture> t; GLuint name = 0; bool renderbuffer = false; int level = 0, layer = 0; };
struct Framebuffer {
    Attachment color[8], depth, stencil;
    GLenum draw[8] = {GL_COLOR_ATTACHMENT0}, read = GL_COLOR_ATTACHMENT0;
};
struct Targets { ID3D11RenderTargetView* color[8] = {}; UINT count = 0; ID3D11DepthStencilView* depth = nullptr; int w = 0, h = 0; };
Targets drawn_on(Context& c, Device& d);
// A part of what is read from, to a part of a texture; from what glReadBuffer says or the depth.
bool copy_to_texture(Context& c, Device& d, Texture& t, int level, int layer, int x, int y, int from_x, int from_y, int w, int h);
// The pictures of a level or framebuffer, in the program's layout.
bool read_back(Device& d, ID3D11Resource* from, UINT sub, int depth_at, const TextureFormat* f, int x, int y, int w, int h, int size_x, int size_y, Pixels as, u_char* to, size_t row);

struct Query { GLenum target = 0; Com<ID3D11Query> first, last, clock; bool active = false, done = false; ULONGLONG value = 0; };

struct Share {  // what contexts can have together
    GLuint next = 1;
    std::map<GLuint, std::shared_ptr<Buffer>> buffers;
    std::map<GLuint, std::shared_ptr<ShaderObject>> shaders;
    std::map<GLuint, std::shared_ptr<Program>> programs;
    std::map<GLuint, std::shared_ptr<Texture>> textures, renderbuffers;
    std::map<GLuint, std::shared_ptr<Sampling>> samplers;
};

struct Range { std::shared_ptr<Buffer> buffer; size_t offset = 0, size = 0; };

struct Context {
    int format = 0;
    int major = 1, minor = 1;
    bool core = false;
    HDC dc = nullptr;
    std::shared_ptr<Surface> surface;
    GLenum error = GL_NO_ERROR;

    float clear_color[4] = {}, clear_depth = 1;
    u_char clear_stencil = 0;
    bool color_mask[8][4], depth_mask = true;
    int viewport[4] = {}, scissor[4] = {};
    bool placed = false;  // viewport and scissor have their first size
    std::map<GLenum, bool> on;
    struct Store { int alignment = 4, row = 0, height = 0, skip_pixels = 0, skip_rows = 0, skip_images = 0; } pack, unpack;
    // The first pixel in the program's memory or the bound buffer; row and image: bytes to the next. Null: nothing there, or not enough.
    u_char* pixels(const Store& s, GLenum buffer, const void* at, int w, int h, int d, int bytes, size_t* row, size_t* image);

    std::shared_ptr<Share> share = std::make_shared<Share>();
    std::map<GLenum, std::shared_ptr<Buffer>> bound;  // but for the vertex array's own
    std::map<GLuint, std::shared_ptr<VertexArray>> arrays;
    std::shared_ptr<VertexArray> no_array = std::make_shared<VertexArray>(), array = no_array;
    GLuint array_name = 0, next_array = 1;
    std::shared_ptr<Program> program;
    GLuint program_name = 0;
    union Value { float f[4]; int i[4]; } attribute[16];  // where no array is on
    Range uniform_ranges[36];

    Unit units[32];
    int unit = 0;
    struct { int w = 0, h = 0, d = 0; const TextureFormat* f = nullptr; } proxy;
    std::map<GLuint, std::shared_ptr<Framebuffer>> framebuffers;  // null: a name only
    std::shared_ptr<Framebuffer> draw_to, read_from;              // null: the window
    GLuint draw_name = 0, read_name = 0, renderbuffer_name = 0, next_framebuffer = 1;
    std::shared_ptr<Texture> renderbuffer;
    GLenum window_draw = GL_BACK, window_read = GL_BACK;
    std::map<GLuint, std::shared_ptr<Query>> queries;
    std::map<GLenum, GLuint> asking;
    GLuint next_query = 1;

    GLenum blend_src = GL_ONE, blend_dst = GL_ZERO, blend_src_alpha = GL_ONE, blend_dst_alpha = GL_ZERO, blend_op = GL_FUNC_ADD, blend_op_alpha = GL_FUNC_ADD;
    float blend_color[4] = {};
    GLenum depth_func = GL_LESS;
    double depth_range[2] = {0, 1};
    struct Stencil { GLenum func = GL_ALWAYS, fail = GL_KEEP, depth_fail = GL_KEEP, pass = GL_KEEP; GLint ref = 0; GLuint mask = ~0u, write = ~0u; } stencil[2];
    GLenum cull = GL_BACK, front = GL_CCW, polygon = GL_FILL;
    float offset_factor = 0, offset_units = 0;
    GLuint restart = ~0u;

    Context() { on[GL_DITHER] = on[GL_MULTISAMPLE] = true; std::fill_n(&color_mask[0][0], 32, true); for (auto& v : attribute) v = {{0, 0, 0, 1}}; }
    void fail(GLenum e) { if (error == GL_NO_ERROR) error = e; }
    bool enabled(GLenum what) const { auto i = on.find(what); return i != on.end() && i->second; }
};
Context* current();

struct Entry { const char* name; PROC f; };
extern const Entry state_functions[], object_functions[], program_functions[], draw_functions[], texture_functions[], framebuffer_functions[], query_functions[];
PROC find(const char* name);  // a function that is there: "glClear"

Com<ID3DBlob> compile(const std::string& text, const char* entry, const char* kind, std::string* errors);
void forget(Device& d);       // other things have been set in Direct3D's context
#define NEED(c) Context* const c = current(); if (!c) return

}  // namespace gl
