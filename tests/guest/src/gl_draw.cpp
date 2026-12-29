// OpenGL as programs reach it, through Windows' opengl32.dll: a pixel format, a context, pictures that are read back.
#include <windows.h>

#include <GL/gl.h>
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
    wglMakeCurrent(nullptr, nullptr);
    printf("deleted: %d\n", wglDeleteContext(r));
}
