/*
 * svbd_presenter_d3d11.c - direct mode presenter for Windows (Direct3D 11).
 *
 * SteamVR's compositor renders into texture sets we allocate (shared D3D11
 * textures), submits one layer per frame and calls Present. We draw both
 * eyes side by side into a borderless window that covers the monitor the
 * host captures (display_target: by default the virtual one), then stamp the pose ID of the frame
 * in the top-left corner of the left eye (see docs/pose-mark.md).
 *
 * The compositor calls SubmitLayer once per layer (the scene, then every
 * overlay: dashboard, SteamVR hub, keyboard...). All of them are drawn, in
 * order, the first one opaque and the others alpha blended over it. When
 * the pose mark has its own strip (mark_strip), the eye images start below
 * it and the strip is black except for the mark.
 *
 * Calls arrive from several vrserver threads, so everything runs under one
 * lock. The window lives on its own thread with a message loop.
 */
#define COBJMACROS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "svb/display_target.h"
#include "svb/pose_mark.h"
#include "svbd.h"

enum {
    MAX_SETS = 64,
    MAX_SYNC = 8,
    MAX_LAYERS = 16,
    SYNC_TIMEOUT_MS = 100,
    DIAG_FRAMES = 3, /* frames logged in detail after the layer layout changes */
};

typedef struct swap_set {
    bool used;
    uint32_t pid;
    uint32_t index; /* texture the compositor renders into next */
    uint32_t samples;
    ID3D11Texture2D *tex[3];
    ID3D11Texture2D *resolved[3]; /* only with MSAA */
    ID3D11ShaderResourceView *srv[3];
    HANDLE handle[3];
    DXGI_FORMAT format;
    DXGI_FORMAT view_format;
    bool srgb;
} swap_set;

typedef struct sync_entry {
    HANDLE handle;
    IDXGIKeyedMutex *mutex;
} sync_entry;

typedef struct blit_constants {
    float uv[4];   /* u_min, v_min, u_max, v_max */
    float mode[4]; /* x: 1 = opaque (scene layer), 0 = keep the texture's alpha */
} blit_constants;

typedef struct layer {
    uint64_t tex[2];
    svbd_texture_bounds bounds[2];
    svb_quat rotation[2];
} layer;

struct svbd_presenter {
    svbd_settings s;
    CRITICAL_SECTION lock;

    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IDXGIFactory2 *factory;
    LUID luid;

    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11SamplerState *sampler;
    ID3D11Buffer *constants;
    ID3D11RasterizerState *raster;
    ID3D11BlendState *blend_over;

    /* Window thread. */
    HANDLE thread;
    HANDLE window_ready;
    HWND hwnd;
    RECT rect;
    bool monitor_found; /* rect is the chosen monitor */

    IDXGISwapChain1 *swap;
    ID3D11RenderTargetView *rtv_unorm;
    ID3D11RenderTargetView *rtv_srgb;
    uint32_t width;
    uint32_t height;

    ID3D11Texture2D *mark_tex;
    uint8_t *mark_gray;
    uint8_t *mark_bgra;
    uint32_t mark_w, mark_h;

    swap_set sets[MAX_SETS];
    sync_entry syncs[MAX_SYNC];

    /* Frame being built. */
    layer layers[MAX_LAYERS];
    uint32_t layer_count;
    uint32_t layers_dropped;
    svb_quat layer_rotation; /* first layer, left eye */
    bool frame_ready;

    /* Diagnostics (docs/driver.md, "Reading the log"). */
    uint64_t frames;
    uint64_t frames_no_texture;
    uint64_t frames_sync_timeout;
    uint32_t last_layer_count;
    uint32_t diag_left;
    uint32_t max_layers;
    float max_eye_pose_deg;   /* left vs right mHmdPose of a layer */
    float max_layer_pose_deg; /* layer n vs layer 0 */
};

static const char BLIT_HLSL[] = "cbuffer B : register(b0) { float4 uv; float4 mode; };\n"
                                "Texture2D t : register(t0);\n"
                                "SamplerState s : register(s0);\n"
                                "struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
                                "V vs(uint id : SV_VertexID) {\n"
                                "    V o;\n"
                                "    float2 p = float2((id << 1) & 2, id & 2);\n"
                                "    o.pos = float4(p * float2(2, -2) + float2(-1, 1), 0, 1);\n"
                                "    o.uv = lerp(uv.xy, uv.zw, p);\n"
                                "    return o;\n"
                                "}\n"
                                "float4 ps(V i) : SV_Target {\n"
                                "    float4 c = t.Sample(s, i.uv);\n"
                                "    return float4(c.rgb, mode.x > 0.5 ? 1.0 : c.a);\n"
                                "}\n";

