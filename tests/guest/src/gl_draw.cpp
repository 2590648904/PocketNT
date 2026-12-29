// OpenGL as programs reach it, through Windows' opengl32.dll: a pixel format, a context, pictures that are read back.
#include <windows.h>

#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <stdio.h>

static void look(const char* what, int x, int y) {
    BYTE p[4] = {1, 2, 3, 4};
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p);
    printf("%s: %02x%02x%02x%02x\n", what, p[0], p[1], p[2], p[3]);
}

// What the window shows, as another program would see it.
static void shown(HWND w, const char* what, int x, int y) {
    HDC dc = GetDC(w);
    printf("%s: %06lx\n", what, GetPixel(dc, x, y));
    ReleaseDC(w, dc);
}

#define NEEDS(X) X(CREATESHADER, CreateShader) X(SHADERSOURCE, ShaderSource) X(COMPILESHADER, CompileShader) X(GETSHADERINFOLOG, GetShaderInfoLog) \
    X(GETSHADERIV, GetShaderiv) X(CREATEPROGRAM, CreateProgram) X(ATTACHSHADER, AttachShader) X(LINKPROGRAM, LinkProgram) X(GETPROGRAMIV, GetProgramiv) \
    X(GETPROGRAMINFOLOG, GetProgramInfoLog) X(USEPROGRAM, UseProgram) X(GETUNIFORMLOCATION, GetUniformLocation) X(UNIFORM4FV, Uniform4fv) X(UNIFORMMATRIX4FV, UniformMatrix4fv) \
    X(GENBUFFERS, GenBuffers) X(BINDBUFFER, BindBuffer) X(BUFFERDATA, BufferData) X(VERTEXATTRIBPOINTER, VertexAttribPointer) X(ENABLEVERTEXATTRIBARRAY, EnableVertexAttribArray) \
    X(GENVERTEXARRAYS, GenVertexArrays) X(BINDVERTEXARRAY, BindVertexArray) X(VERTEXATTRIBDIVISOR, VertexAttribDivisor) X(DRAWARRAYSINSTANCED, DrawArraysInstanced) \
    X(GETUNIFORMBLOCKINDEX, GetUniformBlockIndex) X(UNIFORMBLOCKBINDING, UniformBlockBinding) X(BINDBUFFERBASE, BindBufferBase) X(GETATTRIBLOCATION, GetAttribLocation) \
    X(DRAWELEMENTSBASEVERTEX, DrawElementsBaseVertex)
#define X(a, b) PFNGL##a##PROC gl##b;
NEEDS(X)
#undef X

static GLuint program(const char* v, const char* f) {
    GLuint p = glCreateProgram();
    char log[2000];
    for (int i = 0; i < 2; ++i) {
        GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(s, 1, i ? &f : &v, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) glGetShaderInfoLog(s, sizeof log, nullptr, log), printf("shader %d: %s\n", i, log);
        glAttachShader(p, s);
    }
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) glGetProgramInfoLog(p, sizeof log, nullptr, log), printf("program: %s\n", log);
    return p;
}

