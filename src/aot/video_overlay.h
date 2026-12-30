#pragma once
// NV2A PVIDEO: a YUY2 picture placed over the framebuffer at scanout. The XDK
// movie player shows its frames through it without ever flipping, and its
// StopOverlay waits for the hardware to drop the pending buffer. The register
// page is plain memory here, so the vblank reads it as the scanout would and
// the Direct3D 11 window composes the result. Included by the backend source.

enum {
    PV_BUFFER = 0x700, PV_STOP = 0x704, PV_BASE = 0x900, PV_LIMIT = 0x908,
    PV_OFFSET = 0x920, PV_SIZE_IN = 0x928, PV_POINT_IN = 0x930, PV_DS_DX = 0x938,
    PV_DT_DY = 0x940, PV_POINT_OUT = 0x948, PV_SIZE_OUT = 0x950, PV_FORMAT = 0x958,
    PV_COLOR_KEY = 0xB00
};
#define PV_REG(memory, reg) (*(volatile LONG *)((memory) + 0xFD008000u + (reg)))

static SRWLOCK s_video_lock = SRWLOCK_INIT;
static volatile LONG s_video_seq;       // moves whenever the picture changes
static volatile LONG s_video_on;
static struct {
    uint8_t *pixels;
    size_t room;
    unsigned bank, pitch, iw, ih;       // YUY2 rows
    float dst[4], src[2], step[2];      // output rectangle, input origin, scale
    uint32_t key;
    int keyed;
} s_video;

static int native_video_take(uint8_t *memory, unsigned bank) {
    uint32_t reg[PV_FORMAT / 4 + 2];
    static const uint16_t used[] = {PV_BASE, PV_LIMIT, PV_OFFSET, PV_SIZE_IN, PV_POINT_IN,
                                    PV_DS_DX, PV_DT_DY, PV_POINT_OUT, PV_SIZE_OUT, PV_FORMAT};
    for (unsigned i = 0; i < sizeof(used) / sizeof(*used); ++i)
        reg[used[i] / 4] = (uint32_t)PV_REG(memory, used[i] + bank * 4);
    uint32_t format = reg[PV_FORMAT / 4];
    unsigned pitch = format & 0x1fff;
    unsigned iw = reg[PV_SIZE_IN / 4] & 0x7ff, ih = (reg[PV_SIZE_IN / 4] >> 16) & 0x7ff;
    unsigned ow = reg[PV_SIZE_OUT / 4] & 0xfff, oh = (reg[PV_SIZE_OUT / 4] >> 16) & 0xfff;
    size_t bytes = (size_t)pitch * ih;
    uint64_t physical = (uint64_t)reg[PV_BASE / 4] + reg[PV_OFFSET / 4];
    if (((format >> 16) & 3) != 1 || !iw || !ih || !ow || !oh || (iw & 1) || pitch < iw * 2 ||
        (uint64_t)reg[PV_OFFSET / 4] + bytes > (uint64_t)reg[PV_LIMIT / 4] + 1 ||
        physical + bytes > 0x04000000u) {
        static int said;
        if (!said++)
            fprintf(stderr, "unsupported video overlay: format %08X, %ux%u to %ux%u\n",
                    format, iw, ih, ow, oh);
        return 0;
    }
    if (bytes > s_video.room) {
        uint8_t *grown = (uint8_t *)realloc(s_video.pixels, bytes);
        if (!grown) return 0;
        s_video.pixels = grown;
        s_video.room = bytes;
    }
    // Physical RAM may hold pages the title never committed.
    if (!ReadProcessMemory(GetCurrentProcess(), memory + 0x80000000u + (uint32_t)physical,
                           s_video.pixels, bytes, NULL)) return 0;
    s_video.bank = bank;
    s_video.pitch = pitch;
    s_video.iw = iw;
    s_video.ih = ih;
    s_video.dst[0] = (float)(reg[PV_POINT_OUT / 4] & 0xfff);
    s_video.dst[1] = (float)((reg[PV_POINT_OUT / 4] >> 16) & 0xfff);
    s_video.dst[2] = (float)ow;
    s_video.dst[3] = (float)oh;
    // 12.4 fixed point origins and 12.20 scales.
    s_video.src[0] = (float)(reg[PV_POINT_IN / 4] & 0x7fff) / 16.0f;
    s_video.src[1] = (float)((reg[PV_POINT_IN / 4] >> 17) << 1) / 16.0f;
    s_video.step[0] = (float)reg[PV_DS_DX / 4] / 1048576.0f;
    s_video.step[1] = (float)reg[PV_DT_DY / 4] / 1048576.0f;
    s_video.keyed = (format >> 20) & 1;
    s_video.key = (uint32_t)PV_REG(memory, PV_COLOR_KEY) & 0xffffff;
    return 1;
}

