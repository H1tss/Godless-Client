// External frame smoothing and directional motion blur over the Roblox window.
// Reads only the desktop image (DXGI Desktop Duplication) and draws in its own click-through window.
// Nothing is injected, and no handle to Roblox can read or write its memory.
// Needs Windows 10 2004 or newer. Uses no C++ standard library; every DLL entry point is loaded at run time.
// This will NOT show in screen recording.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <d3dcompiler.h>
#include <math.h>
#ifndef WS_EX_NOREDIRECTIONBITMAP  // older MinGW defaults hide it
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000L
#endif

namespace fg {

typedef void (*Status)(const wchar_t*);

volatile LONG wanted = 0;    // 1 while the worker should keep going
volatile LONG strength = 50; // blur strength, 0..100
volatile LONG useNvidia = 1;
volatile LONG boost = 0;
volatile LONG realBlur = 0, angle = 180;  // shutter-style blur; replaces the stylised one
volatile LONG everywhere = 0;  // 1: whole desktop, 0: only the Roblox window
volatile LONG multiplier = 2, trails = 0;
volatile LONG scale = 100;  // render size in percent; below 100 shrinks the game window and upscales
HANDLE worker = nullptr;
Status report = nullptr;

template <class T> struct Ref {  // releases whatever it holds
    T* p = nullptr;
    Ref() = default;
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    ~Ref() { reset(); }
    void reset() { if (p) p->Release(); p = nullptr; }
    T** out() { reset(); return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// ---- shaders ----
// The body sticks to what HLSL and GLSL share, so tools/shader_test.py can run this exact text.
const char SHADER_HEAD[] = R"(
Texture2D A : register(t0); Texture2D B : register(t1); Texture2D C : register(t2); Texture2D D : register(t3);
SamplerState smp : register(s0);
cbuffer K : register(b0) { float2 px; float2 spx; float tm; float amount; float trail; float shutter; float boost; float3 spare; };
#define TEX(s, c) s.SampleLevel(smp, c, 0)
#define LOOP [loop]
)";

const char SHADER_BODY[] = R"HLSL(
#define MAXPX 127.0
float luma(float4 c) { return dot(c.rgb, float3(0.299, 0.587, 0.114)); }

// 1/8 size: 16 bilinear taps cover all 64 source pixels exactly once.
float4 downPass(float2 uv) {
    float2 cell = floor(uv / spx) * 8.0;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            sum += TEX(A, (cell + float2(float(x) * 2.0 + 1.0, float(y) * 2.0 + 1.0)) * px);
    return sum / 16.0;
}

// Full size: keep the colour and mark in alpha whether this pixel changed. HUD pixels stay 0.
float4 tagPass(float2 uv) {
    float3 now = TEX(A, uv).rgb;
    float3 d = abs(now - TEX(B, uv).rgb);
    return float4(now, max(d.r, max(d.g, d.b)) > 2.5 / 255.0 ? 1.0 : 0.0);
}

// 1/16 size from the 1/8 image: one bilinear tap averages 2x2.
float4 halfPass(float2 uv) {
    float2 big = floor(1.0 / spx + 0.5);
    float2 n = floor((big + 1.0) * 0.5);
    return TEX(A, (floor(uv * n) * 2.0 + 1.0) * spx);
}

// Sum of differences over a 3x3 block. A = now, B = before, t = texel size of the level being matched.
float blockCost(float2 uv, float2 off, float2 t, float now[9]) {
    float e = 0.0;
    int k = 0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            e += abs(now[k] - luma(TEX(B, uv + (float2(float(x), float(y)) - off) * t)));
            k++;
        }
    return e / 9.0 + 0.0004 * length(off);  // the small penalty keeps flat areas at zero
}

// Level 1: every offset on the 1/16 images, up to 112 x 80 full-size pixels.
float4 coarsePass(float2 uv) {
    float2 big = floor(1.0 / spx + 0.5);
    float2 t = 1.0 / floor((big + 1.0) * 0.5);
    float now[9];
    int k = 0;
    float moved = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            float2 q = uv + float2(float(x), float(y)) * t;
            now[k] = luma(TEX(A, q));
            moved = max(moved, abs(now[k] - luma(TEX(B, q))));
            k++;
        }
    if (moved < 1.0 / 255.0) return float4(0.0, 0.0, 0.0, 0.0);  // nothing changed here: 18 reads
    float2 best = float2(0.0, 0.0);
    float cost = blockCost(uv, best, t, now);
    LOOP for (int y = -5; y <= 5; y++)
        LOOP for (int x = -7; x <= 7; x++) {
            float2 o = float2(float(x), float(y));
            float e = blockCost(uv, o, t, now);
            if (e < cost) { cost = e; best = o; }
        }
    return float4(clamp(best * (16.0 / MAXPX), -1.0, 1.0), 0.0, 0.0);
}

// Level 2: refine on the 1/8 images. C = level 1 vectors, D = last frame's vectors.
// Result: how far the content moved, in full-size pixels / MAXPX.
float4 motionPass(float2 uv) {
    float4 none = float4(0.0, 0.0, 0.0, 0.0);
    float now[9];
    int k = 0;
    float hi = 0.0, lo = 1.0, moved = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            float2 q = uv + float2(float(x), float(y)) * spx;
            now[k] = luma(TEX(A, q));
            hi = max(hi, now[k]);
            lo = min(lo, now[k]);
            moved = max(moved, abs(now[k] - luma(TEX(B, q))));
            k++;
        }
    if (moved < 1.0 / 255.0 || hi - lo < 3.0 / 255.0) return none;
    float still = blockCost(uv, float2(0.0, 0.0), spx, now);

    float2 big = floor(1.0 / spx + 0.5);
    float2 n16 = floor((big + 1.0) * 0.5);
    float2 cuv = uv / spx * 0.5 / n16;
    float2 best = float2(0.0, 0.0);
    float cost = still;
    for (int c = 0; c < 6; c++) {  // level 1 here and at its 4 neighbours, then last frame's vector
        float2 step_ = float2(c == 1 ? 1.0 : c == 2 ? -1.0 : 0.0, c == 3 ? 1.0 : c == 4 ? -1.0 : 0.0) / n16;
        float2 o = (c == 5 ? TEX(D, uv).rg : TEX(C, cuv + step_).rg) * (MAXPX / 8.0);
        float e = blockCost(uv, o, spx, now);
        if (e < cost) { cost = e; best = o; }
    }
    float reach = 1.0;
    for (int pass_ = 0; pass_ < 3; pass_++) {
        float2 middle = best;
        for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++) {
                if (x == 0 && y == 0) continue;
                float2 o = middle + float2(float(x), float(y)) * reach;
                float e = blockCost(uv, o, spx, now);
                if (e < cost) { cost = e; best = o; }
            }
        reach *= 0.5;
    }
    if (cost > 0.08 || cost > still * 0.85) return none;  // unreliable: better no motion than wrong motion
    return float4(clamp(best * (8.0 / MAXPX), -1.0, 1.0), 0.0, 0.0);
}