/* ---- Helpers ---------------------------------------------------------------- */

#define SAFE_RELEASE(Iface, p)                                                                     \
    do {                                                                                           \
        if (p) {                                                                                   \
            Iface##_Release(p);                                                                    \
            (p) = NULL;                                                                            \
        }                                                                                          \
    } while (0)

static uint64_t handle_to_u64(HANDLE h)
{
    return (uint64_t)(uintptr_t)h;
}

static HANDLE u64_to_handle(uint64_t v)
{
    return (HANDLE)(uintptr_t)v;
}

/* Format to sample from; typeless formats get their UNORM view. */
static DXGI_FORMAT view_format(DXGI_FORMAT f, bool *srgb)
{
    *srgb = false;
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
        *srgb = true;
        return f;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
        return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
        return f;
    }
}

static swap_set *find_set(svbd_presenter *p, uint64_t handle, uint32_t *tex_index)
{
    if (handle == 0) {
        return NULL;
    }
    for (int i = 0; i < MAX_SETS; i++) {
        swap_set *set = &p->sets[i];
        if (!set->used) {
            continue;
        }
        for (uint32_t k = 0; k < 3; k++) {
            if (handle_to_u64(set->handle[k]) == handle) {
                if (tex_index) {
                    *tex_index = k;
                }
                return set;
            }
        }
    }
    return NULL;
}

static void free_set(swap_set *set)
{
    for (int k = 0; k < 3; k++) {
        SAFE_RELEASE(ID3D11ShaderResourceView, set->srv[k]);
        SAFE_RELEASE(ID3D11Texture2D, set->resolved[k]);
        SAFE_RELEASE(ID3D11Texture2D, set->tex[k]);
        set->handle[k] = NULL;
    }
    set->used = false;
}

/* ---- Window thread ---------------------------------------------------------- */

/* Picks the monitor for the HMD window from display_target (see
 * svb/display_target.h), switching Windows from Duplicate to Extend first
 * when allowed. False if no monitor fits: the caller opens a normal window. */