// Called by the guest clock at every vblank, before the title's own handler.
void native_video_vblank(void) {
    uint8_t *memory = (uint8_t *)xbox_GetMemoryOffset();
    // A buffer submitted after this read keeps its bit until the next vblank.
    LONG pending = PV_REG(memory, PV_BUFFER) & 0x11;
    int stop = PV_REG(memory, PV_STOP) & 1;
    if (!pending && !s_video_on) return;
    AcquireSRWLockExclusive(&s_video_lock);
    int on = s_video_on, changed = 0;
    if (stop || (on && PV_REG(memory, PV_SIZE_IN + s_video.bank * 4) == -1)) {
        changed = on;
        on = 0;
    }
    for (unsigned bank = 0; !stop && bank < 2; ++bank)
        if ((pending & (1 << (bank * 4))) && native_video_take(memory, bank))
            on = changed = 1;
    if (pending) InterlockedAnd(&PV_REG(memory, PV_BUFFER), ~pending);
    s_video_on = on;
    if (changed) InterlockedIncrement(&s_video_seq);
    ReleaseSRWLockExclusive(&s_video_lock);
}

static const char s_video_ps_src[] =
    "cbuffer V : register(b0) {\n"
    "    float4 place, crop, frame, dst, src, step, key;\n"
    "};\n"
    "Texture2D<float4> yuy : register(t0);\n"
    "Texture2D<float4> under : register(t1);\n"
    "float luma(int2 p) {\n"
    "    p = clamp(p, 0, int2(key.zw) - 1);\n"
    "    float4 c = yuy.Load(int3(p.x >> 1, p.y, 0));\n"
    "    return (p.x & 1) ? c.b : c.r;\n"
    "}\n"
    "float2 chroma(int2 p) {\n"
    "    p = clamp(p, 0, int2(int(key.z) >> 1, key.w) - 1);\n"
    "    return yuy.Load(int3(p, 0)).ga;\n"
    "}\n"
    "float4 main(float4 at : SV_Position) : SV_Target {\n"
    "    float2 t = (at.xy - place.xy) / place.zw * crop.xy + crop.zw;\n"
    "    float2 p = (t * frame.xy - float2(frame.z, 0)) * src.zw - dst.xy;\n"
    "    if (any(p < 0) || any(p >= dst.zw)) discard;\n"
    "    if (key.x >= 0) {\n"
    "        uint k = (uint)key.x;\n"
    "        float3 want = float3((k >> 16) & 255, (k >> 8) & 255, k & 255) / 255.0;\n"
    "        float3 have = under.Load(int3(int2(t * frame.xy), 0)).rgb;\n"
    "        if (any(abs(have - want) > 0.002)) discard;\n"
    "    }\n"
    "    float2 s = max(src.xy + (p - 0.5) * step.xy, 0);\n"
    "    int2 i = int2(s); float2 f = s - i;\n"
    "    float y = lerp(lerp(luma(i), luma(i + int2(1, 0)), f.x),\n"
    "                   lerp(luma(i + int2(0, 1)), luma(i + int2(1, 1)), f.x), f.y);\n"
    "    float2 h = float2(s.x * 0.5, s.y);\n"
    "    i = int2(h); f = h - i;\n"
    "    float2 c = lerp(lerp(chroma(i), chroma(i + int2(1, 0)), f.x),\n"
    "                    lerp(chroma(i + int2(0, 1)), chroma(i + int2(1, 1)), f.x), f.y);\n"
    "    y = (y * 255.0 - 16.0) * 298.0; c = c * 255.0 - 128.0;\n"
    "    return float4(saturate(float3(y + 409.0 * c.y, y - 100.0 * c.x - 208.0 * c.y,\n"
    "                                  y + 516.0 * c.x) / 65280.0), 1);\n"
    "}\n";