#define SORT2(a, b) { float2 t_ = min(a, b); b = max(a, b); a = t_; }
// 3x3 median removes stray vectors.
float4 medianPass(float2 uv) {
    float2 a = TEX(A, uv + float2(-spx.x, -spx.y)).rg, b = TEX(A, uv + float2(0.0, -spx.y)).rg, c = TEX(A, uv + float2(spx.x, -spx.y)).rg;
    float2 d = TEX(A, uv + float2(-spx.x, 0.0)).rg, e = TEX(A, uv).rg, f = TEX(A, uv + float2(spx.x, 0.0)).rg;
    float2 g = TEX(A, uv + float2(-spx.x, spx.y)).rg, h = TEX(A, uv + float2(0.0, spx.y)).rg, i = TEX(A, uv + float2(spx.x, spx.y)).rg;
    SORT2(b, c) SORT2(e, f) SORT2(h, i) SORT2(a, b) SORT2(d, e) SORT2(g, h) SORT2(b, c) SORT2(e, f) SORT2(h, i)
    SORT2(a, d) SORT2(f, i) SORT2(e, h) SORT2(d, g) SORT2(b, e) SORT2(c, f) SORT2(e, h) SORT2(e, c) SORT2(g, e) SORT2(e, c)
    return float4(e, 0.0, 0.0);
}

// A = tagged now, B = tagged before, C = vectors, D = last output. tm < 1 is a generated frame.
float4 composePass(float2 uv) {
    float4 here = TEX(A, uv);
    if (here.a < 0.5) return float4(here.rgb, 1.0);  // HUD and still pixels
    float2 cs = 0.125 * spx / px;
    float2 vp = TEX(C, uv * cs).rg * MAXPX;
    float speed = length(vp);
    float2 v = vp * px;
    float3 col = here.rgb;
    // one source per generated frame: cross-fading two of them is what made double images
    if (tm < 1.0 && speed >= 1.0) col = tm < 0.5 ? TEX(B, uv - v * tm).rgb : TEX(A, uv + v * (1.0 - tm)).rgb;
    // camera motion, so flat areas smear along with everything else
    float2 cam = float2(0.0, 0.0);
    float n = 0.0;
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++) {
            float2 s = TEX(C, (float2(float(x), float(y)) * 0.3 + 0.2) * cs).rg * MAXPX;
            if (length(s) > 1.0) { cam += s; n += 1.0; }
        }
    cam = n >= 3.0 ? cam / n : float2(0.0, 0.0);
    float2 m = speed >= 1.0 ? vp : cam;
    float len = length(m);
    if (len < 1.5) return float4(col, 1.0);
    if (amount > 0.01 || shutter > 0.0) {
        float2 smear = m / len * min(len * (shutter > 0.0 ? shutter : amount * 2.5), 220.0) * px;
        float jitter = frac(52.9829189 * frac(dot(floor(uv / px), float2(0.06711056, 0.00583715)))) - 0.5;
        float4 sum = float4(0.0, 0.0, 0.0, 0.0);
        float total = 0.0;
        int taps = int(clamp(length(smear / px) / 5.0, 8.0, 40.0));  // long smears get more, short ones stay cheap
        LOOP for (int k = 0; k < taps; k++) {
            float at = (float(k) + 0.5 + jitter) / float(taps) - 0.5;
            float4 s = TEX(A, uv + smear * at + v * (1.0 - tm));
            float w = max(s.a, 0.02) * (shutter > 0.0 ? 1.0 : 1.0 - abs(at));  // a real shutter exposes evenly
            sum += float4(s.rgb, 1.0) * w;
            total += w;
        }
        col += (sum.rgb / total - col) * clamp((len - 1.5) / 4.0, 0.0, 1.0);
    }
    col += (TEX(D, uv).rgb - col) * trail;
    return float4(col, 1.0);
}

// Graphics boost: sharpening on still areas, then a little more colour and contrast.
float4 gradePass(float2 uv) {
    float3 c = composePass(uv).rgb;
    if (boost > 0.0) {
        float2 v = TEX(C, uv * 0.125 * spx / px).rg * MAXPX;
        if (length(v) < 1.5) {
            float3 around = (TEX(A, uv - float2(px.x, 0.0)).rgb + TEX(A, uv + float2(px.x, 0.0)).rgb + TEX(A, uv - float2(0.0, px.y)).rgb + TEX(A, uv + float2(0.0, px.y)).rgb) * 0.25;
            c += (TEX(A, uv).rgb - around) * boost * 0.8;
        }
        float l = dot(c, float3(0.299, 0.587, 0.114));
        float3 grey = float3(l, l, l);
        c = clamp((grey + (c - grey) * (1.0 + 0.35 * boost) - 0.5) * (1.0 + 0.12 * boost) + 0.5, 0.0, 1.0);
    }
    return float4(c, 1.0);
}

// Upscaler: Catmull-Rom in 9 taps, then sharpening clamped to the neighbours so edges don't ring.
float4 upPass(float2 uv) {
    float2 pos = uv / px - 0.5;
    float2 f = frac(pos);
    float2 base = (floor(pos) + 0.5) * px;
    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w12 = w1 + w2;
    float2 a = base - px, b = base + px * (w2 / w12), c = base + 2.0 * px;
    float3 col = (TEX(A, a).rgb * w0.x + TEX(A, float2(b.x, a.y)).rgb * w12.x + TEX(A, float2(c.x, a.y)).rgb * w3.x) * w0.y
               + (TEX(A, float2(a.x, b.y)).rgb * w0.x + TEX(A, b).rgb * w12.x + TEX(A, float2(c.x, b.y)).rgb * w3.x) * w12.y
               + (TEX(A, float2(a.x, c.y)).rgb * w0.x + TEX(A, float2(b.x, c.y)).rgb * w12.x + TEX(A, c).rgb * w3.x) * w3.y;
    float3 m = TEX(A, uv).rgb;
    float3 n = TEX(A, uv - float2(0.0, px.y)).rgb, s = TEX(A, uv + float2(0.0, px.y)).rgb;
    float3 l = TEX(A, uv - float2(px.x, 0.0)).rgb, r = TEX(A, uv + float2(px.x, 0.0)).rgb;
    float3 lo = min(m, min(min(n, s), min(l, r))), hi = max(m, max(max(n, s), max(l, r)));
    col += (m * 4.0 - n - s - l - r) * 0.2;
    return float4(clamp(col, lo, hi), 1.0);
}
)HLSL";

const char SHADER_TAIL[] = R"(
struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; };
V vs(uint id : SV_VertexID) {
    V o; o.uv = float2((id << 1) & 2, id & 2);
    o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1); return o;
}
float4 down(V i) : SV_Target { return downPass(i.uv); }
float4 tag(V i) : SV_Target { return tagPass(i.uv); }
float4 half_(V i) : SV_Target { return halfPass(i.uv); }
float4 coarse(V i) : SV_Target { return coarsePass(i.uv); }
float4 motion(V i) : SV_Target { return motionPass(i.uv); }
float4 median(V i) : SV_Target { return medianPass(i.uv); }
float4 compose(V i) : SV_Target { return gradePass(i.uv); }
float4 up(V i) : SV_Target { return upPass(i.uv); }
float4 changed(V i) : SV_Target {  // only used with an occlusion query
    float3 d = abs(TEX(A, i.uv).rgb - TEX(B, i.uv).rgb);
    if (max(d.r, max(d.g, d.b)) < 0.5 / 255.0) discard;
    return float4(0, 0, 0, 0);
}
)";

