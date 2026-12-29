// OpenGL's functions: state, clearing, reading back.
#include "gl.hpp"

#include <string.h>

#include <algorithm>
#include <utility>

namespace gl {
namespace {

void APIENTRY Enable(GLenum what) { NEED(c); c->on[what] = true; }
void APIENTRY Disable(GLenum what) { NEED(c); c->on[what] = false; }
GLboolean APIENTRY IsEnabled(GLenum what) { NEED(c) 0; return c->enabled(what); }
GLenum APIENTRY GetError() { NEED(c) GL_INVALID_OPERATION; return std::exchange(c->error, GLenum(GL_NO_ERROR)); }

void APIENTRY ClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) {
    NEED(c);
    const float v[] = {r, g, b, a};
    for (int i = 0; i < 4; ++i) c->clear_color[i] = std::clamp(v[i], 0.f, 1.f);
}
void APIENTRY ClearDepth(GLclampd v) { NEED(c); c->clear_depth = float(std::clamp(v, 0., 1.)); }
void APIENTRY ClearStencil(GLint v) { NEED(c); c->clear_stencil = u_char(v); }
void APIENTRY ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    NEED(c);
    c->color_mask[0] = r, c->color_mask[1] = g, c->color_mask[2] = b, c->color_mask[3] = a;
}
void APIENTRY DepthMask(GLboolean v) { NEED(c); c->depth_mask = v; }

void place(int* to, GLint x, GLint y, GLsizei w, GLsizei h) {
    NEED(c);
    if (w < 0 || h < 0) return c->fail(GL_INVALID_VALUE);
    to[0] = x, to[1] = y, to[2] = w, to[3] = h;
}
void APIENTRY Viewport(GLint x, GLint y, GLsizei w, GLsizei h) { NEED(c); place(c->viewport, x, y, w, h); }
void APIENTRY Scissor(GLint x, GLint y, GLsizei w, GLsizei h) { NEED(c); place(c->scissor, x, y, w, h); }

void APIENTRY Clear(GLbitfield what) {
    NEED(c);
    if (what & ~GLbitfield(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT)) return c->fail(GL_INVALID_VALUE);
    Device& d = *Device::get();
    Lock l(d);
    Surface& s = *c->surface;
    const bool* m = c->color_mask;
    if (what & GL_COLOR_BUFFER_BIT && m[0] && m[1] && m[2] && m[3]) {
        if (!c->enabled(GL_SCISSOR_TEST)) d.context->ClearRenderTargetView(s.target.get(), c->clear_color);
        else if (d.context1) {
            const D3D11_RECT r{std::max(c->scissor[0], 0), std::max(c->scissor[1], 0), std::min(c->scissor[0] + c->scissor[2], s.width),
                               std::min(c->scissor[1] + c->scissor[3], s.height)};
            if (r.left < r.right && r.top < r.bottom) d.context1->ClearView(s.target.get(), c->clear_color, &r, 1);
        }
    }
    const UINT parts = (what & GL_DEPTH_BUFFER_BIT && c->depth_mask ? D3D11_CLEAR_DEPTH : 0) | (what & GL_STENCIL_BUFFER_BIT ? D3D11_CLEAR_STENCIL : 0);
    if (parts && s.depth_view) d.context->ClearDepthStencilView(s.depth_view.get(), parts, c->clear_depth, c->clear_stencil);
}

void APIENTRY Flush() {
    NEED(c);
    Device& d = *Device::get();
    Lock l(d);
    if (!formats[c->format - 1].twice) c->surface->present(d);  // with one buffer this is when it shows
    d.context->Flush();
}
void APIENTRY Finish() { Flush(); }

