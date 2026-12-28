// D3D11 acceleration for screen-space, diffuse and texture-modulated NV2A triangles.
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "raster.h"

enum { MAX_VERTICES = 3 * 2048 };

static struct {
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps, *modulate;
    ID3D11SamplerState *samplers[2][3][3];
    ID3D11InputLayout *layout;
    ID3D11Buffer *vertices;
    ID3D11BlendState *blend;
    ID3D11RasterizerState *raster;
    ID3D11Texture2D *color, *staging;
    ID3D11RenderTargetView *view;
    unsigned width, height, pitch;
    uint8_t *dirty;
    unsigned draws, copies;
    int ready;
} gpu;

static const char shader[] =
    "struct V { float4 p:SV_POSITION; float4 c:COLOR; float3 uvq:TEXCOORD; };"
    "V vs(float4 p:POSITION,float4 c:COLOR,float3 t:TEXCOORD){ V o; o.p=p; o.c=c; o.uvq=t; return o; }"
    "float4 ps(V v):SV_TARGET { return round(saturate(v.c)*255.0)/255.0; }"
    "Texture2D tex; SamplerState samp;"
    "float4 shade(V v):SV_TARGET { float2 uv=v.uvq.xy/(v.uvq.z==0 ? 1 : v.uvq.z);"
    "return round(saturate(v.c*tex.SampleLevel(samp,uv,0))*255.0)/255.0; }";

static ID3DBlob *compile(const char *entry, const char *profile) {
    ID3DBlob *blob = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(shader, sizeof(shader) - 1, NULL, NULL, NULL, entry,
                            profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors);
    if (errors) {
        fprintf(stderr, "[NVHOST] %s\n", (char *)ID3D10Blob_GetBufferPointer(errors));
        ID3D10Blob_Release(errors);
    }
    return SUCCEEDED(hr) ? blob : NULL;
}

static int initialize(void) {
    if (!getenv("XBOX_NATIVE_D3D11")) return 0;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0,
        &level, 1, D3D11_SDK_VERSION, &gpu.device, NULL, &gpu.context);
    if (FAILED(hr)) return 0;

    D3D11_INPUT_ELEMENT_DESC fields[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3DBlob *vs = compile("vs", "vs_5_0");
    if (!vs) return 0;
    hr = ID3D11Device_CreateVertexShader(gpu.device, ID3D10Blob_GetBufferPointer(vs),
        ID3D10Blob_GetBufferSize(vs), NULL, &gpu.vs);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreateInputLayout(gpu.device, fields, 3,
            ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs), &gpu.layout);
    ID3D10Blob_Release(vs);
    if (FAILED(hr)) return 0;
    ID3DBlob *ps = compile("ps", "ps_5_0");
    if (!ps) return 0;
    hr = ID3D11Device_CreatePixelShader(gpu.device, ID3D10Blob_GetBufferPointer(ps),
        ID3D10Blob_GetBufferSize(ps), NULL, &gpu.ps);
    ID3D10Blob_Release(ps);
    if (FAILED(hr)) return 0;
    ps = compile("shade", "ps_5_0");
    if (!ps) return 0;
    hr = ID3D11Device_CreatePixelShader(gpu.device, ID3D10Blob_GetBufferPointer(ps),
        ID3D10Blob_GetBufferSize(ps), NULL, &gpu.modulate);
    ID3D10Blob_Release(ps);
    if (FAILED(hr)) return 0;
    D3D11_BUFFER_DESC vb = {0};
    vb.ByteWidth = sizeof(XboxRasterVertex) * MAX_VERTICES;
    vb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vb.Usage = D3D11_USAGE_DYNAMIC;
    vb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(ID3D11Device_CreateBuffer(gpu.device, &vb, NULL, &gpu.vertices))) return 0;
    D3D11_BLEND_DESC bd = {0};
    D3D11_RENDER_TARGET_BLEND_DESC *rt = &bd.RenderTarget[0];
    rt->BlendEnable = TRUE;
    rt->SrcBlend = rt->SrcBlendAlpha = D3D11_BLEND_SRC_ALPHA;
    rt->DestBlend = rt->DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    rt->BlendOp = rt->BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt->RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(ID3D11Device_CreateBlendState(gpu.device, &bd, &gpu.blend))) return 0;
    D3D11_RASTERIZER_DESC rd = {0};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(ID3D11Device_CreateRasterizerState(gpu.device, &rd, &gpu.raster))) return 0;
    UINT stride = sizeof(XboxRasterVertex), offset = 0;
    ID3D11DeviceContext *ctx = gpu.context;
    ID3D11DeviceContext_RSSetState(ctx, gpu.raster);
    ID3D11DeviceContext_IASetInputLayout(ctx, gpu.layout);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &gpu.vertices, &stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, gpu.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, gpu.ps, NULL, 0);
    fprintf(stderr, "[NVHOST] D3D11 hardware rasterizer ready\n");
    return 1;
}