enum { DOWN, TAG, HALF, COARSE, MOTION, MEDIAN, COMPOSE, UP, CHANGED, SHADERS };

struct Surface {
    Ref<ID3D11Texture2D> tex;
    Ref<ID3D11ShaderResourceView> in;
    Ref<ID3D11RenderTargetView> out;
    int w = 0, h = 0;
    void reset() { out.reset(); in.reset(); tex.reset(); w = h = 0; }
};

struct Gpu {
    HMONITOR monitor = nullptr;
    RECT desk{};
    int refresh = 60;
    wchar_t name[128]{};
    Ref<ID3D11Device> dev;
    Ref<ID3D11DeviceContext> ctx;
    Ref<IDXGIOutput1> output;
    Ref<IDXGIOutputDuplication> dup;
    Ref<IDXGISwapChain1> swap;
    Ref<ID3D11RenderTargetView> back;
    Ref<IDCompositionDevice> comp;
    Ref<IDCompositionTarget> target;
    Ref<IDCompositionVisual> visual;
    Ref<ID3D11VertexShader> vs;
    Ref<ID3D11PixelShader> ps[SHADERS];
    Ref<ID3D11SamplerState> sampler;
    Ref<ID3D11Buffer> constants;
    Ref<ID3D11Query> query;
    Surface raw[2], tagged[2], small[2], tiny[2], vel[2], velRaw, coarse, hist, frame, shot;
    int ow = 0, oh = 0;  // output size
    HCURSOR cursor = nullptr;  // drawn into the frame while upscaling
    int cx = 0, cy = 0, drawnX = 0, drawnY = 0;
    Ref<ID3D11Texture2D> backTex;
    float trail = 0;
    int w = 0, h = 0;
    Ref<ID3D11Device> cap;  // only used when bridging between two GPUs
    Ref<ID3D11DeviceContext> capCtx;
    Ref<ID3D11Texture2D> stage;
    bool bridge = false;
    LONG nvWanted = 1;

    void freeSurfaces() {
        stage.reset();
        for (int i = 0; i < 2; i++) { raw[i].reset(); tagged[i].reset(); small[i].reset(); tiny[i].reset(); vel[i].reset(); }
        velRaw.reset();
        coarse.reset();
        hist.reset();
        frame.reset();
        shot.reset();
        back.reset();
        backTex.reset();
        w = h = 0;
    }
    void destroy() {
        if (ctx) ctx->ClearState();
        dup.reset();
        freeSurfaces();
        if (comp && target) { target->SetRoot(nullptr); comp->Commit(); }
        visual.reset(); target.reset(); comp.reset();
        swap.reset();
        for (int i = 0; i < SHADERS; i++) ps[i].reset();
        vs.reset(); sampler.reset(); constants.reset(); query.reset();
        output.reset();
        if (ctx) ctx->Flush();
        ctx.reset(); dev.reset();
        capCtx.reset(); cap.reset();
        bridge = false;
        monitor = nullptr;
    }
};

struct Constants { float px[2], spx[2], tm, amount, trail, shutter, boost, spare[3]; };

typedef HRESULT(WINAPI* MakeFactory)(REFIID, void**);
typedef HRESULT(WINAPI* MakeComposition)(IDXGIDevice*, REFIID, void**);
struct Api {
    PFN_D3D11_CREATE_DEVICE device;
    pD3DCompile compile;
    MakeFactory factory;
    MakeComposition composition;
    bool load() {  // system DLLs stay loaded for the life of the process
        HMODULE d3d = LoadLibraryW(L"d3d11.dll"), dx = LoadLibraryW(L"dxgi.dll"), dc = LoadLibraryW(L"dcomp.dll"), hl = LoadLibraryW(L"d3dcompiler_47.dll");
        if (!d3d || !dx || !dc || !hl) return false;
        device = (PFN_D3D11_CREATE_DEVICE)(void*)GetProcAddress(d3d, "D3D11CreateDevice");
        factory = (MakeFactory)(void*)GetProcAddress(dx, "CreateDXGIFactory1");
        composition = (MakeComposition)(void*)GetProcAddress(dc, "DCompositionCreateDevice");
        compile = (pD3DCompile)(void*)GetProcAddress(hl, "D3DCompile");
        return device && factory && composition && compile;
    }
};

bool compileShader(const Api& api, const char* source, SIZE_T size, const char* entry, const char* profile, ID3DBlob** code) {
    Ref<ID3DBlob> errors;
    HRESULT hr = api.compile(source, size, "overlay", nullptr, nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code, errors.out());
    if (FAILED(hr) && errors) OutputDebugStringA((const char*)errors->GetBufferPointer());
    return SUCCEEDED(hr);
}

bool buildShaders(const Api& api, Gpu& g) {
    static char source[32768];
    SIZE_T n = 0;
    const char* parts[] = {SHADER_HEAD, SHADER_BODY, SHADER_TAIL};
    for (const char* part : parts)
        for (const char* c = part; *c && n + 1 < sizeof source; c++) source[n++] = *c;
    source[n] = 0;
    Ref<ID3DBlob> code;
    if (!compileShader(api, source, n, "vs", "vs_4_0", code.out())) return false;
    if (FAILED(g.dev->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, g.vs.out()))) return false;
    const char* entries[SHADERS] = {"down", "tag", "half_", "coarse", "motion", "median", "compose", "up", "changed"};
    for (int i = 0; i < SHADERS; i++) {
        if (!compileShader(api, source, n, entries[i], "ps_4_0", code.out())) return false;
        if (FAILED(g.dev->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, g.ps[i].out()))) return false;
    }
    return true;
}