static bool choose_monitor(const svbd_settings *s, RECT *out)
{
    svb_display_target t;
    if (!svb_display_target_parse(s->display_target, &t)) {
        svbd_log("display_target '%s' not understood: using auto", s->display_target);
        (void)svb_display_target_parse("auto", &t);
    }
    if (t.kind == SVB_DISPLAY_AUTO && s->monitor_index >= 0) {
        t.kind = SVB_DISPLAY_INDEX; /* older monitor_index setting */
        t.index = s->monitor_index;
    }
    const uint32_t want_w = 2u * s->eye_width;
    const uint32_t want_h = s->eye_height;

    svb_monitor_info mons[16];
    bool mirrored = false;
    int n = svb_display_list(mons, 16, &mirrored);
    if (mirrored && t.kind != SVB_DISPLAY_PRIMARY) {
        if (s->extend_desktop) {
            svbd_log("Windows is duplicating displays: switching to Extend (like Win+P)");
            if (svb_display_extend(4000)) {
                n = svb_display_list(mons, 16, &mirrored);
            } else {
                svbd_log("could not switch to Extend: press Win+P and choose Extend");
            }
        } else {
            svbd_log("Windows is duplicating displays and extend is off: SteamVR will show on "
                     "every mirrored screen (Win+P -> Extend to avoid it)");
        }
    }
    for (int i = 0; i < n; i++) {
        svbd_log("monitor %d: %s '%s' %ux%u at (%ld,%ld)%s%s", i, mons[i].gdi_name,
                 mons[i].friendly, mons[i].width, mons[i].height, (long)mons[i].x, (long)mons[i].y,
                 mons[i].primary ? " main" : "", mons[i].is_virtual ? " virtual" : "");
    }
    const int i = svb_display_pick(&t, mons, (size_t)n, want_w, want_h);
    if (i < 0) {
        svbd_log("no monitor fits display target '%s' (stream %ux%u); see docs/setup.md, "
                 "\"Which monitor\"",
                 s->display_target, want_w, want_h);
        return false;
    }
    const svb_monitor_info *m = &mons[i];
    svbd_log("VR window on monitor %d (%s '%s', target '%s')", i, m->gdi_name, m->friendly,
             s->display_target);
    if (m->width != want_w || m->height != want_h) {
        svbd_log("that monitor is %ux%u, not the stream's %ux%u: the host scales it, the image "
                 "is softer and the pose mark may not be read. Set the monitor to %ux%u.",
                 m->width, m->height, want_w, want_h, want_w, want_h);
    }
    out->left = m->x;
    out->top = m->y;
    out->right = m->x + (LONG)m->width;
    out->bottom = m->y + (LONG)m->height;
    return true;
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE; /* never steal focus from the game */
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static DWORD WINAPI window_thread(LPVOID arg)
{
    svbd_presenter *p = arg;
    const HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)); /* IDC_ARROW */
    wc.lpszClassName = L"sunshineVRbridgeHmd";
    (void)RegisterClassW(&wc);

    DWORD style;
    DWORD ex = WS_EX_NOACTIVATE;
    RECT r;
    if (p->monitor_found) {
        r = p->rect;
        style = WS_POPUP | WS_VISIBLE;
        ex |= WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    } else {
        svbd_log("using a normal window instead of a monitor");
        r.left = 100;
        r.top = 100;
        r.right = r.left + (LONG)p->s.eye_width; /* half size */
        r.bottom = r.top + (LONG)p->s.eye_height / 2;
        style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    }
    p->rect = r;
    p->hwnd = CreateWindowExW(ex, wc.lpszClassName, L"sunshineVRbridge HMD", style, r.left, r.top,
                              r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    SetEvent(p->window_ready);
    if (!p->hwnd) {
        return 1;
    }
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

/* ---- Device setup ----------------------------------------------------------- */

typedef HRESULT(WINAPI *d3d_compile_fn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *,
                                        ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **,
                                        ID3DBlob **);

static bool create_shaders(svbd_presenter *p)
{
    /* d3dcompiler_47 ships with Windows 10+; loading it at run time keeps the
     * build free of an import library that not every toolchain has. */
    HMODULE lib = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!lib) {
        svbd_log("d3dcompiler_47.dll not found");
        return false;
    }
    FARPROC fp = GetProcAddress(lib, "D3DCompile");
    d3d_compile_fn compile;
    memcpy(&compile, &fp, sizeof compile); /* function pointer cast without warnings */
    if (!compile) {
        FreeLibrary(lib);
        return false;
    }
    ID3DBlob *vs = NULL, *ps = NULL, *err = NULL;
    HRESULT hr = compile(BLIT_HLSL, sizeof BLIT_HLSL - 1, "blit", NULL, NULL, "vs", "vs_4_0", 0, 0,
                         &vs, &err);
    if (SUCCEEDED(hr)) {
        hr = compile(BLIT_HLSL, sizeof BLIT_HLSL - 1, "blit", NULL, NULL, "ps", "ps_4_0", 0, 0, &ps,
                     &err);
    }
    if (FAILED(hr)) {
        svbd_log("shader compile failed: %s",
                 err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
    } else {
        hr = ID3D11Device_CreateVertexShader(p->dev, ID3D10Blob_GetBufferPointer(vs),
                                             ID3D10Blob_GetBufferSize(vs), NULL, &p->vs);
        if (SUCCEEDED(hr)) {
            hr = ID3D11Device_CreatePixelShader(p->dev, ID3D10Blob_GetBufferPointer(ps),
                                                ID3D10Blob_GetBufferSize(ps), NULL, &p->ps);
        }
    }
    SAFE_RELEASE(ID3D10Blob, vs);
    SAFE_RELEASE(ID3D10Blob, ps);
    SAFE_RELEASE(ID3D10Blob, err);
    FreeLibrary(lib);
    if (FAILED(hr)) {
        return false;
    }

    D3D11_SAMPLER_DESC sd;
    memset(&sd, 0, sizeof sd);
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BUFFER_DESC bd;
    memset(&bd, 0, sizeof bd);
    bd.ByteWidth = sizeof(blit_constants);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof rd);
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    D3D11_BLEND_DESC bl;
    memset(&bl, 0, sizeof bl);
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    return SUCCEEDED(ID3D11Device_CreateSamplerState(p->dev, &sd, &p->sampler)) &&
           SUCCEEDED(ID3D11Device_CreateBuffer(p->dev, &bd, NULL, &p->constants)) &&
           SUCCEEDED(ID3D11Device_CreateRasterizerState(p->dev, &rd, &p->raster)) &&
           SUCCEEDED(ID3D11Device_CreateBlendState(p->dev, &bl, &p->blend_over));
}

