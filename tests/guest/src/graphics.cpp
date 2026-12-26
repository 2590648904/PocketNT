// Direct3D 11 through WARP, Direct2D with DirectWrite, and DirectComposition: draws in a window
// and looks at the pixels that arrive.
#include <windows.h>
#include <initguid.h>
#include <d2d1.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <stdio.h>

#define CK(x) \
    do { \
        HRESULT hr_ = (x); \
        if (FAILED(hr_)) { \
            printf("%s: %08lx\n", #x, hr_); \
            return 1; \
        } \
    } while (0)

static HWND make(const char* title) {
    RECT r = {0, 0, 320, 240};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, 0);
    HWND h = CreateWindowA("graphics", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, r.right - r.left, r.bottom - r.top, 0, 0, 0, 0);
    GetClientRect(h, &r);
    printf("%s: client area %ldx%ld\n", title, r.right, r.bottom);
    return h;
}
static D3D_DRIVER_TYPE g_driver = D3D_DRIVER_TYPE_WARP;  // the GPU's with an argument

static void look(HWND h, int x, int y) {
    HDC dc = GetDC(h);
    printf("  pixel %d,%d is %06lx\n", x, y, GetPixel(dc, x, y));
    ReleaseDC(h, dc);
}

static const char kShaders[] =
    "float4 vs(uint i : SV_VertexID) : SV_Position { float2 p[3] = {float2(-1, -1), float2(-1, 3), float2(3, -1)}; return float4(p[i] * float2(0.5, 1), 0, 1); }"
    "float4 ps(float4 p : SV_Position) : SV_Target { return p.y < 120 ? float4(1, 0, 0, 1) : float4(0, 0, 1, 1); }";

static int direct3d(DXGI_SWAP_EFFECT effect) {
    HWND h = make(effect == DXGI_SWAP_EFFECT_DISCARD ? "Direct3D, blt model" : "Direct3D, flip model");
    DXGI_SWAP_CHAIN_DESC sd = {{320, 240, {60, 1}, DXGI_FORMAT_R8G8B8A8_UNORM}, {1, 0}, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, h, TRUE, effect, 0};
    ID3D11Device* d;
    ID3D11DeviceContext* c;
    IDXGISwapChain* sc;
    D3D_FEATURE_LEVEL level;
    CK(D3D11CreateDeviceAndSwapChain(0, g_driver, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &sc, &d, &level, &c));
    printf("  feature level %x\n", level);
    ID3D11Texture2D* back;
    CK(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back));
    ID3D11RenderTargetView* view;
    CK(d->CreateRenderTargetView(back, 0, &view));
    ID3DBlob *vb, *pb;
    CK(D3DCompile(kShaders, sizeof kShaders - 1, 0, 0, 0, "vs", "vs_4_0", 0, 0, &vb, 0));
    CK(D3DCompile(kShaders, sizeof kShaders - 1, 0, 0, 0, "ps", "ps_4_0", 0, 0, &pb, 0));
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    CK(d->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), 0, &vs));
    CK(d->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), 0, &ps));
    D3D11_VIEWPORT vp = {0, 0, 320, 240, 0, 1};
    const float green[4] = {0, 1, 0, 1};
    c->OMSetRenderTargets(1, &view, 0);
    c->RSSetViewports(1, &vp);
    c->ClearRenderTargetView(view, green);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(vs, 0, 0);
    c->PSSetShader(ps, 0, 0);
    c->Draw(3, 0);
    CK(sc->Present(0, 0));
    look(h, 90, 60);
    look(h, 90, 180);
    look(h, 310, 10);
    DestroyWindow(h);
    return 0;
}

