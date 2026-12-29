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

    void fail(GLenum e) { if (error == GL_NO_ERROR) error = e; }
    bool enabled(GLenum what) const { auto i = on.find(what); return i != on.end() && i->second; }
};
Context* current();

PROC find(const char* name);  // a function that is there: "glClear"

}  // namespace gl