static bool create_device(svbd_presenter *p)
{
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory2, (void **)&p->factory))) {
        svbd_log("DXGI 1.2 not available");
        return false;
    }
    IDXGIAdapter1 *adapter = NULL;
    if (FAILED(IDXGIFactory2_EnumAdapters1(p->factory, 0, &adapter))) {
        return false;
    }
    DXGI_ADAPTER_DESC1 desc;
    IDXGIAdapter1_GetDesc1(adapter, &desc);
    p->luid = desc.AdapterLuid;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION,
                                   &p->dev, NULL, &p->ctx);
    IDXGIAdapter1_Release(adapter);
    if (FAILED(hr)) {
        svbd_log("D3D11CreateDevice failed: 0x%08lx", (unsigned long)hr);
        return false;
    }
    return create_shaders(p);
}

static bool create_swapchain(svbd_presenter *p)
{
    p->width = (uint32_t)(p->rect.right - p->rect.left);
    p->height = (uint32_t)(p->rect.bottom - p->rect.top);
    DXGI_SWAP_CHAIN_DESC1 d;
    memset(&d, 0, sizeof d);
    d.Width = p->width;
    d.Height = p->height;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; /* flip model: no _SRGB buffer, sRGB views are fine */
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = IDXGIFactory2_CreateSwapChainForHwnd(p->factory, (IUnknown *)p->dev, p->hwnd, &d,
                                                      NULL, NULL, &p->swap);
    if (FAILED(hr)) {
        svbd_log("CreateSwapChainForHwnd failed: 0x%08lx", (unsigned long)hr);
        return false;
    }
    ID3D11Texture2D *back = NULL;
    hr = IDXGISwapChain1_GetBuffer(p->swap, 0, &IID_ID3D11Texture2D, (void **)&back);
    if (FAILED(hr)) {
        return false;
    }
    D3D11_RENDER_TARGET_VIEW_DESC rv;
    memset(&rv, 0, sizeof rv);
    rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    hr = ID3D11Device_CreateRenderTargetView(p->dev, (ID3D11Resource *)back, &rv, &p->rtv_unorm);
    if (SUCCEEDED(hr)) {
        rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        hr = ID3D11Device_CreateRenderTargetView(p->dev, (ID3D11Resource *)back, &rv, &p->rtv_srgb);
    }
    ID3D11Texture2D_Release(back);
    return SUCCEEDED(hr);
}

static bool create_mark(svbd_presenter *p)
{
    const uint32_t cell = p->s.mark_cell_px ? p->s.mark_cell_px : SVB_MARK_DEFAULT_CELL_PX;
    p->mark_w = SVB_MARK_COLS * cell;
    p->mark_h = SVB_MARK_ROWS * cell;
    if (p->mark_w > p->width || p->mark_h > p->height) {
        return false;
    }
    p->mark_gray = malloc((size_t)p->mark_w * p->mark_h);
    p->mark_bgra = malloc((size_t)p->mark_w * p->mark_h * 4u);
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof td);
    td.Width = p->mark_w;
    td.Height = p->mark_h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; /* same as the back buffer: plain copy */
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    return p->mark_gray && p->mark_bgra &&
           SUCCEEDED(ID3D11Device_CreateTexture2D(p->dev, &td, NULL, &p->mark_tex));
}

/* ---- API -------------------------------------------------------------------- */

svbd_presenter *svbd_presenter_create(const svbd_settings *s, svb_status *status)
{
    svbd_presenter *p = calloc(1, sizeof *p);
    if (!p) {
        *status = SVB_ERR_NOMEM;
        return NULL;
    }
    p->s = *s;
    p->layer_rotation = (svb_quat){1.0f, 0.0f, 0.0f, 0.0f};
    InitializeCriticalSection(&p->lock);
    if (!create_device(p)) {
        svbd_presenter_destroy(p);
        *status = SVB_ERR_IO;
        return NULL;
    }
    p->monitor_found = choose_monitor(&p->s, &p->rect);
    p->window_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    p->thread = CreateThread(NULL, 0, window_thread, p, 0, NULL);
    if (!p->thread || WaitForSingleObject(p->window_ready, 5000) != WAIT_OBJECT_0 || !p->hwnd ||
        !create_swapchain(p)) {
        svbd_log("could not open the HMD window");
        svbd_presenter_destroy(p);
        *status = SVB_ERR_IO;
        return NULL;
    }
    if (s->pose_mark && !create_mark(p)) {
        svbd_log("pose mark disabled: it does not fit the window");
        p->s.pose_mark = false;
    }
    svbd_log("direct mode on a %ux%u window at (%ld,%ld)", p->width, p->height, p->rect.left,
             p->rect.top);
    *status = SVB_OK;
    return p;
}