// Builds everything on the graphics adapter that drives this monitor (on hybrid laptops that is often the Intel chip).
const wchar_t* build(const Api& api, Gpu& g, HMONITOR monitor, HWND window) {
    g.destroy();
    Ref<IDXGIFactory1> factory;
    if (FAILED(api.factory(__uuidof(IDXGIFactory1), (void**)factory.out()))) return L"DXGI is unavailable";
    Ref<IDXGIAdapter1> adapter;
    Ref<IDXGIOutput> found;
    for (UINT a = 0; !found && factory->EnumAdapters1(a, adapter.out()) == S_OK; a++) {
        Ref<IDXGIOutput> o;
        for (UINT i = 0; adapter->EnumOutputs(i, o.out()) == S_OK; i++) {
            DXGI_OUTPUT_DESC d;
            if (SUCCEEDED(o->GetDesc(&d)) && d.Monitor == monitor) {
                if (d.Rotation > DXGI_MODE_ROTATION_IDENTITY) return L"Rotated screens are not supported";
                g.desk = d.DesktopCoordinates;
                DEVMODEW mode{};
                mode.dmSize = sizeof mode;
                g.refresh = EnumDisplaySettingsW(d.DeviceName, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1 ? (int)mode.dmDisplayFrequency : 60;
                found.p = o.p;
                o.p = nullptr;
                break;
            }
        }
        if (found) break;  // keep this adapter
    }
    if (!found || !adapter) return L"No graphics adapter owns this screen";
    DXGI_ADAPTER_DESC1 ad{};
    if (SUCCEEDED(adapter->GetDesc1(&ad))) lstrcpynW(g.name, ad.Description, 128);

    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    // Hybrid laptops: capture must stay on the screen's adapter, but the heavy passes can run on NVIDIA.
    Ref<IDXGIAdapter1> nv;
    DXGI_ADAPTER_DESC1 nd{};
    g.nvWanted = useNvidia;
    if (g.nvWanted && ad.VendorId != 0x10DE)
        for (UINT a = 0; factory->EnumAdapters1(a, nv.out()) == S_OK; a++) {
            if (SUCCEEDED(nv->GetDesc1(&nd)) && nd.VendorId == 0x10DE) break;
            nv.reset();
        }
    IDXGIAdapter1* work = adapter.p;
    if (nv && SUCCEEDED(api.device(nv.p, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3, D3D11_SDK_VERSION, g.dev.out(), nullptr, g.ctx.out()))) {
        if (FAILED(api.device(adapter.p, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3, D3D11_SDK_VERSION, g.cap.out(), nullptr, g.capCtx.out())))
            return L"Couldn't create the capture device";
        g.bridge = true;
        work = nv.p;
        lstrcpynW(g.name, nd.Description, 128);
    } else if (FAILED(api.device(adapter.p, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3, D3D11_SDK_VERSION, g.dev.out(), nullptr, g.ctx.out())))
        return L"Couldn't create a Direct3D device";
    if (FAILED(found->QueryInterface(__uuidof(IDXGIOutput1), (void**)g.output.out()))) return L"Screen capture is not supported here";

    Ref<IDXGIDevice1> dxgi;
    if (FAILED(g.dev->QueryInterface(__uuidof(IDXGIDevice1), (void**)dxgi.out()))) return L"DXGI device unavailable";
    dxgi->SetMaximumFrameLatency(1);
    Ref<IDXGIFactory2> factory2;
    if (FAILED(work->GetParent(__uuidof(IDXGIFactory2), (void**)factory2.out()))) return L"DXGI 1.2 is unavailable";
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = 16;
    sd.Height = 16;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    if (FAILED(factory2->CreateSwapChainForComposition(g.dev.p, &sd, nullptr, g.swap.out()))) return L"Couldn't create the overlay surface";
    if (FAILED(api.composition(dxgi.p, __uuidof(IDCompositionDevice), (void**)g.comp.out())) ||
        FAILED(g.comp->CreateTargetForHwnd(window, TRUE, g.target.out())) || FAILED(g.comp->CreateVisual(g.visual.out())) ||
        FAILED(g.visual->SetContent(g.swap.p)) || FAILED(g.target->SetRoot(g.visual.p)) || FAILED(g.comp->Commit()))
        return L"Couldn't attach the overlay to its window";

    if (!buildShaders(api, g)) return L"A shader failed to compile (details in DebugView)";
    D3D11_SAMPLER_DESC sm{};
    sm.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sm.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(Constants);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_QUERY_DESC qd{D3D11_QUERY_OCCLUSION, 0};
    if (FAILED(g.dev->CreateSamplerState(&sm, g.sampler.out())) || FAILED(g.dev->CreateBuffer(&bd, nullptr, g.constants.out())) ||
        FAILED(g.dev->CreateQuery(&qd, g.query.out())))
        return L"Couldn't create GPU state";
    g.monitor = monitor;
    return nullptr;
}

bool makeSurface(Gpu& g, Surface& s, int w, int h, DXGI_FORMAT format, UINT misc = 0) {
    s.reset();
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    d.MiscFlags = misc;
    s.w = w;
    s.h = h;
    return SUCCEEDED(g.dev->CreateTexture2D(&d, nullptr, s.tex.out())) && SUCCEEDED(g.dev->CreateShaderResourceView(s.tex.p, nullptr, s.in.out())) &&
           SUCCEEDED(g.dev->CreateRenderTargetView(s.tex.p, nullptr, s.out.out()));
}

bool resize(Gpu& g, int w, int h, int ow, int oh) {
    g.ctx->ClearState();
    g.freeSurfaces();
    g.ctx->Flush();
    if (FAILED(g.swap->ResizeBuffers(2, ow, oh, DXGI_FORMAT_UNKNOWN, 0))) return false;
    if (FAILED(g.swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)g.backTex.out())) || FAILED(g.dev->CreateRenderTargetView(g.backTex.p, nullptr, g.back.out())))
        return false;
    int sw = (w + 7) / 8, sh = (h + 7) / 8;
    for (int i = 0; i < 2; i++) {
        if (!makeSurface(g, g.raw[i], w, h, DXGI_FORMAT_B8G8R8A8_UNORM) || !makeSurface(g, g.tagged[i], w, h, DXGI_FORMAT_B8G8R8A8_UNORM) ||
            !makeSurface(g, g.small[i], sw, sh, DXGI_FORMAT_R8G8B8A8_UNORM) ||
            !makeSurface(g, g.tiny[i], (sw + 1) / 2, (sh + 1) / 2, DXGI_FORMAT_R8G8B8A8_UNORM) || !makeSurface(g, g.vel[i], sw, sh, DXGI_FORMAT_R8G8_SNORM))
            return false;
        float zero[4] = {0, 0, 0, 0};
        g.ctx->ClearRenderTargetView(g.vel[i].out.p, zero);
    }
    if (!makeSurface(g, g.velRaw, sw, sh, DXGI_FORMAT_R8G8_SNORM) || !makeSurface(g, g.coarse, (sw + 1) / 2, (sh + 1) / 2, DXGI_FORMAT_R8G8_SNORM)) return false;
    if (!makeSurface(g, g.hist, w, h, DXGI_FORMAT_B8G8R8A8_UNORM) || !makeSurface(g, g.frame, w, h, DXGI_FORMAT_B8G8R8A8_UNORM) || !makeSurface(g, g.shot, ow, oh, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_RESOURCE_MISC_GDI_COMPATIBLE)) return false;
    g.ow = ow;
    g.oh = oh;
    if (g.bridge) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w;
        d.Height = h;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(g.cap->CreateTexture2D(&d, nullptr, g.stage.out()))) return false;
    }
    g.w = w;
    g.h = h;
    return true;
}

void draw(Gpu& g, int shader, ID3D11RenderTargetView* to, int w, int h, Surface* a, Surface* b, Surface* c, float tm, Surface* d = nullptr) {
    ID3D11ShaderResourceView* none[4] = {nullptr, nullptr, nullptr, nullptr};
    g.ctx->PSSetShaderResources(0, 4, none);
    g.ctx->OMSetRenderTargets(1, &to, nullptr);
    D3D11_VIEWPORT vp{0, 0, (float)w, (float)h, 0, 1};
    g.ctx->RSSetViewports(1, &vp);
    Constants k{{1.0f / g.w, 1.0f / g.h}, {1.0f / g.small[0].w, 1.0f / g.small[0].h}, tm, realBlur ? 0.0f : strength / 100.0f, g.trail, realBlur ? angle / 360.0f : 0.0f, boost / 100.0f, {0, 0, 0}};
    g.ctx->UpdateSubresource(g.constants.p, 0, nullptr, &k, 0, 0);
    ID3D11ShaderResourceView* in[4] = {a ? a->in.p : nullptr, b ? b->in.p : nullptr, c ? c->in.p : nullptr, d ? d->in.p : nullptr};
    g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g.ctx->VSSetShader(g.vs.p, nullptr, 0);
    g.ctx->PSSetShader(g.ps[shader].p, nullptr, 0);
    g.ctx->PSSetShaderResources(0, 4, in);
    g.ctx->PSSetSamplers(0, 1, &g.sampler.p);
    g.ctx->PSSetConstantBuffers(0, 1, &g.constants.p);
    g.ctx->Draw(3, 0);
}

