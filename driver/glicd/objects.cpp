// Buffers and vertex arrays.
#include "gl.hpp"

#include <string.h>

namespace gl {

ID3D11Buffer* Buffer::on_gpu(Device& d) {
    if (data.empty()) return nullptr;
    if (!gpu) {
        D3D11_BUFFER_DESC b{UINT(data.size() + 3) & ~3u, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER | D3D11_BIND_SHADER_RESOURCE, 0, 0, 0};
        if (FAILED(d.device->CreateBuffer(&b, nullptr, gpu.put()))) return nullptr;
        dirty_from = 0, dirty_to = data.size();
    }
    if (dirty_from < dirty_to) {
        const D3D11_BOX box{UINT(dirty_from), 0, 0, UINT(dirty_to), 1, 1};
        d.context->UpdateSubresource(gpu.get(), 0, &box, data.data() + dirty_from, 0, 0);
        dirty_from = dirty_to = 0;
    }
    return gpu.get();
}

namespace {

std::shared_ptr<Buffer>* place(Context& c, GLenum target) { return target == GL_ELEMENT_ARRAY_BUFFER ? &c.array->elements : &c.bound[target]; }
Buffer* bound(Context& c, GLenum target) {
    Buffer* b = place(c, target)->get();
    if (!b) c.fail(GL_INVALID_OPERATION);
    return b;
}

void APIENTRY GenBuffers(GLsizei n, GLuint* to) {
    NEED(c);
    for (GLsizei i = 0; i < n; ++i) c->share->buffers[to[i] = c->share->next++] = nullptr;
}
void APIENTRY DeleteBuffers(GLsizei n, const GLuint* names) {
    NEED(c);
    for (GLsizei i = 0; i < n; ++i) {
        auto b = c->share->buffers.find(names[i]);
        if (!names[i] || b == c->share->buffers.end()) continue;
        if (b->second) {
            for (auto& [target, at] : c->bound) if (at == b->second) at.reset();
            if (c->array->elements == b->second) c->array->elements.reset();
            for (auto& a : c->array->a) if (a.buffer == b->second) a.buffer.reset(), a.on = false;
            for (auto& r : c->uniform_ranges) if (r.buffer == b->second) r = {};
        }
        c->share->buffers.erase(b);
    }
}
GLboolean APIENTRY IsBuffer(GLuint n) { NEED(c) 0; auto i = c->share->buffers.find(n); return i != c->share->buffers.end() && i->second; }
std::shared_ptr<Buffer> named(Context& c, GLuint n) {
    if (!n) return nullptr;
    auto& b = c.share->buffers[n];
    if (!b) b = std::make_shared<Buffer>(), c.share->next = std::max(c.share->next, n + 1);
    return b;
}
void APIENTRY BindBuffer(GLenum target, GLuint n) { NEED(c); *place(*c, target) = named(*c, n); }
void APIENTRY BindBufferRange(GLenum target, GLuint index, GLuint n, GLintptr offset, GLsizeiptr size) {
    NEED(c);
    const auto b = named(*c, n);
    c->bound[target] = b;
    if (target != GL_UNIFORM_BUFFER) return;
    if (index >= 36) return c->fail(GL_INVALID_VALUE);
    c->uniform_ranges[index] = {b, size_t(offset), size_t(size)};
}
void APIENTRY BindBufferBase(GLenum target, GLuint index, GLuint n) { BindBufferRange(target, index, n, 0, 0); }

void APIENTRY BufferData(GLenum target, GLsizeiptr size, const void* data, GLenum usage) {
    NEED(c);
    Buffer* b = bound(*c, target);
    if (!b) return;
    if (size < 0) return c->fail(GL_INVALID_VALUE);
    if (b->data.size() != size_t(size)) {
        Lock l(*Device::get());
        b->gpu.reset();
        b->data.resize(size);
    }
    if (data) memcpy(b->data.data(), data, size);
    b->usage = usage, b->mapped = 0;
    b->dirty_from = 0, b->dirty_to = size;
}
void APIENTRY BufferSubData(GLenum target, GLintptr at, GLsizeiptr size, const void* data) {
    NEED(c);
    Buffer* b = bound(*c, target);
    if (!b) return;
    if (at < 0 || size < 0 || size_t(at + size) > b->data.size()) return c->fail(GL_INVALID_VALUE);
    memcpy(b->data.data() + at, data, size);
    b->touch(at, at + size);
}
void APIENTRY GetBufferSubData(GLenum target, GLintptr at, GLsizeiptr size, void* to) {
    NEED(c);
    Buffer* b = bound(*c, target);
    if (!b) return;
    if (at < 0 || size < 0 || size_t(at + size) > b->data.size()) return c->fail(GL_INVALID_VALUE);
    memcpy(to, b->data.data() + at, size);
}
void APIENTRY CopyBufferSubData(GLenum from, GLenum to, GLintptr a, GLintptr b, GLsizeiptr size) {
    NEED(c);
    Buffer *x = bound(*c, from), *y = bound(*c, to);
    if (!x || !y) return;
    if (a < 0 || b < 0 || size < 0 || size_t(a + size) > x->data.size() || size_t(b + size) > y->data.size()) return c->fail(GL_INVALID_VALUE);
    memmove(y->data.data() + b, x->data.data() + a, size);
    y->touch(b, b + size);
}
void* APIENTRY MapBufferRange(GLenum target, GLintptr at, GLsizeiptr size, GLbitfield how) {
    NEED(c) nullptr;
    Buffer* b = bound(*c, target);
    if (!b) return nullptr;
    if (b->mapped) return c->fail(GL_INVALID_OPERATION), nullptr;
    if (at < 0 || size <= 0 || size_t(at + size) > b->data.size()) return c->fail(GL_INVALID_VALUE), nullptr;
    b->mapped = how, b->map_at = at, b->map_size = size;
    return b->data.data() + at;
}
void* APIENTRY MapBuffer(GLenum target, GLenum how) {
    NEED(c) nullptr;
    Buffer* b = bound(*c, target);
    return b ? MapBufferRange(target, 0, b->data.size(), how == GL_READ_ONLY ? GL_MAP_READ_BIT : GL_MAP_WRITE_BIT) : nullptr;
}
void APIENTRY FlushMappedBufferRange(GLenum target, GLintptr at, GLsizeiptr size) {
    NEED(c);
    if (Buffer* b = bound(*c, target)) b->touch(b->map_at + at, std::min<size_t>(b->map_at + at + size, b->data.size()));
}
GLboolean APIENTRY UnmapBuffer(GLenum target) {
    NEED(c) 0;
    Buffer* b = bound(*c, target);
    if (!b) return 0;
    if (!b->mapped) return c->fail(GL_INVALID_OPERATION), 0;
    if (b->mapped & GL_MAP_WRITE_BIT && !(b->mapped & GL_MAP_FLUSH_EXPLICIT_BIT)) b->touch(b->map_at, b->map_at + b->map_size);
    b->mapped = 0;
    return 1;
}
void APIENTRY GetBufferParameteriv(GLenum target, GLenum what, GLint* to) {
    NEED(c);
    Buffer* b = bound(*c, target);
    if (!b) return;
    *to = what == GL_BUFFER_SIZE ? GLint(b->data.size()) : what == GL_BUFFER_USAGE ? GLint(b->usage) : what == GL_BUFFER_MAPPED ? b->mapped != 0 : 0;
}

void APIENTRY GenVertexArrays(GLsizei n, GLuint* to) { NEED(c); for (GLsizei i = 0; i < n; ++i) c->arrays[to[i] = c->next_array++] = std::make_shared<VertexArray>(); }
void APIENTRY BindVertexArray(GLuint n) {
    NEED(c);
    auto i = c->arrays.find(n);
    if (n && i == c->arrays.end()) return c->fail(GL_INVALID_OPERATION);
    c->array = n ? i->second : c->no_array, c->array_name = n;
}
void APIENTRY DeleteVertexArrays(GLsizei n, const GLuint* names) {
    NEED(c);
    for (GLsizei i = 0; i < n; ++i) {
        if (names[i] && names[i] == c->array_name) BindVertexArray(0);
        c->arrays.erase(names[i]);
    }
}
GLboolean APIENTRY IsVertexArray(GLuint n) { NEED(c) 0; return c->arrays.count(n) != 0; }

void pointer(GLuint i, GLint size, GLenum type, bool normalized, bool integer, GLsizei stride, const void* at) {
    NEED(c);
    if (i >= 16 || stride < 0) return c->fail(GL_INVALID_VALUE);
    Attribute& a = c->array->a[i];
    a.size = size, a.type = type, a.normalized = normalized, a.integer = integer, a.stride = stride;
    a.pointer = static_cast<const u_char*>(at), a.buffer = c->bound[GL_ARRAY_BUFFER];
}
void APIENTRY VertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean n, GLsizei stride, const void* at) { pointer(i, size, type, n, false, stride, at); }
void APIENTRY VertexAttribIPointer(GLuint i, GLint size, GLenum type, GLsizei stride, const void* at) { pointer(i, size, type, false, true, stride, at); }
void APIENTRY EnableVertexAttribArray(GLuint i) { NEED(c); i < 16 ? void(c->array->a[i].on = true) : c->fail(GL_INVALID_VALUE); }
void APIENTRY DisableVertexAttribArray(GLuint i) { NEED(c); i < 16 ? void(c->array->a[i].on = false) : c->fail(GL_INVALID_VALUE); }
void APIENTRY VertexAttribDivisor(GLuint i, GLuint d) { NEED(c); i < 16 ? void(c->array->a[i].divisor = d) : c->fail(GL_INVALID_VALUE); }
void APIENTRY VertexAttrib4f(GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { NEED(c); if (i >= 16) return c->fail(GL_INVALID_VALUE); c->attribute[i] = {{x, y, z, w}}; }
void APIENTRY VertexAttrib3f(GLuint i, GLfloat x, GLfloat y, GLfloat z) { VertexAttrib4f(i, x, y, z, 1); }
void APIENTRY VertexAttrib2f(GLuint i, GLfloat x, GLfloat y) { VertexAttrib4f(i, x, y, 0, 1); }
void APIENTRY VertexAttrib1f(GLuint i, GLfloat x) { VertexAttrib4f(i, x, 0, 0, 1); }
void APIENTRY VertexAttrib4fv(GLuint i, const GLfloat* v) { VertexAttrib4f(i, v[0], v[1], v[2], v[3]); }
void APIENTRY VertexAttrib3fv(GLuint i, const GLfloat* v) { VertexAttrib4f(i, v[0], v[1], v[2], 1); }
void APIENTRY VertexAttrib2fv(GLuint i, const GLfloat* v) { VertexAttrib4f(i, v[0], v[1], 0, 1); }
void APIENTRY VertexAttribI4i(GLuint i, GLint x, GLint y, GLint z, GLint w) {
    NEED(c);
    if (i >= 16) return c->fail(GL_INVALID_VALUE);
    const int v[] = {x, y, z, w};
    memcpy(c->attribute[i].i, v, sizeof v);
}

}  // namespace

const Entry object_functions[] = {
#define F(name) {"gl" #name, reinterpret_cast<PROC>(name)}
    F(GenBuffers), F(DeleteBuffers), F(IsBuffer), F(BindBuffer), F(BindBufferRange), F(BindBufferBase), F(BufferData), F(BufferSubData), F(GetBufferSubData), F(CopyBufferSubData),
    F(MapBufferRange), F(MapBuffer), F(FlushMappedBufferRange), F(UnmapBuffer), F(GetBufferParameteriv), F(GenVertexArrays), F(BindVertexArray), F(DeleteVertexArrays), F(IsVertexArray),
    F(VertexAttribPointer), F(VertexAttribIPointer), F(EnableVertexAttribArray), F(DisableVertexAttribArray), F(VertexAttribDivisor), F(VertexAttrib4f), F(VertexAttrib3f),
    F(VertexAttrib2f), F(VertexAttrib1f), F(VertexAttrib4fv), F(VertexAttrib3fv), F(VertexAttrib2fv), F(VertexAttribI4i),
#undef F
    {}};

}  // namespace gl