const GLubyte* APIENTRY GetString(GLenum what) {
    NEED(c) nullptr;
    static std::string name = Device::get()->name + " (Direct3D 11)";
    const char* s = nullptr;
    switch (what) {
    case GL_VENDOR: s = "PocketNT"; break;
    case GL_RENDERER: s = name.c_str(); break;
    case GL_VERSION: s = "3.2.0 PocketNT"; break;
    case GL_SHADING_LANGUAGE_VERSION: s = "1.50 PocketNT"; break;
    case GL_EXTENSIONS: s = ""; break;
    default: c->fail(GL_INVALID_ENUM);
    }
    return reinterpret_cast<const GLubyte*>(s);
}

// Values of the state, as numbers. How many there are, or 0.
int value(Context& c, GLenum what, double* v) {
    auto four = [&](const auto* from) { return std::copy(from, from + 4, v), 4; };
    const Format& f = formats[c.format - 1];
    switch (what) {
    case GL_VIEWPORT: return four(c.viewport);
    case GL_SCISSOR_BOX: return four(c.scissor);
    case GL_COLOR_CLEAR_VALUE: return four(c.clear_color);
    case GL_COLOR_WRITEMASK: return four(c.color_mask);
    case GL_DEPTH_CLEAR_VALUE: return *v = c.clear_depth, 1;
    case GL_STENCIL_CLEAR_VALUE: return *v = c.clear_stencil, 1;
    case GL_DEPTH_WRITEMASK: return *v = c.depth_mask, 1;
    case GL_MAJOR_VERSION: return *v = 3, 1;
    case GL_MINOR_VERSION: return *v = 2, 1;
    case GL_NUM_EXTENSIONS: return *v = 0, 1;
    case GL_CURRENT_PROGRAM: return *v = c.program_name, 1;
    case GL_VERTEX_ARRAY_BINDING: return *v = c.array_name, 1;
    case GL_MAX_VERTEX_ATTRIBS: case GL_MAX_TEXTURE_IMAGE_UNITS: case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS: return *v = 16, 1;
    case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS: return *v = 32, 1;
    case GL_MAX_UNIFORM_BLOCK_SIZE: return *v = 65536, 1;
    case GL_MAX_UNIFORM_BUFFER_BINDINGS: return *v = 36, 1;
    case GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT: return *v = 256, 1;
    case GL_DOUBLEBUFFER: return *v = f.twice, 1;
    case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: return *v = 8, 1;
    case GL_DEPTH_BITS: return *v = f.depth, 1;
    case GL_STENCIL_BITS: return *v = f.stencil, 1;
    case GL_MAX_TEXTURE_SIZE: return *v = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION, 1;
    case GL_MAX_VIEWPORT_DIMS: return v[0] = v[1] = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION, 2;
    case GL_PACK_ALIGNMENT: return *v = c.pack_alignment, 1;
    case GL_PACK_ROW_LENGTH: return *v = c.pack_row, 1;
    case GL_UNPACK_ALIGNMENT: return *v = c.unpack_alignment, 1;
    case GL_UNPACK_ROW_LENGTH: return *v = c.unpack_row, 1;
    }
    if (auto i = c.on.find(what); i != c.on.end()) return *v = i->second, 1;
    say("[pntgl] glGet: %04x is not known", what);
    return c.fail(GL_INVALID_ENUM), 0;
}
template <typename T>
void get(GLenum what, T* to) {
    NEED(c);
    double v[16];
    const int n = value(*c, what, v);
    for (int i = 0; i < n; ++i) to[i] = T(v[i]);
}
void APIENTRY GetIntegerv(GLenum what, GLint* to) { get(what, to); }
void APIENTRY GetFloatv(GLenum what, GLfloat* to) { get(what, to); }
void APIENTRY GetDoublev(GLenum what, GLdouble* to) { get(what, to); }
void APIENTRY GetBooleanv(GLenum what, GLboolean* to) {
    NEED(c);
    double v[16];
    const int n = value(*c, what, v);
    for (int i = 0; i < n; ++i) to[i] = v[i] != 0;
}

