// SPDX-License-Identifier: MPL-2.0
// What a desktop does, off the screen: clear, textured quads with blending, copies, read back, a surface shared by two devices.
// d3d11_test.exe [warp] : every picture is compared with the result calculated here
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
static const char *HL = "cbuffer P : register(b0) { float4 r; float4 k; };\nstruct V { float4 p : SV_Position; float2 t : A; };\nTexture2D T : register(t0); SamplerState S : register(s0);\n"
 "V vs(uint i : SV_VertexID) { V o; float2 q = float2(i & 1, i >> 1); o.t = q; o.p = float4(lerp(r.xy, r.zw, q) * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
 "float4 tex(V i) : SV_Target { return T.Sample(S, i.t) * k; }\nfloat4 col(V i) : SV_Target { return k; }\n";
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) { printf("%s: error %08lx, removed %08lx\n", #x, h_, D ? ID3D11Device_GetDeviceRemovedReason(D) : 0); fflush(stdout); return 2; } } while (0)
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return 1000.0 * c.QuadPart / f.QuadPart; }
static ID3D11Device *D; static ID3D11DeviceContext *X; static ID3D11Buffer *Cb; static int Bad;
static ID3DBlob *sh(const char *e, const char *t) { ID3DBlob *b = 0, *m = 0; if (FAILED(D3DCompile(HL, strlen(HL), 0, 0, 0, e, t, 0, 0, &b, &m))) printf("shader %s: %s\n", e, m ? (char *)ID3D10Blob_GetBufferPointer(m) : "?"); return b; }
static void quad(float x0, float y0, float x1, float y1, float r, float g, float b, float a) { float c[8] = { x0, y0, x1, y1, r, g, b, a }; ID3D11DeviceContext_UpdateSubresource(X, (ID3D11Resource *)Cb, 0, 0, c, 0, 0); ID3D11DeviceContext_Draw(X, 4, 0); }
static LONG WINAPI crash(EXCEPTION_POINTERS *e) { HMODULE m = 0; char n[260] = "?"; void *at = e->ExceptionRecord->ExceptionAddress; GetModuleHandleExA(6, at, &m); if (m) GetModuleFileNameA(m, n, 260); printf("CRASH %08lx in %s +%llx\n", e->ExceptionRecord->ExceptionCode, n, (unsigned long long)((char *)at - (char *)m)); fflush(stdout); TerminateProcess(GetCurrentProcess(), 9); return 1; }
static int near_(uint32_t a, uint32_t b, int d) { for (int i = 0; i < 32; i += 8) if (abs((int)(a >> i & 255) - (int)(b >> i & 255)) > d) return 0; return 1; }
static int look(ID3D11Texture2D *t, const char *what, uint32_t (*want)(int, int), int d)
{
	D3D11_TEXTURE2D_DESC td; ID3D11Texture2D_GetDesc(t, &td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
	ID3D11Texture2D *s; D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11Device_CreateTexture2D(D, &td, 0, &s)); double a = ms(); ID3D11DeviceContext_CopyResource(X, (ID3D11Resource *)s, (ID3D11Resource *)t); OK(ID3D11DeviceContext_Map(X, (ID3D11Resource *)s, 0, D3D11_MAP_READ, 0, &m)); a = ms() - a;
	unsigned bad = 0; char f[99] = ""; for (int y = 0; y < (int)td.Height; y++) for (int x = 0; x < (int)td.Width; x++) { uint32_t p = ((uint32_t *)((char *)m.pData + y * m.RowPitch))[x], w = want(x, y); if (!near_(p, w, d) && !bad++) sprintf(f, ", first at %d,%d: %08x instead of %08x", x, y, p, w); }
	ID3D11DeviceContext_Unmap(X, (ID3D11Resource *)s, 0); ID3D11Texture2D_Release(s); printf("%-34s %s, %u wrong%s (read back %.1f ms)\n", what, bad ? "BAD" : "ok", bad, f, a); fflush(stdout); Bad += !!bad; return bad;
}
enum { W = 1080, H = 2408 };
static uint32_t chk(int x, int y) { return ((x >> 3 ^ y >> 3) & 1) ? 0xFF3366CC : 0xFFFFEEDD; }
static uint32_t w_clear(int x, int y) { return 0xFF204060; }
static uint32_t w_tex(int x, int y) { return x < 256 && y < 256 ? chk(x, y) : 0xFF204060; }
static uint32_t mix(uint32_t a, uint32_t b) { uint32_t r = 0; for (int i = 0; i < 32; i += 8) r |= (((a >> i & 255) + (b >> i & 255) + 1) / 2) << i; return r; }
static uint32_t w_blend(int x, int y) { uint32_t b = w_tex(x, y); return x >= 128 && x < 512 && y >= 128 && y < 512 ? mix(b, 0xFFFF0000) | 0xFF000000 : b; }
static uint32_t w_copy(int x, int y) { return y >= 1000 && y < 1600 && x < 600 ? w_blend(x, y - 1000) : w_blend(x, y); }
int main(int n, char **v)
{
	SetUnhandledExceptionFilter(crash); int warp = n > 1 && !strcmp(v[1], "warp"); D3D_FEATURE_LEVEL fl; double t0 = ms();
	OK(D3D11CreateDevice(0, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, 0, 0, D3D11_SDK_VERSION, &D, &fl, &X));
	IDXGIDevice *gd; IDXGIAdapter *ad; DXGI_ADAPTER_DESC de; OK(ID3D11Device_QueryInterface(D, &IID_IDXGIDevice, (void **)&gd)); OK(IDXGIDevice_GetAdapter(gd, &ad)); OK(IDXGIAdapter_GetDesc(ad, &de));
	printf("%ls, level %x, device in %.0f ms, own driver %s\n", de.Description, fl, ms() - t0, GetModuleHandleA("epiumd_vk.dll") ? GetModuleHandleA("vulkan_freedreno.dll") ? "GPU" : "epiumd_vk without Turnip" : "no (WARP)"); fflush(stdout);
	D3D11_TEXTURE2D_DESC td = { W, H, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE }; ID3D11Texture2D *A; ID3D11RenderTargetView *R; OK(ID3D11Device_CreateTexture2D(D, &td, 0, &A)); OK(ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)A, 0, &R));
	float k[4] = { 32 / 255.f, 64 / 255.f, 96 / 255.f, 1 }; ID3D11DeviceContext_ClearRenderTargetView(X, R, k); look(A, "clear", w_clear, 0);
	ID3DBlob *a = sh("vs", "vs_4_0"), *b = sh("tex", "ps_4_0"), *c = sh("col", "ps_4_0"); if (!a || !b || !c) return 2; ID3D11VertexShader *Vs; ID3D11PixelShader *Pt, *Pc;
	OK(ID3D11Device_CreateVertexShader(D, ID3D10Blob_GetBufferPointer(a), ID3D10Blob_GetBufferSize(a), 0, &Vs)); OK(ID3D11Device_CreatePixelShader(D, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), 0, &Pt)); OK(ID3D11Device_CreatePixelShader(D, ID3D10Blob_GetBufferPointer(c), ID3D10Blob_GetBufferSize(c), 0, &Pc));
	D3D11_BUFFER_DESC bd = { 32, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER }; OK(ID3D11Device_CreateBuffer(D, &bd, 0, &Cb));
	static uint32_t px[256 * 256]; for (int i = 0; i < 65536; i++) px[i] = chk(i & 255, i >> 8); D3D11_TEXTURE2D_DESC sd = { 256, 256, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE }; D3D11_SUBRESOURCE_DATA in = { px, 1024 }; ID3D11Texture2D *T; ID3D11ShaderResourceView *Tv; OK(ID3D11Device_CreateTexture2D(D, &sd, &in, &T)); OK(ID3D11Device_CreateShaderResourceView(D, (ID3D11Resource *)T, 0, &Tv));
	D3D11_SAMPLER_DESC ss = { D3D11_FILTER_MIN_MAG_MIP_LINEAR, 3, 3, 3 }; ID3D11SamplerState *Ss; OK(ID3D11Device_CreateSamplerState(D, &ss, &Ss)); D3D11_BLEND_DESC bl = { 0 }; bl.RenderTarget[0] = (D3D11_RENDER_TARGET_BLEND_DESC){ TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, 15 }; ID3D11BlendState *Bl; OK(ID3D11Device_CreateBlendState(D, &bl, &Bl));
	D3D11_VIEWPORT vp = { 0, 0, W, H, 0, 1 }; ID3D11DeviceContext_OMSetRenderTargets(X, 1, &R, 0); ID3D11DeviceContext_RSSetViewports(X, 1, &vp); ID3D11DeviceContext_IASetPrimitiveTopology(X, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); ID3D11DeviceContext_VSSetShader(X, Vs, 0, 0); ID3D11DeviceContext_PSSetShader(X, Pt, 0, 0);
	ID3D11DeviceContext_VSSetConstantBuffers(X, 0, 1, &Cb); ID3D11DeviceContext_PSSetConstantBuffers(X, 0, 1, &Cb); ID3D11DeviceContext_PSSetShaderResources(X, 0, 1, &Tv); ID3D11DeviceContext_PSSetSamplers(X, 0, 1, &Ss);
	quad(0, 0, 256.f / W, 256.f / H, 1, 1, 1, 1); look(A, "picture", w_tex, 0);
	ID3D11DeviceContext_OMSetBlendState(X, Bl, 0, ~0u); ID3D11DeviceContext_PSSetShader(X, Pc, 0, 0); quad(128.f / W, 128.f / H, 512.f / W, 512.f / H, .5f, 0, 0, .5f); look(A, "half transparent box", w_blend, 1);
	ID3D11Texture2D *A2; OK(ID3D11Device_CreateTexture2D(D, &td, 0, &A2)); ID3D11DeviceContext_CopyResource(X, (ID3D11Resource *)A2, (ID3D11Resource *)A); D3D11_BOX bx = { 0, 0, 0, 600, 600, 1 }; ID3D11DeviceContext_CopySubresourceRegion(X, (ID3D11Resource *)A2, 0, 0, 1000, 0, (ID3D11Resource *)A, 0, &bx); look(A2, "copies", w_copy, 1);
	D3D11_QUERY_DESC qd = { D3D11_QUERY_EVENT }; ID3D11Query *Q; OK(ID3D11Device_CreateQuery(D, &qd, &Q));
	/* a second device sees what the first one drew */
	{ td.MiscFlags = D3D11_RESOURCE_MISC_SHARED; ID3D11Texture2D *Sh, *Sh2; IDXGIResource *gr; HANDLE sh; ID3D11Device *D1 = D, *D2; ID3D11DeviceContext *X1 = X, *X2; OK(ID3D11Device_CreateTexture2D(D, &td, 0, &Sh)); ID3D11DeviceContext_CopyResource(X, (ID3D11Resource *)Sh, (ID3D11Resource *)A2); ID3D11DeviceContext_End(X, (ID3D11Asynchronous *)Q); ID3D11DeviceContext_Flush(X); { BOOL e; while (ID3D11DeviceContext_GetData(X, (ID3D11Asynchronous *)Q, &e, 4, 0) == S_FALSE) SwitchToThread(); }
	OK(ID3D11Texture2D_QueryInterface(Sh, &IID_IDXGIResource, (void **)&gr)); OK(IDXGIResource_GetSharedHandle(gr, &sh)); OK(D3D11CreateDevice(0, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, 0, 0, D3D11_SDK_VERSION, &D2, 0, &X2)); D = D2; OK(ID3D11Device_OpenSharedResource(D2, sh, &IID_ID3D11Texture2D, (void **)&Sh2)); X = X2; look(Sh2, "shared by two devices", w_copy, 1); D = D1; X = X1; td.MiscFlags = 0; }
	/* speed: a full screen like DWM draws it, 12 windows, half transparent */
	int f = 0; t0 = ms(); do { ID3D11DeviceContext_ClearRenderTargetView(X, R, k); ID3D11DeviceContext_PSSetShader(X, Pt, 0, 0); for (int i = 0; i < 12; i++) quad(i * .03f, i * .05f, .6f + i * .03f, .4f + i * .05f, 1, 1, 1, i & 1 ? .8f : 1); ID3D11DeviceContext_End(X, (ID3D11Asynchronous *)Q); ID3D11DeviceContext_Flush(X); BOOL e = 0; HRESULT h; while ((h = ID3D11DeviceContext_GetData(X, (ID3D11Asynchronous *)Q, &e, 4, 0)) == S_FALSE) SwitchToThread(); if (FAILED(h)) { printf("query %08lx\n", h); Bad++; break; } f++; } while (ms() - t0 < 3000);
	printf("full screens with 12 windows: %d in 3 s, %.1f ms each\n", f, (ms() - t0) / f); t0 = ms(); for (int i = 0; i < 20; i++) { ID3D11DeviceContext_CopyResource(X, (ID3D11Resource *)A2, (ID3D11Resource *)A); ID3D11DeviceContext_End(X, (ID3D11Asynchronous *)Q); ID3D11DeviceContext_Flush(X); BOOL e; while (ID3D11DeviceContext_GetData(X, (ID3D11Asynchronous *)Q, &e, 4, 0) == S_FALSE) SwitchToThread(); } printf("full screen copy: %.1f ms\n", (ms() - t0) / 20);
	printf(Bad ? "SOMETHING IS WRONG: %d\n" : "ALL GOOD\n", Bad); return Bad ? 3 : 0;
}