// Triangles with shaders, in a window of 300 x 150.
static void shaders() {
#define X(a, b) if (!(gl##b = (PFNGL##a##PROC)wglGetProcAddress("gl" #b))) return void(printf("no gl%s\n", #b));
    NEEDS(X)
#undef X
    const GLuint p = program(
        "#version 150\n"
        "#define SCALE 1.0\n"
        "in vec2 at; in vec4 color; in vec2 moved;\n"
        "uniform mat4 turn;\n"
        "layout(std140) uniform Scene { float dim; vec3 add; } scene;\n"
        "out vec4 c;\n"
        "void main() { c = color * scene.dim + vec4(scene.add, 0); gl_Position = turn * vec4(at * SCALE + moved, 0.0, 1.0); }\n",
        "#version 150\n"
        "in vec4 c; uniform vec4 tint[2]; out vec4 result;\n"
        "void main() { result = c * tint[1]; if (gl_FragCoord.x < 10.0) discard; }\n");
    GLuint array, b[4];
    glGenVertexArrays(1, &array);
    glBindVertexArray(array);
    glGenBuffers(4, b);
    // The left half, from the lowest row to the top; the two triangles have GL's order for the front.
    const struct { float x, y; BYTE c[4]; } v[] = {{-1, -1, {255, 0, 0, 255}}, {0, -1, {255, 0, 0, 255}}, {0, 1, {0, 0, 255, 255}}, {-1, 1, {0, 0, 255, 255}}};
    const WORD e[] = {0, 1, 2, 0, 2, 3};
    const float moved[] = {0, 0, 1, 0};
    const float scene[8] = {0.5f, 0, 0, 0, 0, 0.25f, 0, 0};
    glBindBuffer(GL_ARRAY_BUFFER, b[0]);
    glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STATIC_DRAW);
    const GLint at = glGetAttribLocation(p, "at"), color = glGetAttribLocation(p, "color"), move = glGetAttribLocation(p, "moved");
    glVertexAttribPointer(at, 2, GL_FLOAT, GL_FALSE, sizeof *v, nullptr);
    glVertexAttribPointer(color, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof *v, (void*)8);
    glEnableVertexAttribArray(at), glEnableVertexAttribArray(color);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b[1]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof e, e, GL_STATIC_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, b[2]);
    glBufferData(GL_UNIFORM_BUFFER, sizeof scene, scene, GL_DYNAMIC_DRAW);
    glUniformBlockBinding(p, glGetUniformBlockIndex(p, "Scene"), 3);
    glBindBufferBase(GL_UNIFORM_BUFFER, 3, b[2]);
    glUseProgram(p);
    const float one[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, tint[4] = {1, 1, 1, 1};
    glUniformMatrix4fv(glGetUniformLocation(p, "turn"), 1, GL_FALSE, one);
    glUniform4fv(glGetUniformLocation(p, "tint[1]"), 1, tint);
    glViewport(0, 0, 300, 150);  // it does not follow the window by itself
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_CULL_FACE);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr);
    printf("drawn: %x\n", glGetError());
    look("the lowest row, red and a little green", 100, 0);
    look("the highest, blue", 100, 149);
    look("discarded", 5, 75);
    look("the right half", 200, 75);
    glFrontFace(GL_CW);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr);
    look("the back is not drawn", 100, 0);
    glFrontFace(GL_CCW);
    // Twice, the second one moved to the right; from arrays, as a fan.
    glBindBuffer(GL_ARRAY_BUFFER, b[3]);
    glBufferData(GL_ARRAY_BUFFER, sizeof moved, moved, GL_STATIC_DRAW);
    glVertexAttribPointer(move, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glEnableVertexAttribArray(move), glVertexAttribDivisor(move, 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glClearColor(0, 0.5f, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArraysInstanced(GL_TRIANGLE_FAN, 0, 4, 2);
    printf("instances: %x\n", glGetError());
    look("left", 100, 0);
    look("right, added to green", 250, 0);
    glDisable(GL_BLEND), glDisable(GL_CULL_FACE);
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    WNDCLASSW c{};
    c.lpfnWndProc = DefWindowProcW, c.lpszClassName = L"gl", c.style = CS_OWNDC, c.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&c);
    HWND w = CreateWindowExW(0, L"gl", L"gl", WS_POPUP | WS_VISIBLE, 20, 20, 200, 100, nullptr, nullptr, c.hInstance, nullptr);
    HDC dc = GetDC(w);
    PIXELFORMATDESCRIPTOR p{sizeof p, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32}, q{};
    p.cDepthBits = 24, p.cStencilBits = 8;
    const int f = ChoosePixelFormat(dc, &p);
    DescribePixelFormat(dc, f, sizeof q, &q);
    printf("format: %d bits, depth %d, stencil %d, %s, %s\n", q.cColorBits, q.cDepthBits, q.cStencilBits, q.dwFlags & PFD_DOUBLEBUFFER ? "two buffers" : "one",
           q.dwFlags & PFD_GENERIC_FORMAT ? "Windows' own" : "a driver's");
    printf("set: %d, get: %d\n", SetPixelFormat(dc, f, &q), GetPixelFormat(dc) == f);
    HGLRC r = wglCreateContext(dc);
    printf("context: %d, current: %d\n", r != nullptr, wglMakeCurrent(dc, r));
    printf("vendor: %s\n", glGetString(GL_VENDOR));
    auto extensions = (PFNWGLGETEXTENSIONSSTRINGARBPROC)wglGetProcAddress("wglGetExtensionsStringARB");
    printf("wgl extensions: %s\n", extensions ? extensions(dc) : "none");

    GLint v[4] = {};
    glGetIntegerv(GL_VIEWPORT, v);
    printf("viewport: %d %d %d %d\n", v[0], v[1], v[2], v[3]);
    glClearColor(1, 0.5f, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    look("cleared", 0, 0);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 200, 40);  // the lowest 40 rows
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    look("below", 100, 39);
    look("above", 100, 40);
    look("outside", 200, 0);
    printf("swap: %d\n", SwapBuffers(dc));
    shown(w, "window, at the top", 100, 59);
    shown(w, "window, below", 100, 60);
    glScissor(0, 0, -1, 4);
    const GLenum first = glGetError();
    printf("error: %x, then %x\n", first, glGetError());

    SetWindowPos(w, nullptr, 0, 0, 300, 150, SWP_NOMOVE | SWP_NOZORDER);
    SwapBuffers(dc);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    look("larger", 299, 149);
    SwapBuffers(dc);
    shown(w, "window, larger", 299, 0);
    shaders();
    wglMakeCurrent(nullptr, nullptr);
    printf("deleted: %d\n", wglDeleteContext(r));
}
