// SPDX-License-Identifier: MPL-2.0
// Direct3D 11 cube. d3d11.dll and dxgi.dll next to this file are DXVK's
#define COBJMACROS
#include "common.h"
#include <d3d11.h>
#include <d3dcompiler.h>
static const char *HL = "cbuffer P : register(b0) { column_major float4x4 m; };\nstruct V { float4 p : SV_Position; float2 uv : A; nointerpolation int face : B; };\n"
"static const float3 N[6] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };\nstatic const float2 Q[6] = { {-1,-1}, {1,-1}, {1,1}, {-1,-1}, {1,1}, {-1,1} };\n"
"static const float3 C[4] = { {0.949,0.314,0.133}, {0.498,0.729,0.0}, {1.0,0.725,0.0}, {0.0,0.643,0.937} };\n"
"V vs(uint i : SV_VertexID) { V o; o.face = i / 6; o.uv = Q[i % 6]; float3 n = N[o.face], a = n.yzx, b = cross(n, a); o.p = mul(m, float4(n + a * o.uv.x + b * o.uv.y, 1)); return o; }\n"
"float4 ps(V i) : SV_Target { float2 a = abs(i.uv); int q = (i.uv.x > 0 ? 1 : 0) + (i.uv.y > 0 ? 2 : 0); bool gap = min(a.x, a.y) < 0.05 || max(a.x, a.y) > 0.9; return float4(gap ? float3(0.12, 0.14, 0.2) : C[q] * (1.0 - 0.12 * float(uint(i.face) % 3)), 1); }\n";
static ID3D11Device *D; static ID3D11DeviceContext *X; static IDXGISwapChain *S; static ID3D11Texture2D *B; static ID3D11RenderTargetView *R; static ID3D11VertexShader *Vs; static ID3D11PixelShader *Ps; static ID3D11Buffer *Cb; static ID3D11RasterizerState *Rs; static uint32_t Px[SIDE * SIDE];
#define OK(x) do { Step = #x; HRESULT h_ = (x); if (FAILED(h_)) { say("%s: error %08lx\n", #x, h_); return 2; } } while (0)
static ID3DBlob *sh(const char *e, const char *t) { ID3DBlob *b = NULL, *m = NULL; if (FAILED(D3DCompile(HL, strlen(HL), NULL, NULL, NULL, e, t, 0, 0, &b, &m))) say("shader: %s\n", m ? (char *)ID3D10Blob_GetBufferPointer(m) : "?"); return b; }
static void draw(float a)
{
	float m[16], k[4] = { 0.063f, 0.094f, 0.125f, 1 }; D3D11_VIEWPORT vp = { 0, 0, SIDE, SIDE, 0, 1 }; turn(a, m); ID3D11DeviceContext_UpdateSubresource(X, (ID3D11Resource *)Cb, 0, NULL, m, 0, 0);
	ID3D11DeviceContext_OMSetRenderTargets(X, 1, &R, NULL); ID3D11DeviceContext_RSSetViewports(X, 1, &vp); ID3D11DeviceContext_RSSetState(X, Rs); ID3D11DeviceContext_ClearRenderTargetView(X, R, k); ID3D11DeviceContext_IASetPrimitiveTopology(X, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	ID3D11DeviceContext_VSSetShader(X, Vs, NULL, 0); ID3D11DeviceContext_PSSetShader(X, Ps, NULL, 0); ID3D11DeviceContext_VSSetConstantBuffers(X, 0, 1, &Cb); ID3D11DeviceContext_Draw(X, 36, 0);
}
static int frame(float a) { Step = "frame"; draw(a); OK(IDXGISwapChain_Present(S, 0, 0)); return 0; }
int main(int c, char **v)
{
	begin(c, v, "dxdemo.txt"); say("DIRECT3D 11\n"); if (window("Direct3D 11")) return 1;
	DXGI_SWAP_CHAIN_DESC sd = { .BufferDesc = { SIDE, SIDE, { 0, 1 }, DXGI_FORMAT_B8G8R8A8_UNORM }, .SampleDesc = { 1, 0 }, .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT, .BufferCount = 1, .OutputWindow = Win, .Windowed = TRUE }; D3D_FEATURE_LEVEL want[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3 }, got = 0;
	OK(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, want, 4, D3D11_SDK_VERSION, &sd, &S, &D, &got, &X));
	IDXGIDevice *gd; IDXGIAdapter *ad; DXGI_ADAPTER_DESC de; OK(ID3D11Device_QueryInterface(D, &IID_IDXGIDevice, (void **)&gd)); OK(IDXGIDevice_GetAdapter(gd, &ad)); OK(IDXGIAdapter_GetDesc(ad, &de)); char n[MAX_PATH]; GetModuleFileNameA(GetModuleHandleA("d3d11.dll"), n, sizeof n); say("%ls, level %x, %s\n", de.Description, got, n);
	OK(IDXGISwapChain_GetBuffer(S, 0, &IID_ID3D11Texture2D, (void **)&B)); OK(ID3D11Device_CreateRenderTargetView(D, (ID3D11Resource *)B, NULL, &R));
	Step = "compile shaders"; ID3DBlob *a = sh("vs", "vs_4_0"), *b = sh("ps", "ps_4_0"); if (!a || !b) return 2;
	OK(ID3D11Device_CreateVertexShader(D, ID3D10Blob_GetBufferPointer(a), ID3D10Blob_GetBufferSize(a), NULL, &Vs)); OK(ID3D11Device_CreatePixelShader(D, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &Ps));
	D3D11_BUFFER_DESC bd = { 64, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER }; OK(ID3D11Device_CreateBuffer(D, &bd, NULL, &Cb)); D3D11_RASTERIZER_DESC rd = { D3D11_FILL_SOLID, D3D11_CULL_BACK, TRUE, .DepthClipEnable = TRUE }; OK(ID3D11Device_CreateRasterizerState(D, &rd, &Rs));
	Step = "first frame"; draw(0.7f); D3D11_TEXTURE2D_DESC td; ID3D11Texture2D *st; D3D11_MAPPED_SUBRESOURCE mp; ID3D11Texture2D_GetDesc(B, &td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0; OK(ID3D11Device_CreateTexture2D(D, &td, NULL, &st)); ID3D11DeviceContext_CopyResource(X, (ID3D11Resource *)st, (ID3D11Resource *)B); OK(ID3D11DeviceContext_Map(X, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mp)); for (int y = 0; y < SIDE; y++) memcpy(Px + y * SIDE, (char *)mp.pData + y * mp.RowPitch, SIDE * 4); ID3D11DeviceContext_Unmap(X, (ID3D11Resource *)st, 0);
	int bad = check(Px, "dx.bmp", 0); bad |= loop("Direct3D 11", frame); say(bad ? "DIRECT3D: SOMETHING IS WRONG\n" : "DIRECT3D WORKS\n"); return bad ? 3 : 0;
}