// cur holds the new raw frame. False when it is identical to the previous one.
bool analyse(Gpu& g, int cur, bool first) {
    int prev = cur ^ 1;
    Surface &s = g.small[cur], &ps = g.small[prev];
    draw(g, DOWN, s.out.p, s.w, s.h, &g.raw[cur], nullptr, nullptr, 1);
    if (first) {  // no history: use the frame as its own past
        g.ctx->OMSetRenderTargets(0, nullptr, nullptr);
        g.ctx->CopyResource(g.raw[prev].tex.p, g.raw[cur].tex.p);
        g.ctx->CopyResource(ps.tex.p, s.tex.p);
    } else {
        g.ctx->Begin(g.query.p);
        draw(g, CHANGED, g.velRaw.out.p, s.w, s.h, &s, &ps, nullptr, 1);
        g.ctx->End(g.query.p);
        UINT64 pixels = 1;
        ULONGLONG start = GetTickCount64();
        while (g.ctx->GetData(g.query.p, &pixels, sizeof pixels, 0) == S_FALSE && GetTickCount64() - start < 100) Sleep(1);  // was Sleep(0), which spins a CPU core
        if (!pixels) return false;
    }
    draw(g, TAG, g.tagged[cur].out.p, g.w, g.h, &g.raw[cur], &g.raw[prev], nullptr, 1);
    if (first) {
        g.ctx->OMSetRenderTargets(0, nullptr, nullptr);
        g.ctx->CopyResource(g.tagged[prev].tex.p, g.tagged[cur].tex.p);
    }
    // Both halves are rebuilt each time, so duplicates that were skipped can't leave a stale one behind.
    for (int i = 0; i < 2; i++) draw(g, HALF, g.tiny[i].out.p, g.tiny[i].w, g.tiny[i].h, &g.small[i], nullptr, nullptr, 1);
    draw(g, COARSE, g.coarse.out.p, g.coarse.w, g.coarse.h, &g.tiny[cur], &g.tiny[prev], nullptr, 1);
    draw(g, MOTION, g.velRaw.out.p, s.w, s.h, &s, &ps, &g.coarse, 1, &g.vel[prev]);
    draw(g, MEDIAN, g.vel[cur].out.p, s.w, s.h, &g.velRaw, nullptr, nullptr, 1);
    return true;
}

HRESULT show(Gpu& g, int cur, float tm) {
    draw(g, COMPOSE, g.frame.out.p, g.w, g.h, &g.tagged[cur], &g.tagged[cur ^ 1], &g.vel[cur], tm, &g.hist);
    g.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    g.ctx->CopyResource(g.hist.tex.p, g.frame.tex.p);
    if (g.ow == g.w && g.oh == g.h) g.ctx->CopyResource(g.backTex.p, g.frame.tex.p);
    else {
        draw(g, UP, g.shot.out.p, g.ow, g.oh, &g.frame, nullptr, nullptr, 1);
        g.ctx->OMSetRenderTargets(0, nullptr, nullptr);
        Ref<IDXGISurface1> gdi;  // pointer goes on after upscaling, so it stays native size
        HDC dc;
        if (g.cursor && SUCCEEDED(g.shot.tex->QueryInterface(__uuidof(IDXGISurface1), (void**)gdi.out())) && SUCCEEDED(gdi->GetDC(FALSE, &dc))) {
            DrawIconEx(dc, g.cx, g.cy, g.cursor, 0, 0, 0, nullptr, DI_NORMAL);
            gdi->ReleaseDC(nullptr);
        }
        g.ctx->CopyResource(g.backTex.p, g.shot.tex.p);
    }
    g.drawnX = g.cx;
    g.drawnY = g.cy;
    return g.swap->Present(0, 0);
}

// ---- finding and watching the Roblox window ----
struct Search { HWND best; long area; };
BOOL CALLBACK findGame(HWND h, LPARAM l) {
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);  // enough for the exe name, nothing else
    if (!process) return TRUE;
    wchar_t path[MAX_PATH];
    DWORD n = MAX_PATH;
    BOOL ok = QueryFullProcessImageNameW(process, 0, path, &n);
    CloseHandle(process);
    static const wchar_t name[] = L"\\RobloxPlayerBeta.exe";
    const int len = sizeof name / sizeof *name - 1;
    if (!ok || (int)n < len || lstrcmpiW(path + n - len, name)) return TRUE;
    RECT r;
    GetClientRect(h, &r);
    Search* s = (Search*)l;
    long area = (r.right - r.left) * (r.bottom - r.top);
    if (IsIconic(h)) area = 1;
    if (area > s->area) { s->area = area; s->best = h; }
    return TRUE;
}

bool newEnoughWindows() {  // older builds would capture the overlay as a black box
    typedef LONG(WINAPI* GetVersion_t)(OSVERSIONINFOW*);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    auto get = nt ? (GetVersion_t)(void*)GetProcAddress(nt, "RtlGetVersion") : nullptr;
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof v;
    return get && !get(&v) && (v.dwMajorVersion > 10 || (v.dwMajorVersion == 10 && v.dwBuildNumber >= 19041));
}

LRESULT CALLBACK overlayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, m, w, l);
}

void say(const wchar_t* text) { if (report) report(text); }