void svbd_presenter_destroy(svbd_presenter *p)
{
    if (!p) {
        return;
    }
    for (int i = 0; i < MAX_SETS; i++) {
        if (p->sets[i].used) {
            free_set(&p->sets[i]);
        }
    }
    for (int i = 0; i < MAX_SYNC; i++) {
        SAFE_RELEASE(IDXGIKeyedMutex, p->syncs[i].mutex);
    }
    SAFE_RELEASE(ID3D11Texture2D, p->mark_tex);
    free(p->mark_gray);
    free(p->mark_bgra);
    SAFE_RELEASE(ID3D11RenderTargetView, p->rtv_srgb);
    SAFE_RELEASE(ID3D11RenderTargetView, p->rtv_unorm);
    SAFE_RELEASE(IDXGISwapChain1, p->swap);
    if (p->thread) {
        if (p->hwnd) {
            PostMessageW(p->hwnd, WM_CLOSE, 0, 0);
        }
        WaitForSingleObject(p->thread, 2000);
        CloseHandle(p->thread);
    }
    if (p->window_ready) {
        CloseHandle(p->window_ready);
    }
    SAFE_RELEASE(ID3D11BlendState, p->blend_over);
    SAFE_RELEASE(ID3D11RasterizerState, p->raster);
    SAFE_RELEASE(ID3D11Buffer, p->constants);
    SAFE_RELEASE(ID3D11SamplerState, p->sampler);
    SAFE_RELEASE(ID3D11PixelShader, p->ps);
    SAFE_RELEASE(ID3D11VertexShader, p->vs);
    SAFE_RELEASE(ID3D11DeviceContext, p->ctx);
    SAFE_RELEASE(ID3D11Device, p->dev);
    SAFE_RELEASE(IDXGIFactory2, p->factory);
    DeleteCriticalSection(&p->lock);
    free(p);
}

uint64_t svbd_presenter_adapter_luid(const svbd_presenter *p)
{
    return ((uint64_t)(uint32_t)p->luid.HighPart << 32) | p->luid.LowPart;
}

static bool create_set_texture(svbd_presenter *p, swap_set *set, int k, uint32_t width,
                               uint32_t height)
{
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof td);
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = set->format;
    td.SampleDesc.Count = set->samples;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
    if (FAILED(ID3D11Device_CreateTexture2D(p->dev, &td, NULL, &set->tex[k]))) {
        return false;
    }
    IDXGIResource *res = NULL;
    if (FAILED(ID3D11Texture2D_QueryInterface(set->tex[k], &IID_IDXGIResource, (void **)&res))) {
        return false;
    }
    const HRESULT hr = IDXGIResource_GetSharedHandle(res, &set->handle[k]);
    IDXGIResource_Release(res);
    if (FAILED(hr)) {
        return false;
    }
    ID3D11Texture2D *sampled = set->tex[k];
    if (set->samples > 1) {
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(p->dev, &td, NULL, &set->resolved[k]))) {
            return false;
        }
        sampled = set->resolved[k];
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    memset(&sv, 0, sizeof sv);
    sv.Format = set->view_format;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1;
    return SUCCEEDED(ID3D11Device_CreateShaderResourceView(p->dev, (ID3D11Resource *)sampled, &sv,
                                                           &set->srv[k]));
}

svb_status svbd_presenter_create_swap_set(svbd_presenter *p, uint32_t pid, uint32_t width,
                                          uint32_t height, uint32_t format, uint32_t samples,
                                          uint64_t handles_out[3], uint32_t *flags_out)
{
    handles_out[0] = handles_out[1] = handles_out[2] = 0;
    *flags_out = 0;
    EnterCriticalSection(&p->lock);
    swap_set *set = NULL;
    for (int i = 0; i < MAX_SETS && !set; i++) {
        if (!p->sets[i].used) {
            set = &p->sets[i];
        }
    }
    svb_status st = SVB_ERR_NOSPACE;
    if (set) {
        memset(set, 0, sizeof *set);
        set->used = true;
        set->pid = pid;
        set->samples = samples ? samples : 1u;
        set->format = (DXGI_FORMAT)format;
        set->view_format = view_format(set->format, &set->srgb);
        st = SVB_OK;
        for (int k = 0; k < 3 && st == SVB_OK; k++) {
            if (!create_set_texture(p, set, k, width, height)) {
                st = SVB_ERR_IO;
            }
        }
        if (st == SVB_OK) {
            for (int k = 0; k < 3; k++) {
                handles_out[k] = handle_to_u64(set->handle[k]);
            }
            svbd_log("swap set %d for pid %u: %ux%u format %u%s x%u", (int)(set - p->sets), pid,
                     width, height, format, set->srgb ? " (sRGB)" : "", set->samples);
        } else {
            svbd_log("swap set %ux%u format %u x%u failed", width, height, format, samples);
            free_set(set);
        }
    }
    LeaveCriticalSection(&p->lock);
    return st;
}

