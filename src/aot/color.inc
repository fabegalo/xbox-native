// Compiled inside the executor so the fast path can inspect the complete
// combiner and the already-clipped vertices. Reject any other state.
static int submit_color_triangles(void)
{
    static int enabled = -1;
    if (enabled < 0) enabled = getenv("XBOX_NATIVE_D3D11") != NULL;
    if (!enabled) return 0;
    const Nv2aCombiner *r = &s_gpu.rc;
    int textured = r->stage_program == 1 && r->color_icw[0] == 0x04080000 &&
                   r->alpha_icw[0] == 0x14180000;
    int diffuse = !r->stage_program && r->color_icw[0] == 0x04200000 &&
                  r->alpha_icw[0] == 0x14200000;
    if (!s_xfq[0].t.use_rc || !(textured || diffuse) || r->control != 1 ||
        r->color_ocw[0] != 0xC00 || r->alpha_ocw[0] != 0xC00 ||
        r->final0 != 0xC || r->final1 != 0x1C80)
        return 0;
    Nv2aRenderState rs;
    current_render_state(&rs);
    if (s_swz_on || s_xfq[0].t.bpp != 4 || s_gpu.clip_x || s_gpu.clip_y ||
        !s_gpu.clip_w || !s_gpu.clip_h || s_gpu.clip_w > NV_ZBUF_W || s_gpu.clip_h > NV_ZBUF_H ||
        rs.depth_test_enable || rs.depth_write || rs.stencil_enable ||
        rs.alpha_test_enable || s_gpu.zpass_enable || (rs.color_mask & 0x01010101) != 0x01010101 ||
        (rs.blend_enable && (rs.blend_src != 0x302 || rs.blend_dst != 0x303 || rs.blend_eq != 0x8006)))
        return 0;

    XboxRasterTexture texture = {0};
    if (textured) {
        static uint32_t pixels[512 * 512];
        const Texture *t = &s_gpu.texs[0];
        int linear, aniso;
        tex_filter_config(&linear, &aniso);
        if (aniso || !t->valid || t->cube || !t->width || !t->height ||
            t->width > 512 || t->height > 512 || (t->color != 0x0E && t->color != 0x06) ||
            t->addr_u < 1 || t->addr_u > 3 || t->addr_v < 1 || t->addr_v > 3)
            return 0;
        // The same guest pages may have just been used as a render target.
        xbox_raster_sync();
        for (unsigned y = 0; y < t->height; ++y)
            for (unsigned x = 0; x < t->width; ++x)
                if (!sample_tex(t, 0, x, y, &pixels[y * t->width + x])) return 0;
        unsigned min_filter = (t->filter >> 16) & 255;
        texture = (XboxRasterTexture){pixels, t->width, t->height, t->addr_u, t->addr_v,
            linear || ((t->filter >> 24) & 15) == 2 || min_filter == 2 || min_filter == 4 ||
            min_filter == 6};
    }

    static XboxRasterVertex vertices[3 * XF_QUEUE_MAX];
    for (int i = 0; i < s_xfq_n; i++) {
        for (int j = 0; j < 3; j++) {
            const Nv2aVshOutput *v = &s_xfq[i].v[j];
            XboxRasterVertex *out = &vertices[3 * i + j];
            float w = v->pos[3];
            out->pos[0] = (2.0f * v->pos[0] / s_gpu.clip_w - 1.0f) * w;
            out->pos[1] = (1.0f - 2.0f * v->pos[1] / s_gpu.clip_h) * w;
            out->pos[2] = 0;
            out->pos[3] = w;
            if (textured) {
                out->uvq[0] = v->tex[0][0];
                out->uvq[1] = v->tex[0][1];
                out->uvq[2] = v->tex[0][3];
            }
            memcpy(out->color, v->d0, sizeof(out->color));
        }
    }
    return xbox_raster_draw(s_surface, s_gpu.clip_w, s_gpu.clip_h, s_gpu.pitch,
                            vertices, s_xfq_n * 3, rs.blend_enable, textured ? &texture : NULL);
}