bool titled(HWND h) { return (GetWindowLongW(h, GWL_STYLE) & WS_CAPTION) == WS_CAPTION; }
bool clientOnScreen(HWND h, RECT& r) {
    POINT corner{0, 0};
    if (!GetClientRect(h, &r) || !ClientToScreen(h, &corner)) return false;
    OffsetRect(&r, corner.x, corner.y);
    return true;
}
// Roblox's own fullscreen: no title bar and the picture covers the whole monitor.
bool fullScreen(HWND h) {
    RECT r;
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    if (titled(h) || !clientOnScreen(h, r) || !GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
}

void loop(const Api& api, HWND window) {
    Gpu g;
    HWND game = nullptr;
    RECT placed{};
    bool visible = false, first = true, pending = false, smeared = false;
    int step = 1, steps = 1;
    int cur = 0, failures = 0, sources = 0, shown = 0;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const LONGLONG second = f.QuadPart;
    LONGLONG lastSource = 0, interval = second / 60, due = 0, lastChange = 0, mark = 0;
    ULONGLONG searched = 0;

    auto now = [] { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; };
    HWND shrunk = nullptr;  // the game window we resized for upscaling
    WINDOWPLACEMENT saved{};
    RECT full{}, home{};         // the picture and the whole window before resizing
    SIZE made{};
    LONG style = 0;
    int drawn = 0, resizes = 0;  // shown in the status line when upscaling pauses
    int fixes = 0;               // times the size had to be applied again
    ULONGLONG fixedAt = 0;
    bool drawnAny = false;
    wchar_t last[256] = L"";
    auto once = [&](const wchar_t* text) {  // don't flood the page with the same line
        if (lstrcmpW(text, last)) { lstrcpynW(last, text, 256); say(text); }
    };
    bool told = true;
    ULONGLONG since = 0;  // watchdog: a shrunk window must produce a picture
    const wchar_t* stuck = L"nothing yet";
    HRESULT code = S_OK;
    wchar_t failed[128] = L"";
    LONG applied = 100;
    auto unshrink = [&] {
        if (!shrunk) return;
        ClipCursor(nullptr);
        if (IsWindow(shrunk)) {  // style first, so a maximised window is maximised with its frame back
            DWORD keep = (DWORD)GetWindowLongW(shrunk, GWL_STYLE) & (WS_VISIBLE | WS_MINIMIZE);
            SetWindowLongW(shrunk, GWL_STYLE, (LONG)(((DWORD)style & ~(DWORD)(WS_MAXIMIZE | WS_MINIMIZE | WS_VISIBLE)) | keep));
            if (IsWindowVisible(shrunk)) {
                if (IsIconic(shrunk)) saved.showCmd = SW_SHOWMINNOACTIVE;
                else if (saved.showCmd != SW_SHOWMAXIMIZED) saved.showCmd = SW_SHOWNOACTIVATE;
                SetWindowPlacement(shrunk, &saved);  // keeps the maximised / restore-down state right
                // Then say it outright, so the window never stays small if the placement call is ignored.
                if (saved.showCmd == SW_SHOWMAXIMIZED) { if (!IsZoomed(shrunk)) ShowWindow(shrunk, SW_MAXIMIZE); }
                else if (!IsIconic(shrunk))
                    SetWindowPos(shrunk, nullptr, home.left, home.top, home.right - home.left, home.bottom - home.top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            SetWindowPos(shrunk, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        shrunk = nullptr;
    };
    // Takes the title bar off and sizes the game to percent of the picture it had (held in full).
    auto applySize = [&](HWND h, LONG percent) {
        if (IsZoomed(h)) ShowWindow(h, SW_SHOWNOACTIVATE);  // SW_RESTORE would steal focus
        SetWindowLongW(h, GWL_STYLE, (LONG)((DWORD)GetWindowLongW(h, GWL_STYLE) & ~(DWORD)(WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZE)));
        SetWindowPos(h, nullptr, full.left, full.top, (full.right - full.left) * percent / 100, (full.bottom - full.top) * percent / 100,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        Sleep(200);
        RECT cr{};
        GetClientRect(h, &cr);
        made = {cr.right, cr.bottom};
    };
    typedef BOOL(WINAPI* MagInit_t)();
    typedef BOOL(WINAPI* MagShow_t)(BOOL);
    HMODULE mag = LoadLibraryW(L"Magnification.dll");
    auto magInit = mag ? (MagInit_t)(void*)GetProcAddress(mag, "MagInitialize") : nullptr;
    MagShow_t magShow = magInit && magInit() ? (MagShow_t)(void*)GetProcAddress(mag, "MagShowSystemCursor") : nullptr;
    bool noPointer = false;
    auto systemCursor = [&](bool on) {
        if (magShow && noPointer == on) { magShow(on); noPointer = !on; }
    };
    int homeSpeed = 0;  // the person's Windows pointer speed while we have it lowered
    auto slowMouse = [&](LONG percent) {  // 100 restores
        if (percent >= 100) {
            if (homeSpeed) SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)homeSpeed, 0);
            homeSpeed = 0;
            return;
        }
        int speed = 10;
        if (homeSpeed || !SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &speed, 0) || speed < 1 || speed > 20) return;
        static const int t[20] = {1, 2, 4, 8, 12, 16, 20, 24, 28, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104, 112};
        int target = t[speed - 1] * percent / 100, best = 0;
        for (int i = 1; i < 20; i++)
            if ((t[i] > target ? t[i] - target : target - t[i]) < (t[best] > target ? t[best] - target : target - t[best])) best = i;
        if (SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)(best + 1), 0)) homeSpeed = speed;
    };
    auto hide = [&] {
        slowMouse(100);
        if (shrunk) ClipCursor(nullptr);
        systemCursor(true);
        if (visible) ShowWindow(window, SW_HIDE);
        visible = pending = smeared = false;
        first = true;
        mark = 0;
        sources = shown = 0;
        g.dup.reset();  // nothing is captured while paused
    };
    auto fail = [&](const wchar_t* why) {
        hide();
        unshrink();
        g.destroy();
        failures++;
        if (failures < 5) say(why);
        else {
            wchar_t text[256];
            wsprintfW(text, L"%.150ls. Stopped; switch off and on to retry", why);
            say(text);
        }
        for (int i = 0; i < 20 && wanted; i++) Sleep(100);
    };

    while (wanted) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        if (failures >= 5) { Sleep(200); continue; }  // gave up; toggle off and on to retry

        static bool desktop = false;
        if (desktop != (everywhere != 0)) { desktop = !desktop; hide(); unshrink(); game = nullptr; searched = 0; }
        if (desktop) {  // follow whichever screen is in use
            game = GetForegroundWindow();
            if (!game) game = GetShellWindow();
        }
        if (!desktop && game && (!IsWindow(game) || !IsWindowVisible(game))) {
            hide(); unshrink(); g.destroy();
            game = nullptr;
            once(L"Waiting for Roblox");
        }
        // Look again now and then: the first window Roblox opens is not always the game window.
        if (!desktop && (!shrunk || IsIconic(game)) && GetTickCount64() - searched > 500) {
            searched = GetTickCount64();
            Search s{nullptr, 0};
            EnumWindows(findGame, (LPARAM)&s);
            if (s.best != game) { hide(); unshrink(); game = s.best; }
        }
        if (!game || (!desktop && IsIconic(game))) { hide(); since = 0; Sleep(game ? 30 : 250); continue; }

        DWORD gamePid = 0, frontPid = 0;
        DWORD thread = GetWindowThreadProcessId(game, &gamePid);
        GetWindowThreadProcessId(GetForegroundWindow(), &frontPid);
        GUITHREADINFO gui{};
        gui.cbSize = sizeof gui;
        if (!desktop && GetGUIThreadInfo(thread, &gui) && (gui.flags & GUI_INMOVESIZE)) { hide(); since = 0; Sleep(30); continue; }

        // The GPU pipeline belongs to the adapter driving the game's screen; (re)build it when that changes.
        HMONITOR monitor = MonitorFromWindow(game, MONITOR_DEFAULTTONEAREST);
        if (monitor != g.monitor || g.nvWanted != useNvidia) {
            hide();
            if (const wchar_t* why = build(api, g, monitor, window)) { fail(why); continue; }
            placed = RECT{};
        }

        // Upscaling is applied as soon as the window exists, focused or not.
        LONG want = desktop ? 100 : scale;  // never resize other apps' windows
        if (shrunk && (shrunk != game || applied != want)) { hide(); unshrink(); Sleep(200); continue; }
        bool exclusive = fullScreen(game);
        if (!shrunk && want < 100 && titled(game)) {
            RECT was{};
            MONITORINFO mi{};
            mi.cbSize = sizeof mi;
            saved.length = sizeof saved;
            if (clientOnScreen(game, was) && was.right - was.left >= 640 && was.bottom - was.top >= 360 &&
                GetWindowPlacement(game, &saved) && GetWindowRect(game, &home) && GetMonitorInfoW(monitor, &mi) && CopyRect(&full, &mi.rcMonitor)) {
                hide();
                style = GetWindowLongW(game, GWL_STYLE);
                applySize(game, want);
                shrunk = game;
                applied = want;
                resizes++;
                fixes = drawn = 0;
                told = false;
                failed[0] = 0;
                since = 0;
                stuck = L"starting capture";
                continue;
            }
        }
        if (shrunk && !exclusive) {  // Roblox restores its own size while loading, and after F11
            if (GetTickCount64() - fixedAt > 20000) fixes = 0;  // the limit is for a fight, not for a long session
            RECT c{};
            GetClientRect(game, &c);
            if (IsZoomed(game) || titled(game) || c.right != made.cx || c.bottom != made.cy) {
                if (fixes < 5) { fixes++; fixedAt = GetTickCount64(); resizes++; hide(); applySize(game, want); continue; }
                if (IsZoomed(game) || titled(game)) {
                    hide(); unshrink();
                    InterlockedExchange(&scale, 100);
                    once(L"Roblox keeps undoing the resize, so upscaling is off. Switch Enable off and on to retry");
                    continue;
                }
                made = {c.right, c.bottom};  // it insists on this size: upscale from it
            }
        }
        bool scaled = shrunk && !exclusive;

        if (!desktop && frontPid != gamePid) {
            if (shrunk && !told) {
                wchar_t text[200];
                if (drawn) wsprintfW(text, L"Upscale paused | drew %d frames | %dx%d > %dx%d | resized %d", drawn, (int)made.cx, (int)made.cy, g.ow, g.oh, resizes);
                else wsprintfW(text, L"Roblox found and resized to %dx%d. Click into it", (int)made.cx, (int)made.cy);
                once(text);
                told = true;
            } else if (!shrunk && !drawnAny) once(L"Roblox found. Click into it");
            since = 0;
            hide(); Sleep(30); continue;
        }
        if (!scaled && !boost && multiplier <= 1 && (realBlur ? !angle : !strength && !trails)) {  // nothing to do: stay out of the way
            once(L"Idle: frame gen, blur and trails are all off");
            hide(); since = 0; Sleep(100); continue;
        }
        // Watchdog: a focused game must produce a picture, otherwise say where it stops and give the window back.
        if (!visible) {
            if (!since) since = GetTickCount64();
            else if (GetTickCount64() - since > 3000) {
                wsprintfW(failed, L"Nothing drawn: stuck at %.40ls (%08X)", stuck, (unsigned)code);
                if (scaled) InterlockedExchange(&scale, 100);  // first, so nothing can shrink it again
                once(failed);
                if (scaled) { hide(); unshrink(); }
                since = 0;
                continue;
            }
        } else since = 0;

        RECT client;
        MONITORINFO screen{};
        screen.cbSize = sizeof screen;
        if (desktop ? !GetMonitorInfoW(monitor, &screen) : !clientOnScreen(game, client)) { hide(); Sleep(30); continue; }
        if (desktop) client = screen.rcMonitor;
        RECT area;
        if (!IntersectRect(&area, &client, &g.desk) || area.right - area.left < 64 || area.bottom - area.top < 64) { stuck = L"window size"; hide(); Sleep(50); continue; }
        int w = area.right - area.left, h = area.bottom - area.top;
        RECT out = area;
        if (scaled && !IntersectRect(&out, &full, &g.desk)) out = area;
        int ow = out.right - out.left, oh = out.bottom - out.top;
        g.cursor = nullptr;
        if (!scaled && noPointer) { ClipCursor(nullptr); systemCursor(true); slowMouse(100); }
        if (scaled) {  // real pointer lives in the small window; the one you see is mapped to the full screen
            RECT clip{};
            GetClipCursor(&clip);
            bool inside = clip.left >= area.left && clip.top >= area.top && clip.right <= area.right && clip.bottom <= area.bottom;
            // Shift lock and first person clip tighter than the window. Never widen that.
            bool locked = inside && (clip.right - clip.left < w - 8 || clip.bottom - clip.top < h - 8);
            if (!inside) ClipCursor(&area);
            slowMouse(locked || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ? 100 : want);
            CURSORINFO ci{};
            ci.cbSize = sizeof ci;
            ICONINFO icon{};
            HCURSOR arrow = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));  // Roblox hides the Windows one, so use the normal arrow
            if (!locked && GetCursorInfo(&ci) && GetIconInfo(arrow, &icon)) {
                g.cursor = arrow;
                g.cx = (ci.ptScreenPos.x - area.left) * ow / w - (int)icon.xHotspot;
                g.cy = (ci.ptScreenPos.y - area.top) * oh / h - (int)icon.yHotspot;
                if (icon.hbmMask) DeleteObject(icon.hbmMask);
                if (icon.hbmColor) DeleteObject(icon.hbmColor);
            }
            systemCursor(!visible);
        }
        if (w != g.w || h != g.h || ow != g.ow || oh != g.oh) {
            hide();
            if (!resize(g, w, h, ow, oh)) { fail(L"Couldn't allocate video memory"); continue; }
        }
        if (!EqualRect(&out, &placed)) {
            SetWindowPos(window, nullptr, out.left, out.top, ow, oh, SWP_NOZORDER | SWP_NOACTIVATE);
            placed = out;
            first = true;
            pending = smeared = false;
        }
        if (!g.dup) {
            HRESULT hr = g.output->DuplicateOutput(g.bridge ? g.cap.p : g.dev.p, g.dup.out());
            if (FAILED(hr)) {
                fail(hr == DXGI_ERROR_UNSUPPORTED ? L"Capture refused. In Windows graphics settings, set Godless to Power saving"
                                                  : L"Couldn't start screen capture");
                continue;
            }
            first = true;
        }

        DWORD wait = 30;
        if (pending) {
            LONGLONG left = due - now();
            wait = left > 0 ? (DWORD)((left * 1000 + second - 1) / second) : 0;  // round up: no spinning
        }
        if (scaled && wait > 6) wait = 6;  // keep the drawn pointer responsive
        DXGI_OUTDUPL_FRAME_INFO info{};
        Ref<IDXGIResource> resource;
        HRESULT hr = g.dup->AcquireNextFrame(wait, &info, resource.out());
        bool copied = false;
        if (SUCCEEDED(hr)) {
            if (info.LastPresentTime.QuadPart || first) {  // otherwise only the mouse moved
                Ref<ID3D11Texture2D> desktop;
                if (SUCCEEDED(resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)desktop.out()))) {
                    D3D11_BOX box{(UINT)(area.left - g.desk.left), (UINT)(area.top - g.desk.top), 0,
                                  (UINT)(area.right - g.desk.left), (UINT)(area.bottom - g.desk.top), 1};
                    if (!first) cur ^= 1;
                    if (!g.bridge) {
                        g.ctx->CopySubresourceRegion(g.raw[cur].tex.p, 0, 0, 0, 0, desktop.p, 0, &box);
                        copied = true;
                    } else {  // iGPU -> system memory -> NVIDIA
                        g.capCtx->CopySubresourceRegion(g.stage.p, 0, 0, 0, 0, desktop.p, 0, &box);
                        D3D11_MAPPED_SUBRESOURCE m{};
                        if (SUCCEEDED(g.capCtx->Map(g.stage.p, 0, D3D11_MAP_READ, 0, &m))) {
                            g.ctx->UpdateSubresource(g.raw[cur].tex.p, 0, nullptr, m.pData, m.RowPitch, 0);
                            g.capCtx->Unmap(g.stage.p, 0);
                            copied = true;
                        } else if (!first) cur ^= 1;
                    }
                }
            }
            resource.reset();
            g.dup->ReleaseFrame();
        } else if (hr != DXGI_ERROR_WAIT_TIMEOUT) {
            stuck = L"capture lost";
            code = hr;
            hide();  // mode change, secure desktop or a lost device: rebuild
            g.destroy();
            Sleep(250);
            continue;
        }

        if (!drawn) stuck = copied ? L"drawing" : SUCCEEDED(hr) ? L"copying the frame" : L"no frame from Windows";
        HRESULT presented = S_OK;
        bool drew = false;
        if (copied) {
            LONGLONG stamp = info.LastPresentTime.QuadPart ? info.LastPresentTime.QuadPart : now();
            bool was = first;
            if (analyse(g, cur, was)) {
                LONGLONG gap = stamp - lastSource;
                if (!was && gap > 0 && gap < second / 5) interval = (interval * 7 + gap) / 8;
                lastSource = stamp;
                lastChange = now();
                first = false;
                sources++;
                int fit = (int)((interval * g.refresh + second / 2) / second);  // frames the screen has room for
                steps = (int)multiplier < fit ? (int)multiplier : fit;
                if (was || steps < 1 || interval >= second / 12) steps = 1;
                step = 1;
                g.trail = was || !trails || realBlur ? 0.0f : powf(trails * 0.008f, 1.0f / steps);
                presented = show(g, cur, 1.0f / steps);
                drew = true;
                pending = steps > 1;
                due = now() + interval / steps;
                smeared = !was;
            } else {
                cur ^= 1;  // duplicate: forget it
            }
        }
        if (!drew && pending && now() >= due) {
            step++;
            presented = show(g, cur, (float)step / steps);
            drew = true;
            pending = step < steps;
            due += interval / steps;
        }
        if (!drew && !pending && !first && g.cursor && (g.cx != g.drawnX || g.cy != g.drawnY)) {
            g.trail = 0;
            presented = show(g, cur, 1.0f);
            drew = true;
        }
        LONGLONG calm = interval * 5 / 2 > second / 12 ? interval * 5 / 2 : second / 12;
        if (!drew && !pending && smeared && now() - lastChange > calm) {  // motion stopped: leave a sharp picture
            float zero[4] = {0, 0, 0, 0};
            g.ctx->ClearRenderTargetView(g.vel[cur].out.p, zero);
            g.trail = 0;
            presented = show(g, cur, 1.0f);
            drew = true;
            smeared = false;
        }
        if (presented == DXGI_ERROR_DEVICE_REMOVED || presented == DXGI_ERROR_DEVICE_RESET) { fail(L"The graphics driver restarted"); continue; }
        if (drew) {
            if (scaled) { drawn++; told = false; }
            drawnAny = true;
            last[0] = 0;  // the status line now shows frame rates
            shown++;
            failures = 0;
            if (!visible) {
                SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                visible = true;
            }
        }
        if (now() - mark > 2 * second) {
            if (mark && visible) {
                wchar_t text[256];
                wsprintfW(text, L"%.80ls  |  %dx%d > %dx%d  |  %d fps in, %d out  |  x%d of x%d, %d Hz screen%ls", g.name, g.w, g.h, g.ow, g.oh, sources / 2, shown / 2, steps, (int)multiplier, g.refresh,
                          want < 100 && !scaled ? L"  |  upscaling needs windowed Roblox (not F11)" : L"");
                say(text);
            }
            mark = now();
            sources = shown = 0;
        }
    }
    hide();
    unshrink();
    g.destroy();
    typedef BOOL(WINAPI* MagEnd_t)();
    if (auto magEnd = mag && magShow ? (MagEnd_t)(void*)GetProcAddress(mag, "MagUninitialize") : nullptr) magEnd();
}