void svbd_presenter_destroy_swap_set(svbd_presenter *p, uint64_t any_handle)
{
    EnterCriticalSection(&p->lock);
    swap_set *set = find_set(p, any_handle, NULL);
    if (set) {
        free_set(set);
    }
    LeaveCriticalSection(&p->lock);
}

void svbd_presenter_destroy_all(svbd_presenter *p, uint32_t pid)
{
    EnterCriticalSection(&p->lock);
    for (int i = 0; i < MAX_SETS; i++) {
        if (p->sets[i].used && p->sets[i].pid == pid) {
            free_set(&p->sets[i]);
        }
    }
    LeaveCriticalSection(&p->lock);
}

void svbd_presenter_next_index(svbd_presenter *p, const uint64_t handles[2], uint32_t indices[2])
{
    EnterCriticalSection(&p->lock);
    swap_set *sets[2] = {find_set(p, handles[0], NULL), find_set(p, handles[1], NULL)};
    for (int eye = 0; eye < 2; eye++) {
        swap_set *set = sets[eye];
        if (!set) {
            continue;
        }
        /* Both eyes can share one set (one texture, two halves): advance it
         * once per frame, or the eyes would get different textures, one of
         * them a frame behind. */
        if (eye == 0 || set != sets[0]) {
            set->index = (set->index + 1u) % 3u;
        }
        indices[eye] = set->index;
    }
    LeaveCriticalSection(&p->lock);
}

void svbd_presenter_submit_layer(svbd_presenter *p, const uint64_t textures[2],
                                 const svbd_texture_bounds bounds[2], const svb_quat rendered[2])
{
    EnterCriticalSection(&p->lock);
    if (p->layer_count < MAX_LAYERS) {
        layer *l = &p->layers[p->layer_count];
        for (int eye = 0; eye < 2; eye++) {
            l->tex[eye] = textures[eye];
            l->bounds[eye] = bounds[eye];
            l->rotation[eye] = rendered[eye];
        }
        if (p->layer_count == 0) {
            p->layer_rotation = rendered[0];
        }
        p->layer_count++;
    } else {
        p->layers_dropped++;
    }
    LeaveCriticalSection(&p->lock);
}

static float deg_between(svb_quat a, svb_quat b)
{
    return svb_quat_angle_between(a, b) * 57.29578f;
}

/* Logs the layout of the first frames after it changes, and keeps the
 * largest pose differences for the periodic summary. */
static void diagnose_layers(svbd_presenter *p)
{
    if (p->layer_count != p->last_layer_count) {
        p->last_layer_count = p->layer_count;
        p->diag_left = DIAG_FRAMES;
    }
    if (p->layer_count > p->max_layers) {
        p->max_layers = p->layer_count;
    }
    for (uint32_t i = 0; i < p->layer_count; i++) {
        const layer *l = &p->layers[i];
        const float eyes = deg_between(l->rotation[0], l->rotation[1]);
        const float to_first = deg_between(l->rotation[0], p->layers[0].rotation[0]);
        if (eyes > p->max_eye_pose_deg) {
            p->max_eye_pose_deg = eyes;
        }
        if (to_first > p->max_layer_pose_deg) {
            p->max_layer_pose_deg = to_first;
        }
        if (p->diag_left == 0) {
            continue;
        }
        uint32_t k[2] = {0, 0};
        const swap_set *set[2] = {find_set(p, l->tex[0], &k[0]), find_set(p, l->tex[1], &k[1])};
        svbd_log("frame %llu layer %u/%u: L set %d tex %u uv %.2f,%.2f-%.2f,%.2f | R set %d tex %u "
                 "uv %.2f,%.2f-%.2f,%.2f | eyes %.2f deg apart, %.2f deg from layer 0",
                 (unsigned long long)p->frames, i + 1u, p->layer_count,
                 set[0] ? (int)(set[0] - p->sets) : -1, k[0], (double)l->bounds[0].u_min,
                 (double)l->bounds[0].v_min, (double)l->bounds[0].u_max, (double)l->bounds[0].v_max,
                 set[1] ? (int)(set[1] - p->sets) : -1, k[1], (double)l->bounds[1].u_min,
                 (double)l->bounds[1].v_min, (double)l->bounds[1].u_max, (double)l->bounds[1].v_max,
                 (double)eyes, (double)to_first);
    }
    if (p->diag_left > 0) {
        p->diag_left--;
    }
}

