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

struct Share {  // what contexts can have together
    GLuint next = 1;
    std::map<GLuint, std::shared_ptr<Buffer>> buffers;
    std::map<GLuint, std::shared_ptr<ShaderObject>> shaders;
    std::map<GLuint, std::shared_ptr<Program>> programs;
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
    bool color_mask[4] = {true, true, true, true}, depth_mask = true;
    int viewport[4] = {}, scissor[4] = {};
    bool placed = false;  // viewport and scissor have their first size
    std::map<GLenum, bool> on;
    int pack_alignment = 4, pack_row = 0, unpack_alignment = 4, unpack_row = 0;

    std::shared_ptr<Share> share = std::make_shared<Share>();
    std::map<GLenum, std::shared_ptr<Buffer>> bound;  // but for the vertex array's own
    std::map<GLuint, std::shared_ptr<VertexArray>> arrays;
    std::shared_ptr<VertexArray> no_array = std::make_shared<VertexArray>(), array = no_array;
    GLuint array_name = 0, next_array = 1;
    std::shared_ptr<Program> program;
    GLuint program_name = 0;
    union Value { float f[4]; int i[4]; } attribute[16];  // where no array is on
    Range uniform_ranges[36];

    GLenum blend_src = GL_ONE, blend_dst = GL_ZERO, blend_src_alpha = GL_ONE, blend_dst_alpha = GL_ZERO, blend_op = GL_FUNC_ADD, blend_op_alpha = GL_FUNC_ADD;
    float blend_color[4] = {};
    GLenum depth_func = GL_LESS;
    double depth_range[2] = {0, 1};
    struct Stencil { GLenum func = GL_ALWAYS, fail = GL_KEEP, depth_fail = GL_KEEP, pass = GL_KEEP; GLint ref = 0; GLuint mask = ~0u, write = ~0u; } stencil[2];
    GLenum cull = GL_BACK, front = GL_CCW, polygon = GL_FILL;
    float offset_factor = 0, offset_units = 0;
    GLuint restart = ~0u;

    Context() { on[GL_DITHER] = true; for (auto& v : attribute) v = {{0, 0, 0, 1}}; }
    void fail(GLenum e) { if (error == GL_NO_ERROR) error = e; }
    bool enabled(GLenum what) const { auto i = on.find(what); return i != on.end() && i->second; }
};
Context* current();

struct Entry { const char* name; PROC f; };
extern const Entry state_functions[], object_functions[], program_functions[], draw_functions[];
PROC find(const char* name);  // a function that is there: "glClear"

Com<ID3DBlob> compile(const std::string& text, const char* entry, const char* kind, std::string* errors);
void forget(Device& d);       // other things have been set in Direct3D's context
#define NEED(c) Context* const c = current(); if (!c) return

}  // namespace gl