void APIENTRY BlendFuncSeparate(GLenum s, GLenum d, GLenum sa, GLenum da) { NEED(c); c->blend_src = s, c->blend_dst = d, c->blend_src_alpha = sa, c->blend_dst_alpha = da; }
void APIENTRY BlendFunc(GLenum s, GLenum d) { BlendFuncSeparate(s, d, s, d); }
void APIENTRY BlendEquationSeparate(GLenum a, GLenum b) { NEED(c); c->blend_op = a, c->blend_op_alpha = b; }
void APIENTRY BlendEquation(GLenum a) { BlendEquationSeparate(a, a); }
void APIENTRY BlendColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { NEED(c); c->blend_color[0] = r, c->blend_color[1] = g, c->blend_color[2] = b, c->blend_color[3] = a; }
void APIENTRY DepthFunc(GLenum f) { NEED(c); c->depth_func = f; }
void APIENTRY DepthRange(GLclampd a, GLclampd b) { NEED(c); c->depth_range[0] = std::clamp(a, 0., 1.), c->depth_range[1] = std::clamp(b, 0., 1.); }
void APIENTRY DepthRangef(GLfloat a, GLfloat b) { DepthRange(a, b); }
void APIENTRY ClearDepthf(GLfloat v) { ClearDepth(v); }
template <typename F>
void sides(GLenum side, F f) {
    NEED(c);
    if (side != GL_FRONT && side != GL_BACK && side != GL_FRONT_AND_BACK) return c->fail(GL_INVALID_ENUM);
    if (side != GL_BACK) f(c->stencil[0]);
    if (side != GL_FRONT) f(c->stencil[1]);
}
void APIENTRY StencilFuncSeparate(GLenum side, GLenum f, GLint ref, GLuint mask) { sides(side, [&](auto& s) { s.func = f, s.ref = ref, s.mask = mask; }); }
void APIENTRY StencilFunc(GLenum f, GLint ref, GLuint mask) { StencilFuncSeparate(GL_FRONT_AND_BACK, f, ref, mask); }
void APIENTRY StencilOpSeparate(GLenum side, GLenum a, GLenum b, GLenum d) { sides(side, [&](auto& s) { s.fail = a, s.depth_fail = b, s.pass = d; }); }
void APIENTRY StencilOp(GLenum a, GLenum b, GLenum d) { StencilOpSeparate(GL_FRONT_AND_BACK, a, b, d); }
void APIENTRY StencilMaskSeparate(GLenum side, GLuint m) { sides(side, [&](auto& s) { s.write = m; }); }
void APIENTRY StencilMask(GLuint m) { StencilMaskSeparate(GL_FRONT_AND_BACK, m); }
void APIENTRY CullFace(GLenum v) { NEED(c); c->cull = v; }
void APIENTRY FrontFace(GLenum v) { NEED(c); c->front = v; }
void APIENTRY PolygonMode(GLenum, GLenum v) { NEED(c); c->polygon = v; }
void APIENTRY PolygonOffset(GLfloat f, GLfloat u) { NEED(c); c->offset_factor = f, c->offset_units = u; }
void APIENTRY LineWidth(GLfloat) {}  // Direct3D has lines of one pixel only
void APIENTRY PointSize(GLfloat) {}
void APIENTRY Hint(GLenum, GLenum) {}
void APIENTRY PrimitiveRestartIndex(GLuint v) { NEED(c); c->restart = v; }
const GLubyte* APIENTRY GetStringi(GLenum, GLuint) { NEED(c) nullptr; return c->fail(GL_INVALID_VALUE), nullptr; }