void svbd_presenter_stats(svbd_presenter *p, char *buf, size_t cap)
{
    EnterCriticalSection(&p->lock);
    (void)snprintf(buf, cap,
                   "frames %llu, layers max %u (dropped %u), no texture %llu, sync timeouts %llu, "
                   "max eye pose diff %.2f deg, max layer pose diff %.2f deg",
                   (unsigned long long)p->frames, p->max_layers, p->layers_dropped,
                   (unsigned long long)p->frames_no_texture,
                   (unsigned long long)p->frames_sync_timeout, (double)p->max_eye_pose_deg,
                   (double)p->max_layer_pose_deg);
    LeaveCriticalSection(&p->lock);
}

void svbd_presenter_window_size(const svbd_presenter *p, uint32_t *width, uint32_t *height)
{
    *width = p->width;
    *height = p->height;
}

svb_quat svbd_presenter_frame_rotation(const svbd_presenter *p)
{
    return p->layer_rotation;
}

static IDXGIKeyedMutex *sync_mutex(svbd_presenter *p, uint64_t handle)
{
    for (int i = 0; i < MAX_SYNC; i++) {
        if (p->syncs[i].mutex && handle_to_u64(p->syncs[i].handle) == handle) {
            return p->syncs[i].mutex;
        }
    }
    ID3D11Texture2D *tex = NULL;
    if (FAILED(ID3D11Device_OpenSharedResource(p->dev, u64_to_handle(handle), &IID_ID3D11Texture2D,
                                               (void **)&tex))) {
        return NULL;
    }
    IDXGIKeyedMutex *m = NULL;
    (void)ID3D11Texture2D_QueryInterface(tex, &IID_IDXGIKeyedMutex, (void **)&m);
    ID3D11Texture2D_Release(tex);
    if (!m) {
        return NULL;
    }
    /* Simple replacement: the compositor uses one or two sync textures. */
    sync_entry *slot = &p->syncs[0];
    for (int i = 0; i < MAX_SYNC; i++) {
        if (!p->syncs[i].mutex) {
            slot = &p->syncs[i];
            break;
        }
    }
    SAFE_RELEASE(IDXGIKeyedMutex, slot->mutex);
    slot->handle = u64_to_handle(handle);
    slot->mutex = m;
    return m;
}

/* Rows of the window above the eye images: the strip scaled to the window. */
static float image_top_px(const svbd_presenter *p)
{
    const uint32_t top = svbd_image_top(&p->s);
    if (top == 0 || p->s.eye_height == 0) {
        return 0.0f;
    }
    return (float)top * (float)p->height / (float)p->s.eye_height;
}

static bool draw_eye(svbd_presenter *p, const layer *l, int eye, bool opaque)
{
    uint32_t k = 0;
    swap_set *set = find_set(p, l->tex[eye], &k);
    if (!set) {
        return false;
    }
    if (set->samples > 1) {
        ID3D11DeviceContext_ResolveSubresource(p->ctx, (ID3D11Resource *)set->resolved[k], 0,
                                               (ID3D11Resource *)set->tex[k], 0, set->view_format);
    }
    const svbd_texture_bounds *b = &l->bounds[eye];
    const blit_constants c = {{b->u_min, b->v_min, b->u_max, b->v_max},
                              {opaque ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f}};
    ID3D11DeviceContext_UpdateSubresource(p->ctx, (ID3D11Resource *)p->constants, 0, NULL, &c, 0,
                                          0);
    /* The window may not have the stream's exact size (fallback window):
     * scale the side-by-side layout to it. */
    const float top = image_top_px(p);
    D3D11_VIEWPORT vp;
    vp.Width = (float)p->width * 0.5f;
    vp.Height = (float)p->height - top;
    vp.TopLeftX = eye == 0 ? 0.0f : vp.Width;
    vp.TopLeftY = top;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11RenderTargetView *rtv = set->srgb ? p->rtv_srgb : p->rtv_unorm;
    ID3D11DeviceContext_OMSetRenderTargets(p->ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(p->ctx, 1, &vp);
    ID3D11DeviceContext_PSSetShaderResources(p->ctx, 0, 1, &set->srv[k]);
    ID3D11DeviceContext_Draw(p->ctx, 3, 0);
    ID3D11ShaderResourceView *none = NULL;
    ID3D11DeviceContext_PSSetShaderResources(p->ctx, 0, 1, &none);
    return true;
}

static void draw_mark(svbd_presenter *p, uint64_t pose_id)
{
    const int cell = (int)(p->mark_w / SVB_MARK_COLS);
    /* Inverted on odd frames: the mark's macroblocks change every frame, so
     * the encoder can never skip them and leave a stale pose ID. */
    const bool invert = p->s.mark_alternate && (p->frames & 1u) != 0;
    if (svb_mark_render_gray((uint32_t)pose_id, p->mark_gray, p->mark_w, cell, invert ? 255u : 0u,
                             invert ? 0u : 255u) != SVB_OK) {
        return;
    }
    const size_t n = (size_t)p->mark_w * p->mark_h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t v = p->mark_gray[i];
        p->mark_bgra[i * 4u + 0u] = v;
        p->mark_bgra[i * 4u + 1u] = v;
        p->mark_bgra[i * 4u + 2u] = v;
        p->mark_bgra[i * 4u + 3u] = 255u;
    }
    ID3D11DeviceContext_UpdateSubresource(p->ctx, (ID3D11Resource *)p->mark_tex, 0, NULL,
                                          p->mark_bgra, p->mark_w * 4u, 0);
    ID3D11Resource *back = NULL;
    ID3D11RenderTargetView_GetResource(p->rtv_unorm, &back);
    ID3D11DeviceContext_CopySubresourceRegion(p->ctx, back, 0, 0, 0, 0,
                                              (ID3D11Resource *)p->mark_tex, 0, NULL);
    ID3D11Resource_Release(back);
}