static ID3D11PixelShader *s_video_ps;
static ID3D11Buffer *s_video_cb;
static ID3D11Texture2D *s_video_tex;
static ID3D11ShaderResourceView *s_video_srv;
static UINT s_video_w, s_video_h;
static LONG s_video_shown;              // the picture on screen
static double s_video_flip_ms;          // the title's last own flip
static struct { float place[4], crop[4], frame[4], dst[4], src[4], step[4], key[4]; } s_video_map;

static int native_video_shown(void) { return s_video_on; }

// The scaling blit's geometry: from a window pixel to the guest's display.
static void native_video_place(const RenderTarget *rt, struct nv2a_rect r, struct nv2a_crop c,
                               UINT cw, UINT ch) {
    uint32_t pitch, mw = 0, mh = 0;
    xbox_GetDisplayMode(&pitch, &mw, &mh);
    if (!mw || !mh) mw = cw, mh = ch;
    float place[4] = {(float)r.x, (float)r.y, (float)r.w, (float)r.h};
    float crop[4] = {c.u_scale, c.v_scale, c.u_off, c.v_off};
    memcpy(s_video_map.place, place, sizeof place);
    memcpy(s_video_map.crop, crop, sizeof crop);
    s_video_map.frame[0] = (float)rt->hw;
    s_video_map.frame[1] = (float)rt->hh;
    s_video_map.frame[2] = (float)(rt->pad * rt->n);
    s_video_map.src[2] = (float)mw / (float)(cw * rt->n);
    s_video_map.src[3] = (float)mh / (float)(ch * rt->n);
}

static int native_video_upload(void) {
    if (!s_video_tex || s_video_w != s_video.iw || s_video_h != s_video.ih) {
        D3D11_TEXTURE2D_DESC d = {0};
        if (s_video_srv) ID3D11ShaderResourceView_Release(s_video_srv);
        if (s_video_tex) ID3D11Texture2D_Release(s_video_tex);
        s_video_srv = NULL;
        s_video_tex = NULL;
        d.Width = s_video.iw / 2;
        d.Height = s_video.ih;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, NULL, &s_video_tex))) return 0;
        if (FAILED(ID3D11Device_CreateShaderResourceView(
                s_dev, (ID3D11Resource *)s_video_tex, NULL, &s_video_srv))) {
            ID3D11Texture2D_Release(s_video_tex);
            s_video_tex = NULL;
            return 0;
        }
        s_video_w = s_video.iw;
        s_video_h = s_video.ih;
    }
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_video_tex, 0, NULL,
                                          s_video.pixels, s_video.pitch, 0);
    return 1;
}

static int native_video_init(void) {
    static int tried;
    ID3DBlob *code = NULL;
    if (tried++) return s_video_ps && s_video_cb;
    if (!compile("native_video_ps", s_video_ps_src, "ps_5_0", &code)) return 0;
    ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(code),
                                   ID3D10Blob_GetBufferSize(code), NULL, &s_video_ps);
    ID3D10Blob_Release(code);
    s_video_cb = make_buffer(sizeof s_video_map, D3D11_BIND_CONSTANT_BUFFER);
    if (!s_video_ps || !s_video_cb) fprintf(stderr, "video overlay pipeline failed\n");
    return s_video_ps && s_video_cb;
}