static int direct2d() {
    HWND h = make("Direct2D");
    ID2D1Factory* f;
    CK(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_ID2D1Factory, 0, (void**)&f));
    D2D1_RENDER_TARGET_PROPERTIES p = {};
    D2D1_HWND_RENDER_TARGET_PROPERTIES hp = {h, {320, 240}, D2D1_PRESENT_OPTIONS_NONE};
    ID2D1HwndRenderTarget* rt;
    CK(f->CreateHwndRenderTarget(&p, &hp, &rt));
    IDWriteFactory* dw;
    CK(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dw));
    IDWriteTextFormat* tf;
    CK(dw->CreateTextFormat(L"Segoe UI", 0, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 32, L"en-us", &tf));
    D2D1_COLOR_F white = {1, 1, 1, 1}, black = {0, 0, 0, 1}, blue = {0, 0, 1, 1};
    ID2D1SolidColorBrush *b1, *b2;
    CK(rt->CreateSolidColorBrush(&black, 0, &b1));
    CK(rt->CreateSolidColorBrush(&blue, 0, &b2));
    rt->BeginDraw();
    rt->Clear(&white);
    D2D1_RECT_F box = {10, 10, 310, 60};
    rt->DrawText(L"PocketNT", 8, tf, &box, b1, D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    D2D1_ELLIPSE e = {{160, 150}, 80, 50};
    rt->FillEllipse(&e, b2);
    CK(rt->EndDraw(0, 0));
    look(h, 160, 150);
    look(h, 85, 105);
    HDC dc = GetDC(h);
    int ink = 0;
    for (int y = 10; y < 60; ++y)
        for (int x = 10; x < 310; ++x) ink += (GetPixel(dc, x, y) & 0xFF) < 128;
    ReleaseDC(h, dc);
    printf("  the text has %s\n", ink > 400 && ink < 2500 ? "a plausible amount of ink" : "too little or too much ink");
    // Text on a bitmap of GDI's, as Windows' own dialogs draw it.
    IDWriteGdiInterop* gdi;
    IDWriteBitmapRenderTarget* bitmap;
    CK(dw->GetGdiInterop(&gdi));
    CK(gdi->CreateBitmapRenderTarget(0, 200, 40, &bitmap));
    LOGFONTW lf = {};
    lf.lfHeight = -24;
    lstrcpyW(lf.lfFaceName, L"Segoe UI");
    IDWriteFont* font;
    IDWriteFontFace* face;
    IDWriteRenderingParams* params;
    CK(gdi->CreateFontFromLOGFONT(&lf, &font));
    CK(font->CreateFontFace(&face));
    CK(dw->CreateRenderingParams(&params));
    UINT32 code = 'H';
    UINT16 glyph;
    CK(face->GetGlyphIndices(&code, 1, &glyph));
    FLOAT advance = 20;
    DWRITE_GLYPH_RUN run = {face, 24, 1, &glyph, &advance, 0, FALSE, 0};
    CK(bitmap->DrawGlyphRun(10, 30, DWRITE_MEASURING_MODE_NATURAL, &run, params, RGB(255, 255, 255), 0));
    ink = 0;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 200; ++x) ink += (GetPixel(bitmap->GetMemoryDC(), x, y) & 0xFF) > 128;
    printf("  on a bitmap of GDI's: %s\n", ink > 30 && ink < 400 ? "text" : "no text");
    DestroyWindow(h);
    return 0;
}

static int composition() {
    HWND h = make("DirectComposition");
    ID3D11Device* d;
    CK(D3D11CreateDevice(0, g_driver, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, 0, 0, D3D11_SDK_VERSION, &d, 0, 0));
    IDXGIDevice* xd;
    CK(d->QueryInterface(__uuidof(IDXGIDevice), (void**)&xd));
    IDXGIFactory2* f;
    CK(CreateDXGIFactory2(0, __uuidof(IDXGIFactory2), (void**)&f));
    DXGI_SWAP_CHAIN_DESC1 sd = {100, 100, DXGI_FORMAT_B8G8R8A8_UNORM, 0, {1, 0}, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, DXGI_SCALING_STRETCH, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, DXGI_ALPHA_MODE_PREMULTIPLIED, 0};
    IDXGISwapChain1* sc;
    CK(f->CreateSwapChainForComposition(d, &sd, 0, &sc));
    IDCompositionDevice* dc;
    CK(DCompositionCreateDevice(xd, __uuidof(IDCompositionDevice), (void**)&dc));
    IDCompositionTarget* t;
    CK(dc->CreateTargetForHwnd(h, TRUE, &t));
    IDCompositionVisual *root, *a;
    CK(dc->CreateVisual(&root));
    CK(dc->CreateVisual(&a));
    CK(a->SetContent(sc));
    CK(a->SetOffsetX(20.f));
    CK(root->AddVisual(a, FALSE, 0));
    IDCompositionSurface* s;
    CK(dc->CreateSurface(64, 64, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &s));
    CK(root->SetContent(s));
    ID3D11Texture2D* tx;
    POINT at;
    CK(s->BeginDraw(0, __uuidof(ID3D11Texture2D), (void**)&tx, &at));
    tx->Release();
    CK(s->EndDraw());
    CK(t->SetRoot(root));
    CK(dc->Commit());
    CK(dc->WaitForCommitCompletion());
    for (int i = 0; i < 5; ++i) CK(sc->Present(0, 0));
    printf("  five frames shown\n");
    DestroyWindow(h);
    return 0;
}

int main(int argc, char**) {
    if (argc > 1) g_driver = D3D_DRIVER_TYPE_HARDWARE;
    setvbuf(stdout, 0, _IONBF, 0);
    WNDCLASSA wc = {};
    wc.lpfnWndProc = DefWindowProcA;
    wc.lpszClassName = "graphics";
    RegisterClassA(&wc);
    return direct3d(DXGI_SWAP_EFFECT_DISCARD) || direct3d(DXGI_SWAP_EFFECT_FLIP_DISCARD) || direct2d() || composition();
}