void svbd_presenter_present(svbd_presenter *p, uint64_t sync_texture, uint64_t pose_id)
{
    EnterCriticalSection(&p->lock);
    if (p->layer_count == 0) {
        LeaveCriticalSection(&p->lock);
        return;
    }
    p->frames++;
    diagnose_layers(p);
    IDXGIKeyedMutex *m = sync_mutex(p, sync_texture);
    const HRESULT sync = m ? IDXGIKeyedMutex_AcquireSync(m, 0, SYNC_TIMEOUT_MS) : E_FAIL;
    if (sync != S_OK) {
        p->frames_sync_timeout++;
    }
    if (sync == S_OK) {
        const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        ID3D11DeviceContext_ClearRenderTargetView(p->ctx, p->rtv_unorm, black);
        ID3D11DeviceContext_IASetPrimitiveTopology(p->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_IASetInputLayout(p->ctx, NULL);
        ID3D11DeviceContext_VSSetShader(p->ctx, p->vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(p->ctx, p->ps, NULL, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(p->ctx, 0, 1, &p->constants);
        ID3D11DeviceContext_PSSetConstantBuffers(p->ctx, 0, 1, &p->constants);
        ID3D11DeviceContext_PSSetSamplers(p->ctx, 0, 1, &p->sampler);
        ID3D11DeviceContext_RSSetState(p->ctx, p->raster);
        bool drawn = true;
        for (uint32_t i = 0; i < p->layer_count; i++) {
            const bool opaque = i == 0;
            ID3D11DeviceContext_OMSetBlendState(p->ctx, opaque ? NULL : p->blend_over, NULL,
                                                0xFFFFFFFFu);
            drawn = draw_eye(p, &p->layers[i], 0, opaque) && drawn;
            drawn = draw_eye(p, &p->layers[i], 1, opaque) && drawn;
        }
        if (!drawn) {
            p->frames_no_texture++;
        }
        ID3D11DeviceContext_OMSetBlendState(p->ctx, NULL, NULL, 0xFFFFFFFFu);
        ID3D11DeviceContext_OMSetRenderTargets(p->ctx, 0, NULL, NULL);
        if (p->s.pose_mark) {
            draw_mark(p, pose_id);
        }
        ID3D11DeviceContext_Flush(p->ctx);
        IDXGIKeyedMutex_ReleaseSync(m, 0);
        p->frame_ready = true;
    }
    p->layer_count = 0;
    LeaveCriticalSection(&p->lock);
}

bool svbd_presenter_post_present(svbd_presenter *p)
{
    /* Waits for the monitor's vsync. The immediate context is not thread
     * safe, so this stays under the lock; the other calls are short. */
    EnterCriticalSection(&p->lock);
    const bool ready = p->frame_ready && p->swap;
    p->frame_ready = false;
    const HRESULT hr = ready ? IDXGISwapChain1_Present(p->swap, 1, 0) : E_FAIL;
    LeaveCriticalSection(&p->lock);
    return ready && SUCCEEDED(hr);
}