void APIENTRY PixelStorei(GLenum what, GLint v) {
    NEED(c);
    const bool step = v == 1 || v == 2 || v == 4 || v == 8;
    switch (what) {
    case GL_PACK_ALIGNMENT: return step ? void(c->pack_alignment = v) : c->fail(GL_INVALID_VALUE);
    case GL_UNPACK_ALIGNMENT: return step ? void(c->unpack_alignment = v) : c->fail(GL_INVALID_VALUE);
    case GL_PACK_ROW_LENGTH: return v >= 0 ? void(c->pack_row = v) : c->fail(GL_INVALID_VALUE);
    case GL_UNPACK_ROW_LENGTH: return v >= 0 ? void(c->unpack_row = v) : c->fail(GL_INVALID_VALUE);
    }
    c->fail(GL_INVALID_ENUM);
}

void APIENTRY ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid* to) {
    NEED(c);
    if (w < 0 || h < 0) return c->fail(GL_INVALID_VALUE);
    const int size = format == GL_RGBA || format == GL_BGRA_EXT ? 4 : format == GL_RGB ? 3 : 0;
    if (!size || type != GL_UNSIGNED_BYTE) return say("[pntgl] glReadPixels: %04x of %04x is not there yet", format, type), c->fail(GL_INVALID_ENUM);
    Device& d = *Device::get();
    Lock l(d);
    Surface& s = *c->surface;
    D3D11_TEXTURE2D_DESC t;
    s.color->GetDesc(&t);
    t.Usage = D3D11_USAGE_STAGING, t.BindFlags = 0, t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Com<ID3D11Texture2D> copy;
    D3D11_MAPPED_SUBRESOURCE at;
    if (FAILED(d.device->CreateTexture2D(&t, nullptr, copy.put()))) return c->fail(GL_OUT_OF_MEMORY);
    d.context->CopyResource(copy.get(), s.color.get());
    if (FAILED(d.context->Map(copy.get(), 0, D3D11_MAP_READ, 0, &at))) return c->fail(GL_OUT_OF_MEMORY);
    const size_t row = (size_t(c->pack_row ? c->pack_row : w) * size + c->pack_alignment - 1) / c->pack_alignment * c->pack_alignment;
    for (int j = std::max(0, -y); j < h && y + j < s.height; ++j)
        for (int i = std::max(0, -x); i < w && x + i < s.width; ++i) {
            const u_char* p = static_cast<u_char*>(at.pData) + size_t(y + j) * at.RowPitch + size_t(x + i) * 4;
            u_char* q = static_cast<u_char*>(to) + row * j + size_t(i) * size;
            const bool turned = format == GL_BGRA_EXT;
            q[0] = p[turned ? 2 : 0], q[1] = p[1], q[2] = p[turned ? 0 : 2];
            if (size == 4) q[3] = p[3];
        }
    d.context->Unmap(copy.get(), 0);
}

}  // namespace

const Entry state_functions[] = {
#define F(name) {"gl" #name, reinterpret_cast<PROC>(name)}
    F(Enable), F(Disable), F(IsEnabled), F(GetError), F(ClearColor), F(ClearDepth), F(ClearStencil), F(ColorMask), F(DepthMask),
    F(Viewport), F(Scissor), F(Clear), F(Flush), F(Finish), F(GetString), F(GetIntegerv), F(GetFloatv), F(GetDoublev), F(GetBooleanv),
    F(PixelStorei), F(ReadPixels), F(BlendFunc), F(BlendFuncSeparate), F(BlendEquation), F(BlendEquationSeparate), F(BlendColor), F(DepthFunc), F(DepthRange),
    F(DepthRangef), F(ClearDepthf), F(StencilFunc), F(StencilFuncSeparate), F(StencilOp), F(StencilOpSeparate), F(StencilMask), F(StencilMaskSeparate), F(CullFace), F(FrontFace),
    F(PolygonMode), F(PolygonOffset), F(LineWidth), F(PointSize), F(Hint), F(PrimitiveRestartIndex), F(GetStringi),
#undef F
    {}};

PROC find(const char* name) {
    for (const Entry* all : {state_functions, object_functions, program_functions, draw_functions})
        for (; all->name; ++all)
            if (!strcmp(all->name, name)) return all->f;
    return nullptr;
}

}  // namespace gl