static int target(unsigned width, unsigned height) {
    if (gpu.width == width && gpu.height == height) return 1;
    ID3D11DeviceContext_OMSetRenderTargets(gpu.context, 0, NULL, NULL);
    if (gpu.view) ID3D11RenderTargetView_Release(gpu.view);
    if (gpu.color) ID3D11Texture2D_Release(gpu.color);
    if (gpu.staging) ID3D11Texture2D_Release(gpu.staging);
    gpu.view = NULL;
    gpu.color = gpu.staging = NULL;
    gpu.width = gpu.height = 0;
    D3D11_TEXTURE2D_DESC d = {0};
    d.Width = width;
    d.Height = height;
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(ID3D11Device_CreateTexture2D(gpu.device, &d, NULL, &gpu.color))) return 0;
    if (FAILED(ID3D11Device_CreateRenderTargetView(gpu.device, (ID3D11Resource *)gpu.color,
                                                    NULL, &gpu.view))) return 0;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.Usage = D3D11_USAGE_STAGING;
    if (FAILED(ID3D11Device_CreateTexture2D(gpu.device, &d, NULL, &gpu.staging))) return 0;
    D3D11_VIEWPORT viewport = {0, 0, (FLOAT)width, (FLOAT)height, 0, 1};
    ID3D11DeviceContext_RSSetViewports(gpu.context, 1, &viewport);
    gpu.width = width;
    gpu.height = height;
    return 1;
}

void xbox_raster_sync(void) {
    if (!gpu.dirty) return;
    ID3D11DeviceContext *ctx = gpu.context;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)gpu.staging, (ID3D11Resource *)gpu.color);
    D3D11_MAPPED_SUBRESOURCE map;
    HRESULT hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)gpu.staging, 0,
                                        D3D11_MAP_READ, 0, &map);
    if (FAILED(hr)) {
        fprintf(stderr, "[NVHOST] surface readback failed %08lX\n", (unsigned long)hr);
        ExitProcess(34);
    }
    for (unsigned y = 0; y < gpu.height; y++)
        memcpy(gpu.dirty + y * gpu.pitch, (uint8_t *)map.pData + y * map.RowPitch, gpu.width * 4);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)gpu.staging, 0);
    gpu.dirty = NULL;
    if (++gpu.copies == 8)
        fprintf(stderr, "[NVHOST] %u GPU draws, %u surface readbacks\n", gpu.draws, gpu.copies);
}

static int bind_texture(const XboxRasterTexture *texture) {
    ID3D11DeviceContext *ctx = gpu.context;
    if (!texture) {
        ID3D11DeviceContext_PSSetShader(ctx, gpu.ps, NULL, 0);
        return 1;
    }
    if (texture->u < 1 || texture->u > 3 || texture->v < 1 || texture->v > 3) return 0;
    ID3D11SamplerState **sampler = &gpu.samplers[!!texture->linear][texture->u-1][texture->v-1];
    if (!*sampler) {
        D3D11_SAMPLER_DESC sd = {0};
        sd.Filter = texture->linear ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = (D3D11_TEXTURE_ADDRESS_MODE)texture->u;
        sd.AddressV = (D3D11_TEXTURE_ADDRESS_MODE)texture->v;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MaxAnisotropy = 1;
        if (FAILED(ID3D11Device_CreateSamplerState(gpu.device, &sd, sampler))) return 0;
    }
    D3D11_TEXTURE2D_DESC d = {0};
    d.Width = texture->width;
    d.Height = texture->height;
    d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    D3D11_SUBRESOURCE_DATA data = {texture->pixels, texture->width * 4, 0};
    ID3D11Texture2D *image = NULL;
    ID3D11ShaderResourceView *view = NULL;
    if (FAILED(ID3D11Device_CreateTexture2D(gpu.device, &d, &data, &image))) return 0;
    HRESULT hr = ID3D11Device_CreateShaderResourceView(gpu.device, (ID3D11Resource *)image, NULL, &view);
    ID3D11Texture2D_Release(image);
    if (FAILED(hr)) return 0;
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &view);
    ID3D11ShaderResourceView_Release(view);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, sampler);
    ID3D11DeviceContext_PSSetShader(ctx, gpu.modulate, NULL, 0);
    return 1;
}

int xbox_raster_draw(uint8_t *dst, unsigned width, unsigned height, unsigned pitch,
                     const XboxRasterVertex *vertices, unsigned count, int blend,
                     const XboxRasterTexture *texture) {
    if (!gpu.ready) gpu.ready = initialize() ? 1 : -1;
    if (gpu.ready < 0 || !count || count > MAX_VERTICES || pitch < width * 4) return 0;
    if (gpu.dirty != dst || gpu.pitch != pitch || gpu.width != width || gpu.height != height)
        xbox_raster_sync();
    if (!target(width, height) || !bind_texture(texture)) return 0;
    ID3D11DeviceContext *ctx = gpu.context;
    D3D11_MAPPED_SUBRESOURCE map;
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)gpu.vertices,
                                       0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return 0;
    memcpy(map.pData, vertices, count * sizeof(*vertices));
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)gpu.vertices, 0);
    if (!gpu.dirty) {
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)gpu.color, 0,
                                              NULL, dst, pitch, 0);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &gpu.view, NULL);
        gpu.dirty = dst;
        gpu.pitch = pitch;
    }
    ID3D11DeviceContext_OMSetBlendState(ctx, blend ? gpu.blend : NULL, NULL, ~0u);
    ID3D11DeviceContext_Draw(ctx, count, 0);
    gpu.draws++;
    return 1;
}