DWORD WINAPI run(void*) {
    typedef HANDLE(WINAPI* SetAwareness_t)(HANDLE);
    typedef UINT(WINAPI* Period_t)(UINT);
    HMODULE user = GetModuleHandleW(L"user32.dll"), mm = LoadLibraryW(L"winmm.dll");
    auto aware = (SetAwareness_t)(void*)GetProcAddress(user, "SetThreadDpiAwarenessContext");
    if (aware) aware((HANDLE)(LONG_PTR)-4);  // per monitor: every rectangle is in real pixels

    Api api{};
    if (!newEnoughWindows()) { say(L"Needs Windows 10 version 2004 or newer"); return 0; }
    if (!api.load()) { say(L"Direct3D components are missing"); return 0; }

    WNDCLASSW c{};
    c.lpfnWndProc = overlayProc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"GodlessSmooth";
    RegisterClassW(&c);
    HWND window = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                  c.lpszClassName, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, c.hInstance, nullptr);
    if (!window) { say(L"Couldn't create the overlay window"); return 0; }
    SetLayeredWindowAttributes(window, 0, 255, LWA_ALPHA);
    typedef BOOL(WINAPI* SetAffinity_t)(HWND, DWORD);
    auto affinity = (SetAffinity_t)(void*)GetProcAddress(user, "SetWindowDisplayAffinity");
    if (!affinity || !affinity(window, 0x11 /* WDA_EXCLUDEFROMCAPTURE */)) {
        say(L"Windows wouldn't hide the overlay from capture, so it stays off");
    } else {
        auto begin = mm ? (Period_t)(void*)GetProcAddress(mm, "timeBeginPeriod") : nullptr;
        auto end = mm ? (Period_t)(void*)GetProcAddress(mm, "timeEndPeriod") : nullptr;
        if (begin) begin(1);
        say(L"Waiting for Roblox");
        loop(api, window);
        if (end) end(1);
    }
    DestroyWindow(window);
    UnregisterClassW(c.lpszClassName, c.hInstance);
    if (mm) FreeLibrary(mm);
    return 0;
}

// Call both from the UI thread only.
void stop() {
    InterlockedExchange(&wanted, 0);
    if (!worker) return;
    // The worker never sends messages to the UI thread. The limit is for a stuck graphics driver.
    if (WaitForSingleObject(worker, 5000) == WAIT_TIMEOUT) { say(L"Still stopping"); return; }
    CloseHandle(worker);
    worker = nullptr;
    say(L"Off");
}
void start(Status status) {
    report = status;
    if (worker && WaitForSingleObject(worker, 0) == WAIT_TIMEOUT) return;
    if (worker) CloseHandle(worker);
    InterlockedExchange(&wanted, 1);
    worker = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    if (!worker) say(L"Couldn't start the overlay thread");
}
void setStrength(int percent) { InterlockedExchange(&strength, percent < 0 ? 0 : percent > 100 ? 100 : percent); }

}  // namespace fg