// Over the frame just blitted to the back buffer.
static void native_video_draw(ID3D11ShaderResourceView *under) {
    D3D11_VIEWPORT vp = {0.0f, 0.0f, (float)s_back_w, (float)s_back_h, 0.0f, 1.0f};
    ID3D11ShaderResourceView *views[2], *none[2] = {NULL, NULL};
    D3D11_MAPPED_SUBRESOURCE m;
    LONG drawn = s_video_shown;
    AcquireSRWLockShared(&s_video_lock);
    s_video_shown = s_video_seq;
    int ready = s_video_on && s_back_rtv && native_video_init() &&
                (s_video_tex && drawn == s_video_shown || native_video_upload());
    memcpy(s_video_map.dst, s_video.dst, sizeof s_video.dst);
    memcpy(s_video_map.src, s_video.src, sizeof s_video.src);
    memcpy(s_video_map.step, s_video.step, sizeof s_video.step);
    s_video_map.key[0] = s_video.keyed ? (float)s_video.key : -1.0f;
    s_video_map.key[2] = (float)s_video.iw;
    s_video_map.key[3] = (float)s_video.ih;
    ReleaseSRWLockShared(&s_video_lock);
    if (!ready || FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_video_cb, 0,
                                                 D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memcpy(m.pData, &s_video_map, sizeof s_video_map);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_video_cb, 0);
    views[0] = s_video_srv;
    views[1] = under;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_back_rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(s_ctx, s_rs[0][0]);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, NULL, NULL, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_ds_off, 0);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_blit_vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 0, 1, &s_blit_cb);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_video_ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 0, 1, &s_video_cb);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 2, views);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 2, none);
    s_sc_init = 0;                      // bound behind the draw path's shadow
}

// At the title's own flip, once its frame is in the back buffer.
static void native_video_flip(void) {
    s_video_flip_ms = d3d11_host_now_ms();
    if (!s_video_on) {
        s_video_shown = s_video_seq;
    } else if (s_back && s_drawn && s_drawn->tex) {
        native_video_draw(s_drawn->srv);
        s_dump_rt = 0;                  // captures show the picture too
    }
}

// Between flips: a title may play a whole movie without one. A title that
// keeps flipping shows the picture itself.
static void native_video_idle(void) {
    static unsigned shown;
    const struct nv2a_host_opts *eo = nv2a_host_opts();
    static const float black[4] = {0, 0, 0, 1};
    if (s_video_seq == s_video_shown || d3d11_host_now_ms() - s_video_flip_ms < 50.0) return;
    if (!init() || !blit_init()) return;
    d3d11_host_pump();
    present_resize();
    if (!s_back) return;
    nv2a_occ_pause(&s_occ);
    if (!s_back_rtv)
        ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_back, NULL, &s_back_rtv);
    ID3D11ShaderResourceView *under = NULL;
    if (s_drawn && s_drawn->tex) {
        present_blit(s_drawn, eo->present_filter, eo->overscan,
                     eo->present_surface == NV2A_PRESENT_SURFACE_INTERNAL);
        under = s_drawn->srv;
    } else if (s_back_rtv) {
        // No frame yet: the display itself, black.
        RenderTarget display = {0};
        struct nv2a_crop whole = {0};
        struct nv2a_rect r;
        uint32_t pitch, w = 0, h = 0;
        xbox_GetDisplayMode(&pitch, &w, &h);
        if (!w || !h) w = 640, h = 480;
        display.hw = w;
        display.hh = h;
        display.n = 1;
        whole.u_scale = whole.v_scale = 1.0f;
        nv2a_present_rect(w, h, s_back_w, s_back_h, eo->present_filter, &r);
        ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_back_rtv, black);
        native_video_place(&display, r, whole, w, h);
    }
    native_video_draw(under);
    const char *prefix = recomp_env(RENV_D3D11_DUMP);
    if (prefix && shown++ % 30 == 0) {
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%svideo_%04u%s", prefix, shown / 30, img_dump_ext());
        dump_texture(s_back, path);
    }
    d3d11_host_present_begin();
    IDXGISwapChain_Present(s_swap, (UINT)nv2a_host_vsync((int)s_sync_interval), 0);
    d3d11_host_present_end();
    s_state_gen++;                      // the next draw rebinds everything
    nv2a_occ_resume(&s_occ);
}
