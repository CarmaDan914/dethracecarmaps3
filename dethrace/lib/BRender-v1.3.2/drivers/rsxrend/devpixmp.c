/*
 * Device pixelmap methods
 *
 * TODO:
 * - Cleanup dangling pointers when a back/depth buffer is destroyed.
 */

#include <rsx/rsx.h>
#include <rsx/mm.h>
#include "brassert.h"
#include "drv.h"
#include <string.h>
#include <malloc.h>
#include <stdint.h>
#include <stdlib.h>

/*
 * Default dispatch table for device (defined at end of file)
 */
static const struct br_device_pixelmap_dispatch devicePixelmapDispatch;

static br_error custom_query(br_value* pvalue, void** extra, br_size_t* pextra_size, void* block, struct br_tv_template_entry* tep) {
    const br_device_pixelmap* self = block;

    if (tep->token == BRT_OPENGL_TEXTURE_U32) {
        if (self->use_type == BRT_OFFSCREEN)
            pvalue->u32 = self->asBack.glTex;
        else if (self->use_type == BRT_DEPTH)
            pvalue->u32 = self->asDepth.glDepth;
        else
            pvalue->u32 = 0;

        return BRE_OK;
    }

    return BRE_UNKNOWN;
}

static const br_tv_custom custom = {
    .query = custom_query,
    .set = NULL,
    .extra_size = NULL,
};

/*
 * Device pixelmap info. template
 */
#define F(f) offsetof(struct br_device_pixelmap, f)
static struct br_tv_template_entry devicePixelmapTemplateEntries[] = {
    { BRT(WIDTH_I32), F(pm_width), BRTV_QUERY | BRTV_ALL, BRTV_CONV_I32_U16, 0 },
    { BRT(HEIGHT_I32), F(pm_height), BRTV_QUERY | BRTV_ALL, BRTV_CONV_I32_U16, 0 },
    { BRT(PIXEL_TYPE_U8), F(pm_type), BRTV_QUERY | BRTV_ALL, BRTV_CONV_I32_U8, 0 },
    { BRT(OUTPUT_FACILITY_O), F(output_facility), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { BRT(FACILITY_O), F(output_facility), BRTV_QUERY, BRTV_CONV_COPY, 0 },
    { BRT(IDENTIFIER_CSTR), F(pm_identifier), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { BRT(MSAA_SAMPLES_I32), F(msaa_samples), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { DEV(OPENGL_TEXTURE_U32), 0, BRTV_QUERY | BRTV_ALL, BRTV_CONV_CUSTOM, (br_uintptr_t)&custom },
};
#undef F

/*
 * (Re)create the renderbuffers and attach them to the framebuffer.
 */
static br_error recreate_renderbuffers(br_device_pixelmap* self) {
    if (!self->pm_width || !self->pm_height) return BRE_FAIL;
    if (self->use_type == BRT_OFFSCREEN) {
        rsxkit_target *t = rsxkit_target_create(self->pm_width, self->pm_height);
        if (!t) return BRE_FAIL;
        if (self->asBack.rsx_target) rsxkit_target_destroy(self->asBack.rsx_target);
        self->asBack.rsx_target = t;
    } else if (self->use_type == BRT_DEPTH) {
        rsxkit_depth *d = rsxkit_depth_create(self->pm_width, self->pm_height);
        if (!d) return BRE_FAIL;
        if (self->asDepth.rsx_depth)
            rsxkit_depth_destroy(self->asDepth.rsx_depth);
        self->asDepth.rsx_depth = d;
    } else return BRE_UNSUPPORTED;
    return BRE_OK;
}

/* P31: retain one immutable dashboard layer in the existing upload ring.
 * Each submission updates its fence before the slot can be recycled. */
static struct {
    br_device_pixelmap *owner, *capture;
    const void *image;
    int x, y;
    uint32_t w, h, slot;
    rsxkit_draw draw;
} p31;
void RSXCockpitInvalidate(void) {
    memset(&p31, 0, sizeof(p31));
}

static br_error release_rsx_hud(br_device_pixelmap* self) {

    if (self->use_type != BRT_OFFSCREEN ||
        self->sub_pixelmap)
        return BRE_OK;

    if (p31.owner == self || p31.capture == self) RSXCockpitInvalidate();
    if (self->asBack.rsx_hud_mem) {

        if (rsxkit_unmap_main(self->asBack.rsx_hud_mem)
            != RSXKIT_OK) {
            BrLogPrintf("RSXREND: HUD unmap failed\n");
            return BRE_FAIL;
        }

        free(self->asBack.rsx_hud_mem);

        self->asBack.rsx_hud_mem = NULL;
    }

    self->asBack.rsx_hud_offset = 0;
    self->asBack.rsx_hud_size = 0;
    self->asBack.rsx_hud_pitch = 0;
    self->asBack.rsx_hud_vb_offset = 0;
    memset(self->asBack.rsx_hud_fence, 0, sizeof(self->asBack.rsx_hud_fence));
    self->asBack.rsx_hud_slot = 0;

    if (self->asBack.lockedPixels) {
        BrMemFree(self->asBack.lockedPixels);
        self->asBack.lockedPixels = NULL;
    }

    self->pm_pixels = NULL;
    self->asBack.locked = 0;
    self->asBack.possiblyDirty = 0;

    return BRE_OK;
}

static void delete_gl_resources(br_device_pixelmap* self) {
    if (self->use_type == BRT_DEPTH) {
        if (self->asDepth.backbuffer) {
            self->asDepth.backbuffer->asBack.depthbuffer = NULL;
            self->asDepth.backbuffer = NULL;
        }
        rsxkit_depth_destroy(self->asDepth.rsx_depth);
        self->asDepth.rsx_depth = NULL;
    } else if (self->use_type == BRT_OFFSCREEN) {
        if (self->asBack.depthbuffer) {
            self->asBack.depthbuffer->asDepth.backbuffer = NULL;
            self->asBack.depthbuffer = NULL;
        }
        rsxkit_target_destroy(self->asBack.rsx_target);
        self->asBack.rsx_target = NULL;
    }
}

static void finalize_rsx_pixelmap(br_device_pixelmap* self) {

    if (release_rsx_hud(self) != BRE_OK) {
        BrLogPrintf("RSXREND: Pixelmap release failed\n");
        return;
    }

    delete_gl_resources(self);

    if (self->screen &&
        self->screen->asFront.num_refs > 0)
        --self->screen->asFront.num_refs;

    BrResFreeNoCallback(self);
}

void BR_CMETHOD_DECL(br_device_pixelmap_gl, free)(
    br_object* _self) {

    br_device_pixelmap* self =
        (br_device_pixelmap*)_self;

    if (self->sub_pixelmap) {

        br_device_pixelmap* owner = self->rsx_owner;

        BrResFreeNoCallback(self);

        if (owner && owner->rsx_sub_refs > 0) {

            --owner->rsx_sub_refs;

            if (owner->rsx_sub_refs == 0 &&
                owner->rsx_pending_free)
                finalize_rsx_pixelmap(owner);
        }

        return;
    }

    ObjectContainerRemove(
        self->output_facility,
        (br_object*)self
    );

    self->rsx_pending_free = BR_TRUE;

    if (self->rsx_sub_refs != 0)
        return;

    finalize_rsx_pixelmap(self);
}

const char* BR_CMETHOD_DECL(br_device_pixelmap_gl, identifier)(br_object* self) {
    return ((br_device_pixelmap*)self)->pm_identifier;
}

br_token BR_CMETHOD_DECL(br_device_pixelmap_gl, type)(br_object* self) {
    (void)self;
    return BRT_DEVICE_PIXELMAP;
}

br_boolean BR_CMETHOD_DECL(br_device_pixelmap_gl, isType)(br_object* self, br_token t) {
    (void)self;
    return (t == BRT_DEVICE_PIXELMAP) || (t == BRT_OBJECT);
}

br_device* BR_CMETHOD_DECL(br_device_pixelmap_gl, device)(br_object* self) {
    (void)self;
    return ((br_device_pixelmap*)self)->device;
}

br_size_t BR_CMETHOD_DECL(br_device_pixelmap_gl, space)(br_object* self) {
    (void)self;
    return sizeof(br_device_pixelmap);
}

struct br_tv_template* BR_CMETHOD_DECL(br_device_pixelmap_gl, templateQuery)(br_object* _self) {
    br_device_pixelmap* self = (br_device_pixelmap*)_self;

    if (self->device->templates.devicePixelmapTemplate == NULL)
        self->device->templates.devicePixelmapTemplate = BrTVTemplateAllocate(self->device, devicePixelmapTemplateEntries,
            BR_ASIZE(devicePixelmapTemplateEntries));

    return self->device->templates.devicePixelmapTemplate;
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, resize)(
    br_device_pixelmap* self,
    br_int_32 width,
    br_int_32 height) {

    if (width <= 0 || height <= 0 ||
        width > 4096 || height > 4096)
        return BRE_FAIL;

    if (self->sub_pixelmap ||
        self->rsx_sub_refs ||
        self->rsx_pending_free)
        return BRE_UNSUPPORTED;

    if (width == self->pm_width &&
        height == self->pm_height)
        return BRE_OK;

    if (self->use_type == BRT_OFFSCREEN) {

        if (self->asBack.locked ||
            self->asBack.depthbuffer ||
            self->asBack.possiblyDirty)
            return BRE_UNSUPPORTED;

    } else if (self->use_type == BRT_DEPTH) {

        if (self->asDepth.backbuffer)
            return BRE_UNSUPPORTED;

    } else {
        return BRE_UNSUPPORTED;
    }

    if (self->pm_type != BR_PMT_RGB_565 &&
        self->pm_type != BR_PMT_DEPTH_16)
        return BRE_UNSUPPORTED;

    if (release_rsx_hud(self) != BRE_OK)
        return BRE_FAIL;

    br_uint_16 old_width = self->pm_width;
    br_uint_16 old_height = self->pm_height;

    self->pm_width = width;
    self->pm_height = height;

    br_error err = recreate_renderbuffers(self);

    if (err != BRE_OK) {
        self->pm_width = old_width;
        self->pm_height = old_height;
        return err;
    }

    self->pm_row_bytes = width * 2;

    return BRE_OK;
}

/*
 * Structure used to unpack the 'match' tokens/values
 */
struct pixelmapMatchTokens {
    br_int_32 width;
    br_int_32 height;
    br_int_32 pixel_bits;
    br_uint_8 type;
    br_token use_type;
    br_int_32 msaa_samples;
};

#define F(f) offsetof(struct pixelmapMatchTokens, f)
static struct br_tv_template_entry pixelmapMatchTemplateEntries[] = {
    { BRT_WIDTH_I32, NULL, F(width), BRTV_SET, BRTV_CONV_COPY },
    { BRT_HEIGHT_I32, NULL, F(height), BRTV_SET, BRTV_CONV_COPY },
    { BRT_PIXEL_BITS_I32, NULL, F(pixel_bits), BRTV_SET, BRTV_CONV_COPY },
    { BRT_PIXEL_TYPE_U8, NULL, F(type), BRTV_SET, BRTV_CONV_COPY },
    { BRT_USE_T, NULL, F(use_type), BRTV_SET, BRTV_CONV_COPY },
    { BRT_MSAA_SAMPLES_I32, NULL, F(msaa_samples), BRTV_SET, BRTV_CONV_COPY },
};
#undef F

br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, match)(br_device_pixelmap* self, br_device_pixelmap** newpm, br_token_value* tv) {
    br_int_32 count;
    br_error err;
    br_device_pixelmap* pm;
    const char* typestring;
    GLint gl_internal_format;
    GLenum gl_format, gl_type;
    GLsizeiptr gl_elem_bytes;
    HVIDEO hVideo;
    struct pixelmapMatchTokens mt = {
        .width = self->pm_width,
        .height = self->pm_height,
        .pixel_bits = -1,
        .type = BR_PMT_MAX,
        .use_type = BRT_NONE,
        .msaa_samples = 0,
    };
    char tmp[80];

    hVideo = &self->screen->asFront.video;

    if (self->device->templates.pixelmapMatchTemplate == NULL) {
        self->device->templates.pixelmapMatchTemplate = BrTVTemplateAllocate(self->device, pixelmapMatchTemplateEntries,
            BR_ASIZE(pixelmapMatchTemplateEntries));
    }

    err = BrTokenValueSetMany(&mt, &count, NULL, tv, self->device->templates.pixelmapMatchTemplate);
    if (err != BRE_OK)
        return err;

    if (mt.use_type == BRT_NO_RENDER)
        mt.use_type = BRT_OFFSCREEN;

    switch (mt.use_type) {
    case BRT_OFFSCREEN:
        typestring = "Backbuffer";
        break;
    case BRT_DEPTH:
        typestring = "Depth";

        /*
         * Depth buffers must be matched with the backbuffer.
         */
        if (self->use_type != BRT_OFFSCREEN)
            return BRE_UNSUPPORTED;

        /*
         * Can't have >1 depth buffer.
         */
        if (self->asBack.depthbuffer != NULL)
            return BRE_FAIL;

        /*
         * Not supporting non-16bpp depth buffers.
         */
        if (mt.pixel_bits != 16)
            return BRE_UNSUPPORTED;

        mt.type = BR_PMT_DEPTH_16;
        break;
    default:
        return BRE_UNSUPPORTED;
    }

    /*
     * Only allow backbuffers to be instantiated from the frontbuffer.
     */
    if (self->use_type == BRT_NONE && mt.use_type != BRT_OFFSCREEN)
        return BRE_UNSUPPORTED;

    if (mt.type == BR_PMT_MAX)
        mt.type = self->pm_type;

    err = VIDEOI_BrPixelmapGetTypeDetails(mt.type, &gl_internal_format, &gl_format, &gl_type, &gl_elem_bytes, NULL);
    if (err != BRE_OK)
        return err;

    if (mt.msaa_samples < 0)
        mt.msaa_samples = 0;
    else if (mt.msaa_samples > hVideo->maxSamples)
        mt.msaa_samples = hVideo->maxSamples;

    if (mt.width <= 0 || mt.height <= 0 ||
        mt.width > 4096 || mt.height > 4096)
        return BRE_FAIL;

    pm = BrResAllocate(self->device, sizeof(br_device_pixelmap), BR_MEMORY_OBJECT);

    if (!pm)
        return BRE_FAIL;

    memset(pm, 0, sizeof(br_device_pixelmap));
    pm->dispatch = &devicePixelmapDispatch;
    BrSprintfN(tmp, sizeof(tmp) - 1, "RSX:%s:%dx%d", typestring, mt.width, mt.height);
    pm->pm_identifier = BrResStrDup(pm, tmp);
    pm->device = self->device;
    pm->output_facility = self->output_facility;
    pm->use_type = mt.use_type;
    pm->msaa_samples = mt.msaa_samples;
    pm->screen = self->screen;
    ++self->screen->asFront.num_refs;

    pm->pm_type = mt.type;
    pm->pm_width = mt.width;
    pm->pm_height = mt.height;
    pm->pm_row_bytes = gl_elem_bytes * mt.width;
    pm->pm_flags = BR_PMF_NO_ACCESS;
    pm->pm_origin_x = 0;
    pm->pm_origin_y = 0;
    pm->pm_base_x = 0;
    pm->pm_base_y = 0;
    pm->sub_pixelmap = 0;
    if (mt.use_type == BRT_OFFSCREEN) {
        // pm->asBack.depthbuffer = NULL;
        // glGenFramebuffers(1, &pm->asBack.glFbo);
    } else {
        ASSERT(mt.use_type == BRT_DEPTH);
        self->asBack.depthbuffer = pm;
        pm->asDepth.backbuffer = self;
    }

    if (recreate_renderbuffers(pm) != BRE_OK) {
        --self->screen->asFront.num_refs;
        delete_gl_resources(pm);
        BrResFreeNoCallback(pm);
        return BRE_FAIL;
    }

    /*
     * Copy origin over.
     */
    pm->pm_origin_x = self->pm_origin_x;
    pm->pm_origin_y = self->pm_origin_y;

    *newpm = pm;
    ObjectContainerAddFront(self->output_facility, (br_object*)pm);

    return BRE_OK;
}



br_error rsx_transfer_prepare(
    br_device* dev,
    uint32_t required);


static rsxkit_target* rsx_copy_scratch_prepare(
    br_device* dev,
    uint32_t width,
    uint32_t height)
{
    if (!dev || !width || !height ||
        width > 4096 || height > 4096)
        return NULL;

    if (dev->rsx_copy_scratch &&
        dev->rsx_copy_scratch_width == width &&
        dev->rsx_copy_scratch_height == height)
        return (rsxkit_target*)dev->rsx_copy_scratch;

    if (dev->rsx_copy_scratch) {

        rsxkit_target_destroy(
            (rsxkit_target*)dev->rsx_copy_scratch);

        dev->rsx_copy_scratch = NULL;
        dev->rsx_copy_scratch_width = 0;
        dev->rsx_copy_scratch_height = 0;
    }

    rsxkit_target* target =
        rsxkit_target_create(width, height);

    if (!target)
        return NULL;

    dev->rsx_copy_scratch = target;
    dev->rsx_copy_scratch_width = width;
    dev->rsx_copy_scratch_height = height;

    return target;
}

br_error rsx_copy_target_rectangle(
    br_device_pixelmap* self,
    br_device_pixelmap* src,
    const br_rectangle* dr,
    const br_rectangle* sr)
{
    if (!self || !src)
        return BRE_FAIL;

    if (self->device != src->device)
        return BRE_UNSUPPORTED;

    br_device_pixelmap* dst_owner =
        self->sub_pixelmap ? self->rsx_owner : self;

    br_device_pixelmap* src_owner =
        src->sub_pixelmap ? src->rsx_owner : src;

    if (!dst_owner || !src_owner)
        return BRE_FAIL;

    if ((dst_owner->use_type != BRT_OFFSCREEN &&
         dst_owner->use_type != BRT_NONE) ||
        src_owner->use_type != BRT_OFFSCREEN)
        return BRE_UNSUPPORTED;

    rsxkit_target* destination_target =
        dst_owner->use_type == BRT_NONE
        ? dst_owner->asFront.rsx_screen_target
        : dst_owner->asBack.rsx_target;

    if (!destination_target ||
        !src_owner->asBack.rsx_target)
        return BRE_FAIL;

    if ((src->pm_copy_function & BR_PMCOPY_SRC_KEYED) ||
        (self->pm_copy_function & BR_PMCOPY_DST_KEYED))
        return BRE_UNSUPPORTED;

    int dx = self->pm_base_x + dr->x;
    int dy = self->pm_base_y + dr->y;

    int sx = src->pm_base_x + sr->x;
    int sy = src->pm_base_y + sr->y;

    if (dr->w <= 0 || dr->h <= 0 ||
        sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    if (dx < 0 || dy < 0 ||
        sx < 0 || sy < 0 ||
        dx + dr->w > dst_owner->pm_width ||
        dy + dr->h > dst_owner->pm_height ||
        sx + sr->w > src_owner->pm_width ||
        sy + sr->h > src_owner->pm_height)
        return BRE_FAIL;

    if (dst_owner == src_owner &&
        dx == sx && dy == sy &&
        dr->w == sr->w &&
        dr->h == sr->h)
        return BRE_OK;

    if (src_owner->asBack.possiblyDirty) {

        br_error err =
            src_owner->dispatch->_flush(src_owner);

        if (err != BRE_OK)
            return err;
    }

    if (dst_owner != src_owner &&
        dst_owner->use_type == BRT_OFFSCREEN &&
        dst_owner->asBack.possiblyDirty) {

        br_error err =
            dst_owner->dispatch->_flush(dst_owner);

        if (err != BRE_OK)
            return err;
    }



    rsxkit_target* source_target =
        src_owner->asBack.rsx_target;

    if (dst_owner == src_owner) {

        rsxkit_target* scratch =
            rsx_copy_scratch_prepare(
                self->device,
                src_owner->pm_width,
                src_owner->pm_height);

        if (!scratch)
            return BRE_FAIL;

        if (rsxkit_target_copy(
                scratch,
                source_target) != RSXKIT_OK)
            return BRE_FAIL;

        source_target = scratch;
    }

    /*
     * Fast path: complete render target copy.
     */
    if (dx == 0 && dy == 0 &&
        sx == 0 && sy == 0 &&
        dr->w == dst_owner->pm_width &&
        dr->h == dst_owner->pm_height &&
        sr->w == src_owner->pm_width &&
        sr->h == src_owner->pm_height) {

        if (rsxkit_target_copy(
                destination_target,
                source_target)
                != RSXKIT_OK)
            return BRE_FAIL;

        return BRE_OK;
    }

    /*
     * Partial GPU-to-GPU copy.
     */
    br_device* dev = self->device;

    if (rsx_transfer_prepare(
            dev, 6u * sizeof(rsxkit_vertex))
            != BRE_OK)
        return BRE_FAIL;

    rsxkit_draw draw;

    memset(&draw, 0, sizeof(draw));

    rsxkit_target_texture(
        source_target,
        0,
        src_owner->pm_height,
        &draw.tex[0]);

    if (!draw.tex[0].width ||
        !draw.tex[0].height)
        return BRE_FAIL;

    draw.ntex = 1;
    draw.blend = RSXKIT_BLEND_OFF;
    draw.cull = RSXKIT_CULL_NONE;
    draw.depth = 0;
    draw.alpha_ref = 0;

    draw.scissor[0] = dx;
    draw.scissor[1] = dy;
    draw.scissor[2] = dx + dr->w;
    draw.scissor[3] = dy + dr->h;

    draw.tex[0].wrap_s = RSXKIT_WRAP_CLAMP;
    draw.tex[0].wrap_t = RSXKIT_WRAP_CLAMP;
    draw.tex[0].filter = RSXKIT_FILTER_NEAREST;

    draw.tex[0].xf[0] =
        1.0f / draw.tex[0].width;

    draw.tex[0].xf[1] =
        1.0f / draw.tex[0].height;

    for (int c = 0; c < 4; ++c)
        draw.k[RSXKIT_K_T0][1][c] = 1.0f;

    rsxkit_vertex* v =
        (rsxkit_vertex*)dev->rsx_transfer_mem;

    const float corners[6][2] = {
        {0, 0},
        {1, 0},
        {1, 1},
        {0, 0},
        {1, 1},
        {0, 1}
    };

    for (int i = 0; i < 6; ++i) {

        float u = corners[i][0];
        float t = corners[i][1];

        v[i].pos[0] = dx + u * dr->w;
        v[i].pos[1] = dy + t * dr->h;
        v[i].pos[2] = 0.5f;
        v[i].pos[3] = 1.0f;

        v[i].st[0] = sx + u * sr->w;
        v[i].st[1] = sy + t * sr->h;

        memset(v[i].rgba, 255, 4);

        v[i].pad = 0;
    }

    __sync_synchronize();

    if (rsxkit_bind(
            destination_target,
            NULL,
            dst_owner->pm_width,
            dst_owner->pm_height)
            != RSXKIT_OK)
        return BRE_FAIL;

    rsxkit_texture_sync();

    rsxkit_brender_mvp(NULL);

    rsxkit_brender_light(
        0, 0, 1, 1, 0, 0);

    rsxkit_normals(0, RSXKIT_MEM_MAIN, 0);
    rsxkit_indices_disable();
    rsxkit_vertices_color_aux(0);
    rsxkit_affine_shade(0);

    rsxkit_vertices(
        dev->rsx_transfer_offset,
        RSXKIT_MEM_MAIN);

    rsxkit_draw_triangles(&draw, 0, 6);

    dev->rsx_transfer_fence = rsxkit_fence();

    return BRE_OK;

}

br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, rectangleStretchCopy)(
    br_device_pixelmap* self,
    br_rectangle* d,
    br_device_pixelmap* src,
    br_rectangle* sr)
{
    br_rectangle clipped_src;
    br_rectangle clipped_dst;

    if (!self || !src || !d || !sr)
        return BRE_FAIL;

    if (d->w <= 0 || d->h <= 0 ||
        sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    if (PixelmapRectanglesClipTwo(
            &clipped_src,
            &clipped_dst,
            sr,
            d,
            (br_pixelmap*)self,
            (br_pixelmap*)src)
            == BR_CLIP_REJECT)
        return BRE_OK;

    return rsx_copy_target_rectangle(
        self, src,
        &clipped_dst,
        &clipped_src);
}



br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, rectangleCopy)(
    br_device_pixelmap* self,
    br_point* p,
    br_device_pixelmap* src,
    br_rectangle* sr)
{
    br_rectangle clipped;
    br_point dp;

    if (!self || !src || !p || !sr)
        return BRE_FAIL;

    if (sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    if (PixelmapRectangleClipTwo(
            &clipped,
            &dp,
            sr,
            p,
            (br_pixelmap*)self,
            (br_pixelmap*)src)
            == BR_CLIP_REJECT)
        return BRE_OK;

    br_rectangle dr = {
        dp.x, dp.y,
        clipped.w, clipped.h
    };

    return rsx_copy_target_rectangle(
        self, src, &dr, &clipped);
}


br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, rectangleFill)(
    br_device_pixelmap* self,
    br_rectangle* rect,
    br_uint_32 colour) {

    br_rectangle rr;
    br_device_pixelmap* owner;

    if (!rect)
        return BRE_FAIL;

    owner = self->sub_pixelmap ?
        self->rsx_owner : self;

    if (!owner)
        return BRE_FAIL;

    if (PixelmapRectangleClip(
            &rr, rect, (br_pixelmap*)self)
            == BR_CLIP_REJECT)
        return BRE_OK;

    int x = self->pm_base_x + rr.x;
    int y = self->pm_base_y + rr.y;

    if (x < 0 || y < 0 ||
        x + rr.w > owner->pm_width ||
        y + rr.h > owner->pm_height)
        return BRE_FAIL;

    float region[4] = {
        (float)x,
        (float)y,
        (float)(x + rr.w),
        (float)(y + rr.h)
    };

    if (self->use_type == BRT_DEPTH) {

        br_device_pixelmap* back =
            owner->asDepth.backbuffer;

        if (!back ||
            !back->asBack.rsx_target ||
            !owner->asDepth.rsx_depth)
            return BRE_FAIL;

        if (owner->pm_width < back->pm_width ||
            owner->pm_height < back->pm_height)
            return BRE_FAIL;

        if (rsxkit_bind(
                back->asBack.rsx_target,
                owner->asDepth.rsx_depth,
                back->pm_width,
                back->pm_height) != RSXKIT_OK)
            return BRE_FAIL;

        float depth =
            (float)(colour & 0xFFFFu) / 65535.0f;

        rsxkit_clear(
            RSXKIT_CLEAR_DEPTH,
            0,
            depth,
            region
        );

        return BRE_OK;
    }

    if (self->use_type != BRT_OFFSCREEN)
        return BRE_UNSUPPORTED;

    if (owner->pm_type != BR_PMT_RGB_565)
        return BRE_UNSUPPORTED;

    uint16_t c = (uint16_t)colour;

    if (owner->asBack.locked &&
        owner->asBack.lockedPixels) {

        for (int j = 0; j < rr.h; ++j) {

            uint16_t* row = (uint16_t*)(
                (uint8_t*)owner->asBack.lockedPixels +
                (y + j) * owner->pm_row_bytes
            );

            for (int i = 0; i < rr.w; ++i)
                row[x + i] = c;
        }

        extern void RSXHUDRect(br_pixelmap *, int, int, int, int);
        RSXHUDRect((br_pixelmap *)owner, x, y, rr.w, rr.h);
        owner->asBack.possiblyDirty = 1;

        return BRE_OK;
    }

    if (!owner->asBack.rsx_target)
        return BRE_FAIL;

    if (owner->asBack.possiblyDirty) {

        br_error err = owner->dispatch->_flush(owner);

        if (err != BRE_OK)
            return err;
    }

    uint32_t r = (c >> 11) & 31u;
    uint32_t g = (c >> 5) & 63u;
    uint32_t b = c & 31u;

    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);

    uint32_t rgb = (r << 16) | (g << 8) | b;

    if (rsxkit_bind(
            owner->asBack.rsx_target,
            NULL,
            owner->pm_width,
            owner->pm_height) != RSXKIT_OK)
        return BRE_FAIL;

    rsxkit_clear(
        RSXKIT_CLEAR_COLOR,
        rgb,
        1.0f,
        region
    );

    return BRE_OK;
}




/*
 * Shared CPU/RSX transfer memory.
 * All transfers are serialized on the PPU thread.
 */
br_error rsx_transfer_prepare(
    br_device* dev,
    uint32_t required)
{
    const uint32_t alignment = 0x100000u;

    if (!dev || !required ||
        required > 0x04000000u)
        return BRE_FAIL;

    uint32_t size =
        (required + alignment - 1u) &
        ~(alignment - 1u);

    dev->rsx_transfer_cursor = 0;

    if (dev->rsx_transfer_mem) {

        if (dev->rsx_transfer_fence) {
            rsxkit_fence_wait(
                dev->rsx_transfer_fence);
            dev->rsx_transfer_fence = 0;
        }

        if (dev->rsx_transfer_size >= size)
            return BRE_OK;

        if (rsxkit_unmap_main(
                dev->rsx_transfer_mem)
                != RSXKIT_OK)
            return BRE_FAIL;

        free(dev->rsx_transfer_mem);

        dev->rsx_transfer_mem = NULL;
        dev->rsx_transfer_offset = 0;
        dev->rsx_transfer_size = 0;
    }

    void* mem = memalign(alignment, size);

    if (!mem)
        return BRE_FAIL;

    uint32_t offset = 0;

    if (rsxkit_map_main(mem, size, &offset)
            != RSXKIT_OK) {
        free(mem);
        return BRE_FAIL;
    }

    dev->rsx_transfer_mem = mem;
    dev->rsx_transfer_offset = offset;
    dev->rsx_transfer_size = size;
    dev->rsx_transfer_fence = 0;

    BrLogPrintf(
        "RSXREND: Transfer buffer allocated %u bytes\n",
        (unsigned)size);

    return BRE_OK;
}


/*
 * Upload CPU pixels to an RSX render target.
 * Source and destination coordinates are already clipped.
 */
static br_error rsx_upload_rectangle(
    br_device_pixelmap* self,
    br_device_pixelmap* src,
    const br_rectangle* dr,
    const br_rectangle* sr)
{
    br_device_pixelmap* owner =
        self->sub_pixelmap ? self->rsx_owner : self;

    if (!owner || !src || !src->pm_pixels)
        return BRE_FAIL;

    if (self->use_type != BRT_OFFSCREEN ||
        owner->pm_type != BR_PMT_RGB_565 ||
        !owner->asBack.rsx_target)
        return BRE_UNSUPPORTED;

    if (src->pm_type != BR_PMT_RGB_565 &&
        src->pm_type != BR_PMT_INDEX_8)
        return BRE_UNSUPPORTED;

    if (self->pm_copy_function & BR_PMCOPY_DST_KEYED)
        return BRE_UNSUPPORTED;

    int dx = self->pm_base_x + dr->x;
    int dy = self->pm_base_y + dr->y;

    int sx = src->pm_base_x + sr->x;
    int sy = src->pm_base_y + sr->y;

    int w = dr->w;
    int h = dr->h;

    if (w <= 0 || h <= 0 ||
        sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    if (dx < 0 || dy < 0 ||
        dx + w > owner->pm_width ||
        dy + h > owner->pm_height ||
        sx < 0 || sy < 0 ||
        w > 4096 || h > 4096)
        return BRE_FAIL;

    br_device* dev = self->device;

    br_pixelmap* palette = src->pm_map;

    if (src->pm_type == BR_PMT_INDEX_8) {
        if (palette) {
            if (!palette->pixels ||
                palette->type != BR_PMT_RGBX_888 ||
                !((palette->width == 1 &&
                   palette->height >= 256) ||
                  (palette->width >= 256 &&
                   palette->height == 1)))
                return BRE_UNSUPPORTED;
        } else if (!dev->clut) {
            return BRE_FAIL;
        }
    }

    /*
     * Flush pending CPU overlay before an opaque
     * GPU-side bitmap upload.
     */
    if (owner->asBack.possiblyDirty) {
        br_error err = owner->dispatch->_flush(owner);

        if (err != BRE_OK)
            return err;
    }

    const int p32_key = (src->pm_copy_function & BR_PMCOPY_SRC_KEYED) != 0;
    const int p32_native = src->pm_type == BR_PMT_RGB_565 &&
        (!p32_key || (src->pm_src_key.low == 0xf81f && src->pm_src_key.high == 0xf81f));
    uint32_t pitch = ((uint32_t)w * (p32_native ? 2u : 4u) + 63u) & ~63u;

    uint32_t vb_pos =
        (pitch * (uint32_t)h + 127u) & ~127u;

    uint32_t required =
        vb_pos + 6u * sizeof(rsxkit_vertex);

    /* Append uploads to disjoint aligned regions. Wait only when
     * wrapping, growing, or switching to the shared synchronous path. */
    uint32_t span = (required + 127u) & ~127u;
    if (!dev->rsx_transfer_mem ||
        dev->rsx_transfer_cursor > dev->rsx_transfer_size ||
        span > dev->rsx_transfer_size - dev->rsx_transfer_cursor) {
        uint32_t capacity = span < 0x400000u ? 0x400000u : span;
        if (rsx_transfer_prepare(dev, capacity) != BRE_OK)
            return BRE_FAIL;
    } else if (dev->rsx_transfer_cursor == 0 && dev->rsx_transfer_fence) {
        rsxkit_fence_wait(dev->rsx_transfer_fence);
        dev->rsx_transfer_fence = 0;
    }
    uint32_t upload_pos = dev->rsx_transfer_cursor;
    dev->rsx_transfer_cursor += span;
    uint32_t upload_offset = dev->rsx_transfer_offset + upload_pos;
    uint8_t* mem = (uint8_t*)dev->rsx_transfer_mem + upload_pos;

    int keyed =
        (src->pm_copy_function & BR_PMCOPY_SRC_KEYED) != 0;

    for (int y = 0; y < h; ++y) {

        int iy = sy + (sr->h == h ? y : y * sr->h / h);

        const uint8_t* in =
            (const uint8_t*)src->pm_pixels +
            iy * (int)src->pm_row_bytes;

        if (p32_native) {
            uint8_t *row = mem + y * pitch;
            if (sr->w == w) {
                memcpy(row, in + sx * 2, (size_t)w * 2u);
            } else {
                for (int x = 0; x < w; ++x)
                    memcpy(row + x * 2, in + (sx + x * sr->w / w) * 2, 2);
            }
            continue;
        }
        uint32_t* out =
            (uint32_t*)(mem + y * pitch);

        for (int x = 0; x < w; ++x) {

            int ix = sx + (sr->w == w ? x : x * sr->w / w);

            uint32_t raw;
            uint32_t r, g, b;

            if (src->pm_type == BR_PMT_RGB_565) {

                uint16_t c;

                memcpy(&c, in + ix * 2, 2);

                raw = c;

                r = (c >> 11) & 31u;
                g = (c >> 5) & 63u;
                b = c & 31u;

                r = (r << 3) | (r >> 2);
                g = (g << 2) | (g >> 4);
                b = (b << 3) | (b >> 2);

            } else {

                uint8_t index = in[ix];

                br_colour c;

                raw = index;

                if (palette) {

                    int px = palette->base_x;
                    int py = palette->base_y;

                    if (palette->width == 1)
                        py += index;
                    else
                        px += index;

                    const uint8_t* entry =
                        (const uint8_t*)palette->pixels +
                        py * (int)palette->row_bytes +
                        px * 4;

                    memcpy(&c, entry, 4);

                } else {
                    c = dev->clut->entries[index];
                }

                r = BR_RED(c);
                g = BR_GRN(c);
                b = BR_BLU(c);
            }

            uint32_t a = 255u;

            if (keyed &&
                raw >= src->pm_src_key.low &&
                raw <= src->pm_src_key.high)
                a = 0;

            out[x] =
                (r << 24) |
                (g << 16) |
                (b << 8) |
                a;
        }
    }

    rsxkit_vertex* v =
        (rsxkit_vertex*)(mem + vb_pos);

    const float xy[6][2] = {
        {0, 0},
        {w, 0},
        {w, h},
        {0, 0},
        {w, h},
        {0, h}
    };

    for (int i = 0; i < 6; ++i) {

        v[i].pos[0] = dx + xy[i][0];
        v[i].pos[1] = dy + xy[i][1];
        v[i].pos[2] = 0.5f;
        v[i].pos[3] = 1.0f;

        v[i].st[0] = xy[i][0];
        v[i].st[1] = xy[i][1];

        memset(v[i].rgba, 255, 4);

        v[i].pad = 0;
    }

    __sync_synchronize();

    rsxkit_draw draw;

    memset(&draw, 0, sizeof(draw));

    draw.ntex = 1;
    draw.blend = RSXKIT_BLEND_OFF;
    draw.cull = RSXKIT_CULL_NONE;
    draw.depth = 0;
    draw.alpha_ref = keyed ? 128 : 0;

    draw.scissor[0] = dx;
    draw.scissor[1] = dy;
    draw.scissor[2] = dx + w;
    draw.scissor[3] = dy + h;

    draw.tex[0].offset = upload_offset;
    draw.tex[0].pitch = pitch;
    draw.tex[0].width = w;
    draw.tex[0].height = h;
    draw.tex[0].location = RSXKIT_MEM_MAIN;
    draw.tex[0].format = p32_native ? RSXKIT_RGB565 : RSXKIT_RGBA8888;
    if (p32_native && keyed) draw.tex[0].remap = RSXKIT_REMAP_HUD565;
    draw.tex[0].wrap_s = RSXKIT_WRAP_CLAMP;
    draw.tex[0].wrap_t = RSXKIT_WRAP_CLAMP;
    draw.tex[0].filter = RSXKIT_FILTER_NEAREST;

    draw.tex[0].xf[0] = 1.0f / w;
    draw.tex[0].xf[1] = 1.0f / h;

    for (int c = 0; c < 4; ++c)
        draw.k[RSXKIT_K_T0][1][c] = 1.0f;

    if (rsxkit_bind(
            owner->asBack.rsx_target,
            NULL,
            owner->pm_width,
            owner->pm_height) != RSXKIT_OK)
        return BRE_FAIL;

    rsxkit_brender_mvp(NULL);
    rsxkit_brender_light(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0);
    rsxkit_normals(0, RSXKIT_MEM_MAIN, 0);
    rsxkit_indices_disable();
    rsxkit_vertices_color_aux(0);
    rsxkit_affine_shade(0);

    rsxkit_vertices(
        upload_offset + vb_pos,
        RSXKIT_MEM_MAIN);

    rsxkit_draw_triangles(&draw, 0, 6);

    dev->rsx_transfer_fence = rsxkit_fence();

    return BRE_OK;
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, rectangleCopyTo)(
    br_device_pixelmap* self,
    br_point* p,
    br_device_pixelmap* src,
    br_rectangle* sr)
{
    br_rectangle clipped;
    br_point dest;

    if (!p || !src || !sr)
        return BRE_FAIL;

    if (sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    if (PixelmapRectangleClipTwo(
            &clipped,
            &dest,
            sr,
            p,
            (br_pixelmap*)self,
            (br_pixelmap*)src) == BR_CLIP_REJECT)
        return BRE_OK;

    br_rectangle dr = {
        dest.x,
        dest.y,
        clipped.w,
        clipped.h
    };

    return rsx_upload_rectangle(
        self, src, &dr, &clipped);
}


br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, rectangleStretchCopyTo)(
    br_device_pixelmap* self,
    br_rectangle* d,
    br_device_pixelmap* src,
    br_rectangle* sr)
{
    br_rectangle clipped_src;
    br_rectangle clipped_dst;

    if (!self || !src || !d || !sr)
        return BRE_FAIL;

    if (d->w <= 0 || d->h <= 0 ||
        sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    if (PixelmapRectanglesClipTwo(
            &clipped_src,
            &clipped_dst,
            sr,
            d,
            (br_pixelmap*)self,
            (br_pixelmap*)src)
            == BR_CLIP_REJECT)
        return BRE_OK;

    return rsx_upload_rectangle(
        self,
        src,
        &clipped_dst,
        &clipped_src
    );
}

/*
 * Device->Pixelmap, addressable same-size copy.
 */


static uint8_t rsx_palette_nearest(
    uint16_t pixel,
    const br_colour* palette)
{
    int r = (pixel >> 11) & 31;
    int g = (pixel >> 5) & 63;
    int b = pixel & 31;

    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);

    unsigned int best_error = 0xffffffffu;
    unsigned int best_index = 0;

    for (unsigned int i = 0; i < 256; ++i) {

        int dr = r - (int)BR_RED(palette[i]);
        int dg = g - (int)BR_GRN(palette[i]);
        int db = b - (int)BR_BLU(palette[i]);

        unsigned int error =
            dr * dr + dg * dg + db * db;

        if (error < best_error) {
            best_error = error;
            best_index = i;

            if (error == 0)
                break;
        }
    }

    return (uint8_t)best_index;
}

static br_error rsx_read_rectangle(
    br_device_pixelmap* self,
    br_device_pixelmap* dest,
    const br_rectangle* dr,
    const br_rectangle* sr)
{
    if (!self || !dest || !dr || !sr)
        return BRE_FAIL;

    if (!dest->pm_pixels)
        return BRE_FAIL;

    if (dr->w <= 0 || dr->h <= 0 ||
        sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    br_device_pixelmap* owner =
        self->sub_pixelmap ? self->rsx_owner : self;

    if (!owner ||
        owner->use_type != BRT_OFFSCREEN ||
        !owner->asBack.rsx_target)
        return BRE_UNSUPPORTED;

    if ((self->pm_copy_function & BR_PMCOPY_SRC_KEYED) ||
        (dest->pm_copy_function & BR_PMCOPY_DST_KEYED))
        return BRE_UNSUPPORTED;

    rsxkit_format format;
    uint32_t bpp;
    uint32_t dst_bpp;

    br_colour palette[256];

    int indexed =
        dest->pm_type == BR_PMT_INDEX_8;

    switch (dest->pm_type) {

    case BR_PMT_INDEX_8:
        format = RSXKIT_RGB565;
        bpp = 2;
        break;

    case BR_PMT_RGB_565:
        format = RSXKIT_RGB565;
        bpp = 2;
        break;

    case BR_PMT_RGBX_888:
        format = RSXKIT_XRGB8888;
        bpp = 4;
        break;

    default:
        return BRE_UNSUPPORTED;
    }


    dst_bpp = indexed ? 1 : bpp;

    if (indexed) {

        br_pixelmap* map = dest->pm_map;

        if (map) {

            if (!map->pixels ||
                map->type != BR_PMT_RGBX_888)
                return BRE_UNSUPPORTED;

            if (!((map->width == 1 &&
                   map->height >= 256) ||
                  (map->height == 1 &&
                   map->width >= 256)))
                return BRE_UNSUPPORTED;

            for (int i = 0; i < 256; ++i) {

                int px = map->base_x +
                    (map->width == 1 ? 0 : i);

                int py = map->base_y +
                    (map->width == 1 ? i : 0);

                const uint8_t* entry =
                    (const uint8_t*)map->pixels +
                    py * (int)map->row_bytes +
                    px * 4;

                memcpy(&palette[i], entry, 4);
            }

        } else {

            if (!self->device->clut)
                return BRE_FAIL;

            memcpy(
                palette,
                self->device->clut->entries,
                sizeof(palette));
        }
    }


    int sx = self->pm_base_x + sr->x;
    int sy = self->pm_base_y + sr->y;

    int dx = dest->pm_base_x + dr->x;
    int dy = dest->pm_base_y + dr->y;

    int w = dr->w;
    int h = dr->h;

    if (sx < 0 || sy < 0 ||
        dx < 0 || dy < 0 ||
        sx + sr->w > owner->pm_width ||
        sy + sr->h > owner->pm_height ||
        dr->x < 0 || dr->y < 0 ||
        dr->x + w > dest->pm_width ||
        dr->y + h > dest->pm_height ||
        w > 4096 || h > 4096)
        return BRE_FAIL;

    if (owner->asBack.possiblyDirty) {

        br_error err = owner->dispatch->_flush(owner);

        if (err != BRE_OK)
            return err;
    }

    uint32_t pitch =
        ((uint32_t)w * bpp + 63u) & ~63u;

    uint32_t required = pitch * (uint32_t)h;

    br_device* dev = self->device;

    if (rsx_transfer_prepare(dev, required) != BRE_OK)
        return BRE_FAIL;

    const rsxkit_rect region = {
        sx, sy, sr->w, sr->h
    };

    if (rsxkit_target_read(
            owner->asBack.rsx_target,
            &region,
            dev->rsx_transfer_offset,
            pitch,
            w,
            h,
            format) != RSXKIT_OK)
        return BRE_FAIL;

    dev->rsx_transfer_fence = rsxkit_fence();

    rsxkit_fence_wait(dev->rsx_transfer_fence);

    dev->rsx_transfer_fence = 0;

    __sync_synchronize();

    const uint8_t* mem = dev->rsx_transfer_mem;

    for (int y = 0; y < h; ++y) {

        uint8_t* out =
            (uint8_t*)dest->pm_pixels +
            (dy + y) * (int)dest->pm_row_bytes +
            dx * (int)dst_bpp;

        const uint8_t* in =
            mem + y * pitch;


        if (indexed) {

            for (int x = 0; x < w; ++x) {

                uint16_t pixel;

                memcpy(&pixel, in + x * 2, 2);

                out[x] =
                    rsx_palette_nearest(pixel, palette);
            }

        } else {

            memcpy(out, in, (size_t)w * bpp);
        }

    }

    return BRE_OK;
}



br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, rectangleCopyFrom)(
    br_device_pixelmap* self,
    br_point* p,
    br_device_pixelmap* dest,
    br_rectangle* r)
{
    if (!self || !p || !dest || !r)
        return BRE_FAIL;

    if (r->w <= 0 || r->h <= 0)
        return BRE_OK;

    br_rectangle clipped;
    br_point dp;

    if (PixelmapRectangleClipTwo(
            &clipped,
            &dp,
            r,
            p,
            (br_pixelmap*)dest,
            (br_pixelmap*)self)
            == BR_CLIP_REJECT)
        return BRE_OK;

    const br_rectangle dr = {
        dp.x, dp.y, clipped.w, clipped.h
    };

    return rsx_read_rectangle(
        self, dest, &dr, &clipped);
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, rectangleStretchCopyFrom)(
    br_device_pixelmap* self,
    br_rectangle* d,
    br_device_pixelmap* dest,
    br_rectangle* r)
{
    if (!self || !d || !dest || !r)
        return BRE_FAIL;

    if (d->w <= 0 || d->h <= 0 ||
        r->w <= 0 || r->h <= 0)
        return BRE_OK;

    br_rectangle clipped_src;
    br_rectangle clipped_dst;

    if (PixelmapRectanglesClipTwo(
            &clipped_src,
            &clipped_dst,
            r,
            d,
            (br_pixelmap*)dest,
            (br_pixelmap*)self)
            == BR_CLIP_REJECT)
        return BRE_OK;

    return rsx_read_rectangle(
        self,
        dest,
        &clipped_dst,
        &clipped_src);
}

br_error BR_CMETHOD(br_device_pixelmap_gl, text)(br_device_pixelmap* self, br_point* point, br_font* font,
    const char* text, br_uint_32 colour) {
    return BRE_FAIL;
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, allocateSub)(
    br_device_pixelmap* self,
    br_device_pixelmap** newpm,
    br_rectangle* rect) {

    br_device_pixelmap* pm;
    br_device_pixelmap* owner;
    br_rectangle out;

    if (!newpm || !rect)
        return BRE_FAIL;

    *newpm = NULL;

    if (self->use_type != BRT_OFFSCREEN &&
        self->use_type != BRT_DEPTH)
        return BRE_UNSUPPORTED;

    owner = self->sub_pixelmap ?
        self->rsx_owner : self;

    if (!owner || owner->rsx_pending_free)
        return BRE_FAIL;

    if (PixelmapRectangleClip(
            &out, rect, (br_pixelmap*)self)
            == BR_CLIP_REJECT)
        return BRE_FAIL;

    pm = BrResAllocate(
        self->device,
        sizeof(*pm),
        BR_MEMORY_PIXELMAP
    );

    if (!pm)
        return BRE_FAIL;

    *pm = *self;

    pm->sub_pixelmap = BR_TRUE;
    pm->rsx_owner = owner;
    pm->rsx_sub_refs = 0;
    pm->rsx_pending_free = BR_FALSE;
    pm->parent_height = owner->pm_height;

    if (out.w != self->pm_width)
        pm->pm_flags &= ~BR_PMF_LINEAR;

    pm->pm_base_x += out.x;
    pm->pm_base_y += out.y;

    pm->pm_width = out.w;
    pm->pm_height = out.h;

    pm->pm_origin_x = 0;
    pm->pm_origin_y = 0;

    ++owner->rsx_sub_refs;

    *newpm = pm;

    return BRE_OK;
}

#include <sys/systime.h>
extern void PS3_UDP_Log(const char*, ...);
#ifdef DETHRACE_PS3_DIAGNOSTICS
static uint64_t p08_scan, p08_wait, p08_convert, p08_submit, p08_clear;
static unsigned p08_scans, p08_empty, p18_tracked;
static uint64_t p19_previous;
static uint64_t p08_us(void) {
    uint64_t sec, nsec;
    sysGetCurrentTime(&sec, &nsec);
    return sec * 1000000ULL + nsec / 1000ULL;
}
void RSXPerf08Report(void) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("OVERLAY08: scans=%u empty=%u scan=%.2f wait=%.2f copy565=%.2f submit=%.2f clear=%.2f ms/frame\n",
        p08_scans, p08_empty, p08_scan/60000.0, p08_wait/60000.0,
        p08_convert/60000.0, p08_submit/60000.0, p08_clear/60000.0);
#endif
    uint64_t now = p08_us();
    double frame_ms = p19_previous && now > p19_previous
        ? (now - p19_previous) / 60000.0 : 0.0;
    PS3_UDP_Log("HUD32: rgb565=1 frame=%.3f tracked=%u overlay=%.3f ms/frame\n", frame_ms, p18_tracked,
        (p08_scan + p08_wait + p08_convert + p08_submit + p08_clear) / 60000.0);
    p18_tracked = 0;
    p19_previous = now;
    p08_scan = p08_wait = p08_convert = p08_submit = p08_clear = 0;
    p08_scans = p08_empty = 0;
}
#endif


/* P13: bounded row tracking only inside the audited HUD loop.
 * Unknown writes retain the original full scan. */
static br_device_pixelmap *p13_owner;
static int p13_unknown, p13_top, p13_bottom;
/* P17: track disjoint dirty rows within the audited HUD scope. */
static uint8_t p17_rows[4096];
static uint16_t p18_left[4096], p18_right[4096];

void RSXHUDTrackBegin(br_pixelmap *pm)
{
    br_device_pixelmap *self = (br_device_pixelmap *)pm;
    p13_owner = NULL;
    if (self && self->dispatch == &devicePixelmapDispatch &&
        self->use_type == BRT_OFFSCREEN && !self->sub_pixelmap &&
        self->pm_type == BR_PMT_RGB_565 && self->asBack.locked &&
        self->pm_height <= sizeof(p17_rows)) {
        p13_owner = self;
        p13_unknown = 1; /* Existing pixels may be anywhere. */
        p13_top = self->pm_height;
        p13_bottom = 0;
    }
}
void RSXHUDTrackEnd(void) { p13_owner = NULL; }
void RSXHUDUnknown(void) { if (p13_owner) p13_unknown = 1; }
void RSXHUDRect(br_pixelmap *pm, int x, int y, int width, int height)
{
    if (!p13_owner || (br_device_pixelmap *)pm != p13_owner) return;
    if (height <= 0) return;
    if (y < 0 || y > p13_owner->pm_height ||
        height > p13_owner->pm_height - y) {
        p13_unknown = 1;
        return;
    }
    if (x < 0 || width <= 0 || x > p13_owner->pm_width ||
        width > p13_owner->pm_width - x) {
        p13_unknown = 1;
        return;
    }
    for (int j = y; j < y + height; ++j) {
        if (!p17_rows[j] || x < p18_left[j]) p18_left[j] = x;
        if (!p17_rows[j] || x + width > p18_right[j]) p18_right[j] = x + width;
        p17_rows[j] = 1;
    }
    if (y < p13_top) p13_top = y;
    if (y + height > p13_bottom) p13_bottom = y + height;
}
static void p13_clean(br_device_pixelmap *self)
{
    if (self == p13_owner) {
        p13_unknown = 0;
        memset(p17_rows, 0, self->pm_height);
        p13_top = self->pm_height;
        p13_bottom = 0;
    }
}

static br_error p31_submit(br_device_pixelmap *self, rsxkit_draw *draw, uint32_t slot) {
    uint32_t w = self->pm_width, h = self->pm_height;
    uint32_t slot_offset = slot * self->asBack.rsx_hud_size;
    /* Bind the game's offscreen colour target. */
    if (rsxkit_bind(self->asBack.rsx_target,
                    NULL, (float)w, (float)h) != RSXKIT_OK)
        return BRE_FAIL;

    rsxkit_brender_mvp(NULL);
    rsxkit_brender_light(0, 0, 1, 1, 0, 0);
    rsxkit_normals(0, RSXKIT_MEM_MAIN, 0);
    rsxkit_indices_disable();
    rsxkit_vertices_color_aux(0);
    rsxkit_affine_shade(0);

    rsxkit_vertices(
        self->asBack.rsx_hud_vb_offset + slot_offset,
        RSXKIT_MEM_MAIN
    );

    rsxkit_draw_triangles(draw, 0, 6);

    self->asBack.rsx_hud_fence[slot] = rsxkit_fence();
    return BRE_OK;
}

/* Return 1 for a replayed layer, -1 to capture after CopyStripImage,
 * or 0 to use the original path. Flush earlier CPU writes first. */
int RSXCockpitBegin(br_pixelmap *pm, const void *image, int x, int y) {
    br_device_pixelmap *self = (br_device_pixelmap *)pm;
    if (!self || !image || self->dispatch != &devicePixelmapDispatch ||
        self->use_type != BRT_OFFSCREEN || self->sub_pixelmap ||
        self->pm_type != BR_PMT_RGB_565 || !self->asBack.locked ||
        !self->asBack.lockedPixels || !self->asBack.rsx_target)
        return 0;
    if (self->dispatch->_flush(self) != BRE_OK) return 0;
    if (p31.owner == self && p31.image == image && p31.x == x && p31.y == y &&
        p31.w == self->pm_width && p31.h == self->pm_height) {
        return p31_submit(self, &p31.draw, p31.slot) == BRE_OK ? 1 : 0;
    }
    RSXCockpitInvalidate();
    p31.image = image;
    p31.x = x;
    p31.y = y;
    p31.w = self->pm_width;
    p31.h = self->pm_height;
    return -1;
}

void RSXCockpitEnd(br_pixelmap *pm) {
    br_device_pixelmap *self = (br_device_pixelmap *)pm;
    p31.capture = self;
    self->asBack.possiblyDirty = 1;
    self->dispatch->_flush(self);
    p31.capture = NULL;
}

#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O3")))
#endif
br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, flush)(
    br_device_pixelmap* self) {

    if (self->use_type != BRT_OFFSCREEN)
        return BRE_OK;

    if (!self->asBack.possiblyDirty)
        return BRE_OK;

    if (self->sub_pixelmap ||
        self->pm_type != BR_PMT_RGB_565 ||
        !self->asBack.lockedPixels ||
        !self->asBack.rsx_target)
        return BRE_FAIL;

    if (self == p13_owner && !p13_unknown &&
        p13_top >= p13_bottom)
        return BRE_OK;

    uint32_t w = self->pm_width;
    uint32_t h = self->pm_height;

    if (!w || !h || w > 4096 || h > 4096)
        return BRE_FAIL;
#ifdef DETHRACE_PS3_DIAGNOSTICS

    uint64_t stamp = p08_us();
#endif
#ifdef DETHRACE_PS3_DIAGNOSTICS
    ++p08_scans;
#endif
    /* Raw CPU writes are still possible. Find dirty bounds using aligned
     * native loads, avoiding tiny memcpy calls on the PPU. */
    typedef uint64_t overlay_word __attribute__((__may_alias__));
    const uint64_t transparent = UINT64_C(0xF81FF81FF81FF81F);
    uint32_t x0 = w, y0 = h, x1 = 0, y1 = 0;
    /* Record the actual occupied span of every scanned row. The old
     * conversion expanded the union rectangle, including empty rows and
     * large transparent gaps between HUD elements. */
    uint16_t row_left[4096], row_right[4096];
    uint32_t scan_top = 0, scan_bottom = h;
    const int tracked = self == p13_owner && !p13_unknown;
    if (tracked) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        ++p18_tracked;
#endif
        scan_top = p13_top;
        scan_bottom = p13_bottom;
    }
    /* P24: prefetch the next row during full scans, including release builds. */
    const int stream_rows = !tracked && self->pm_row_bytes > 0;
    for (uint32_t y = scan_top; y < scan_bottom; ++y) {
        /* Known HUD rectangles need no colour scan. A transparent
         * write is harmless because the fragment shader rejects it. */
        if (tracked) {
            if (!p17_rows[y]) {
                row_left[y] = row_right[y] = 0;
                continue;
            }
            row_left[y] = p18_left[y];
            row_right[y] = p18_right[y];
            if (row_left[y] < x0) x0 = row_left[y];
            if (row_right[y] > x1) x1 = row_right[y];
            if (y < y0) y0 = y;
            y1 = y + 1;
            continue;
        }
        const uint16_t *row = (const uint16_t *)((const uint8_t *)
            self->asBack.lockedPixels + y * self->pm_row_bytes);
        uint32_t left = 0;
        uint32_t right = w;
        const uint16_t *future = NULL;
        if (stream_rows && y + 1 < scan_bottom)
            future = (const uint16_t *)((const uint8_t *)row +
                self->pm_row_bytes);
        if (!future && !tracked && y + 1 < scan_bottom)
            __builtin_prefetch(row + self->pm_row_bytes / 2, 0, 0);
        /* Align the first load even for unusual pixelmap strides. */
        while (left < right && ((uintptr_t)(row + left) & 7u) &&
               row[left] == 0xF81F) ++left;
        if (((uintptr_t)(row + left) & 7u) == 0) {
            while (right - left >= 64) {
                if (future)
                    __builtin_prefetch(future + left, 0, 0);
                else if (right - left > 256)
                    __builtin_prefetch(row + left + 256, 0, 0);
                const overlay_word *q = (const overlay_word *)(row + left);
                uint64_t a = (q[0] ^ transparent) | (q[1] ^ transparent) | (q[2] ^ transparent) | (q[3] ^ transparent);
                uint64_t b = (q[4] ^ transparent) | (q[5] ^ transparent) | (q[6] ^ transparent) | (q[7] ^ transparent);
                uint64_t c = (q[8] ^ transparent) | (q[9] ^ transparent) | (q[10] ^ transparent) | (q[11] ^ transparent);
                uint64_t d = (q[12] ^ transparent) | (q[13] ^ transparent) | (q[14] ^ transparent) | (q[15] ^ transparent);
                if (a | b | c | d) break;
                left += 64;
            }
            while (right - left >= 32) {
                const overlay_word *q = (const overlay_word *)(row + left);
                uint64_t a = (q[0] ^ transparent) | (q[1] ^ transparent) |
                             (q[2] ^ transparent) | (q[3] ^ transparent);
                uint64_t b = (q[4] ^ transparent) | (q[5] ^ transparent) |
                             (q[6] ^ transparent) | (q[7] ^ transparent);
                if (a | b) break;
                left += 32;
            }
            while (right - left >= 4 &&
                   *(const overlay_word *)(row + left) == transparent)
                left += 4;
        }
        while (left < right && row[left] == 0xF81F) ++left;
        row_left[y] = (uint16_t)left;
        row_right[y] = (uint16_t)left;
        if (left == right) continue;
        while (right > left && ((uintptr_t)(row + right) & 7u) &&
               row[right - 1] == 0xF81F) --right;
        if (((uintptr_t)(row + right) & 7u) == 0) {
            /* Skip transparent tails in cache-line sized blocks, just
             * as for the leading span. Never read before left. */
            while (right - left >= 32) {
                const overlay_word *q = (const overlay_word *)(row + right - 32);
                uint64_t a = (q[0] ^ transparent) | (q[1] ^ transparent) |
                             (q[2] ^ transparent) | (q[3] ^ transparent);
                uint64_t b = (q[4] ^ transparent) | (q[5] ^ transparent) |
                             (q[6] ^ transparent) | (q[7] ^ transparent);
                if (a | b) break;
                right -= 32;
            }
            while (right - left >= 4 &&
                   *(const overlay_word *)(row + right - 4) == transparent)
                right -= 4;
        }
        while (right > left && row[right - 1] == 0xF81F) --right;
        row_right[y] = (uint16_t)right;
        if (left < x0) x0 = left;
        if (right > x1) x1 = right;
        if (y < y0) y0 = y;
        y1 = y + 1;
    }
#ifdef DETHRACE_PS3_DIAGNOSTICS
    p08_scan += p08_us() - stamp;
#endif
    if (x0 == w) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        ++p08_empty;
#endif
        p13_clean(self);
        self->asBack.possiblyDirty = self->asBack.locked;
        return BRE_OK;
    }

    const uint32_t slots = 4;
    uint32_t slot = 0, slot_offset = 0;
    uint32_t tw = w, th = h;
    uint32_t pitch = (tw * 2u + 63u) & ~63u;
    uint32_t vb_pos = (pitch * th + 127u) & ~127u;
    uint32_t size = (vb_pos + 6 * sizeof(rsxkit_vertex)
                     + 0xFFFFFu) & ~0xFFFFFu;

    /* Four independent staging slots in one mapped allocation. */
    if (!self->asBack.rsx_hud_mem) {
        void *mem = memalign(1u << 20, size * slots);
        uint32_t offset = 0;

        if (!mem)
            return BRE_FAIL;

        if (rsxkit_map_main(mem, size * slots, &offset) != RSXKIT_OK) {
            free(mem);
            return BRE_FAIL;
        }

        self->asBack.rsx_hud_mem = mem;
        self->asBack.rsx_hud_offset = offset;
        self->asBack.rsx_hud_size = size;
        self->asBack.rsx_hud_pitch = pitch;
        self->asBack.rsx_hud_vb_offset = offset + vb_pos;
        memset(self->asBack.rsx_hud_fence, 0, sizeof(self->asBack.rsx_hud_fence));
        self->asBack.rsx_hud_slot = 0;
    }

    /* Resizing will be handled separately. */
    if (self->asBack.rsx_hud_size < size ||
        self->asBack.rsx_hud_pitch != pitch ||
        self->asBack.rsx_hud_vb_offset !=
            self->asBack.rsx_hud_offset + vb_pos)
        return BRE_FAIL;

    slot = self->asBack.rsx_hud_slot;
    if (p31.owner == self && slot == p31.slot) slot = (slot + 1u) % slots;
    slot_offset = slot * self->asBack.rsx_hud_size;
#ifdef DETHRACE_PS3_DIAGNOSTICS
    stamp = p08_us();
#endif
    if (self->asBack.rsx_hud_fence[slot])
        rsxkit_fence_wait(self->asBack.rsx_hud_fence[slot]);
#ifdef DETHRACE_PS3_DIAGNOSTICS

    p08_wait += p08_us() - stamp;
#endif
#ifdef DETHRACE_PS3_DIAGNOSTICS
    stamp = p08_us();
#endif
    uint8_t *mem = (uint8_t *)self->asBack.rsx_hud_mem + slot_offset;

    /* Preserve native RGB565 through the entire upload. The scissor
     * bounds all sampling. Copy holes as well to avoid stale ring data. */
    size_t copy_bytes = (size_t)(x1 - x0) * sizeof(uint16_t);
    for (uint32_t y = y0; y < y1; ++y) {
        const uint8_t *src = (const uint8_t *)self->asBack.lockedPixels +
            y * self->pm_row_bytes + x0 * 2u;
        uint8_t *dst = mem + y * pitch + x0 * 2u;
        /* Stream the following source row and copy aligned or unaligned
         * native pixels without looking outside the scissor rectangle. */
        if (copy_bytes >= 256 && y + 1 < y1 && self->pm_row_bytes > 0) {
            const uint8_t *next = src + self->pm_row_bytes;
            for (size_t j = 0; j < copy_bytes; j += 128)
                __builtin_prefetch(next + j, 0, 0);
        }
        size_t pos = 0;
        for (; copy_bytes - pos >= 32; pos += 32)
            __builtin_memcpy(dst + pos, src + pos, 32);
        if (pos < copy_bytes)
            memcpy(dst + pos, src + pos, copy_bytes - pos);
    }
#ifdef DETHRACE_PS3_DIAGNOSTICS

    p08_convert += p08_us() - stamp;
#endif
#ifdef DETHRACE_PS3_DIAGNOSTICS
    stamp = p08_us();
#endif
    /* Fullscreen quad: two triangles. */
    rsxkit_vertex *vb = (rsxkit_vertex *)(mem + vb_pos);

    static const uint8_t corners[6][2] = {
        {0, 0}, {1, 0}, {1, 1},
        {0, 0}, {1, 1}, {0, 1}
    };

    memset(vb, 0, 6 * sizeof(*vb));

    for (int i = 0; i < 6; ++i) {
        float x = corners[i][0] * (float)w;
        float y = corners[i][1] * (float)h;

        vb[i].pos[0] = x;
        vb[i].pos[1] = y;
        vb[i].pos[2] = 0.5f;
        vb[i].pos[3] = 1.0f;

        vb[i].st[0] = x;
        vb[i].st[1] = y;

        memset(vb[i].rgba, 255, 4);
    }

    __sync_synchronize();

    rsxkit_draw draw;
    memset(&draw, 0, sizeof(draw));

    draw.ntex = 1;
    draw.blend = RSXKIT_BLEND_OFF;
    draw.cull = RSXKIT_CULL_NONE;
    draw.depth = 0;
    draw.alpha_ref = 128;

    draw.scissor[0] = (float)x0;
    draw.scissor[1] = (float)y0;
    draw.scissor[2] = (float)x1;
    draw.scissor[3] = (float)y1;

    draw.tex[0] = (rsxkit_texture){
        .offset = self->asBack.rsx_hud_offset + slot_offset,
        .pitch = pitch,
        .width = tw,
        .height = th,
        .location = RSXKIT_MEM_MAIN,
        .format = RSXKIT_RGB565,
        .remap = RSXKIT_REMAP_HUD565,
        .wrap_s = RSXKIT_WRAP_CLAMP,
        .wrap_t = RSXKIT_WRAP_CLAMP,
        .filter = RSXKIT_FILTER_NEAREST,
        .xf = {
            1.0f / tw,
            1.0f / th,
            0.0f,
            0.0f
        }
    };

    for (int c = 0; c < 4; ++c)
        draw.k[RSXKIT_K_T0][1][c] = 1.0f;

    if (p31_submit(self, &draw, slot) != BRE_OK) return BRE_FAIL;
    if (p31.capture == self) {
        p31.owner = self;
        p31.slot = slot;
        p31.draw = draw;
    }
    self->asBack.rsx_hud_slot = (slot + 1u) % slots;
#ifdef DETHRACE_PS3_DIAGNOSTICS

    p08_submit += p08_us() - stamp;
#endif
#ifdef DETHRACE_PS3_DIAGNOSTICS
    stamp = p08_us();
#endif
    /* Reset CPU overlay to transparent purple. */
    for (uint32_t y = y0; y < y1; ++y) {
        uint16_t *row = (uint16_t *)(
            (uint8_t *)self->asBack.lockedPixels +
            y * self->pm_row_bytes);

        /* Pixels outside this span were already transparent. */
        for (uint32_t x = row_left[y]; x < row_right[y]; ++x)
            row[x] = 0xF81F;
    }
#ifdef DETHRACE_PS3_DIAGNOSTICS

    p08_clear += p08_us() - stamp;
#endif
    p13_clean(self);
    self->asBack.possiblyDirty = self->asBack.locked;

    return BRE_OK;
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, directLock)(
    br_device_pixelmap* self, br_boolean block) {

    (void)block;

    if (self->use_type != BRT_OFFSCREEN ||
        self->sub_pixelmap ||
        self->pm_type != BR_PMT_RGB_565)
        return BRE_UNSUPPORTED;

    if (self->asBack.locked)
        return BRE_OK;

    if (!self->asBack.lockedPixels) {
        size_t bytes = (size_t)self->pm_height *
                       self->pm_row_bytes;

        self->asBack.lockedPixels =
            BrMemAllocate(bytes, BR_MEMORY_PIXELS);

        if (!self->asBack.lockedPixels)
            return BRE_FAIL;

        uint16_t *pixels = self->asBack.lockedPixels;

        for (size_t i = 0; i < bytes / 2; ++i)
            pixels[i] = 0xF81F;
    }

    if (self == p13_owner) p13_unknown = 1;
    self->pm_pixels = self->asBack.lockedPixels;
    self->asBack.locked = 1;
    self->asBack.possiblyDirty = 1;

    return BRE_OK;
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_gl, directUnlock)(
    br_device_pixelmap* self) {

    if (self->use_type != BRT_OFFSCREEN ||
        self->sub_pixelmap)
        return BRE_UNSUPPORTED;

    if (!self->asBack.locked)
        return BRE_OK;

    if (self == p13_owner) p13_unknown = 1;
    self->pm_pixels = NULL;
    self->asBack.possiblyDirty = 1;
    self->asBack.locked = 0;

    return BRE_OK;
}

/* Draw the original black, half-opacity HUD rectangle without a
 * BRender scene. Flush pending CPU pixels first to preserve ordering. */
int RSXDimRectangle(br_pixelmap* pm, int left, int top, int right, int bottom)
{
    br_device_pixelmap* self = (br_device_pixelmap*)pm;
    if (!self || self->dispatch != &devicePixelmapDispatch ||
        self->use_type != BRT_OFFSCREEN || self->sub_pixelmap ||
        self->pm_type != BR_PMT_RGB_565 || !self->asBack.rsx_target ||
        self->pm_origin_x || self->pm_origin_y)
        return 0;

    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > self->pm_width) right = self->pm_width;
    if (bottom > self->pm_height) bottom = self->pm_height;
    if (right <= left || bottom <= top) return 1;

    if (self->dispatch->_flush(self) != BRE_OK) return 0;

    br_device* dev = self->device;
    uint32_t span = (6u * sizeof(rsxkit_vertex) + 127u) & ~127u;
    if (!dev->rsx_transfer_mem ||
        dev->rsx_transfer_cursor > dev->rsx_transfer_size ||
        span > dev->rsx_transfer_size - dev->rsx_transfer_cursor) {
        if (rsx_transfer_prepare(dev, 0x400000u) != BRE_OK) return 0;
    } else if (!dev->rsx_transfer_cursor && dev->rsx_transfer_fence) {
        rsxkit_fence_wait(dev->rsx_transfer_fence);
        dev->rsx_transfer_fence = 0;
    }
    uint32_t pos = dev->rsx_transfer_cursor;
    dev->rsx_transfer_cursor += span;
    rsxkit_vertex* v = (rsxkit_vertex*)((uint8_t*)dev->rsx_transfer_mem + pos);
    const int xy[6][2] = {{left,top},{right,top},{right,bottom},
                         {left,top},{right,bottom},{left,bottom}};
    memset(v, 0, 6u * sizeof(*v));
    for (int i = 0; i < 6; ++i) {
        v[i].pos[0] = xy[i][0];
        v[i].pos[1] = xy[i][1];
        v[i].pos[2] = 0.5f;
        v[i].pos[3] = 1.0f;
        memset(v[i].rgba, 255, 4);
    }
    __sync_synchronize();
    rsxkit_draw draw;
    memset(&draw, 0, sizeof(draw));
    draw.blend = RSXKIT_BLEND_ALPHA;
    draw.cull = RSXKIT_CULL_NONE;
    draw.scissor[0] = left;
    draw.scissor[1] = top;
    draw.scissor[2] = right;
    draw.scissor[3] = bottom;
    draw.k[RSXKIT_K_ONE][0][3] = 0.5f;
    if (rsxkit_bind(self->asBack.rsx_target, NULL,
                    self->pm_width, self->pm_height) != RSXKIT_OK) return 0;
    rsxkit_brender_mvp(NULL);
    rsxkit_brender_light(0, 0, 1, 1, 0, 0);
    rsxkit_brender_specular(0.0f, 16.0f);
    rsxkit_normals(0, RSXKIT_MEM_MAIN, 0);
    rsxkit_indices_disable();
    rsxkit_vertices_color_aux(0);
    rsxkit_affine_shade(0);
    rsxkit_vertices(dev->rsx_transfer_offset + pos, RSXKIT_MEM_MAIN);
    rsxkit_draw_triangles(&draw, 0, 6);
    dev->rsx_transfer_fence = rsxkit_fence();
    return 1;
}

/*
 * Default dispatch table for device pixelmap
 */
static const struct br_device_pixelmap_dispatch devicePixelmapDispatch = {
    .__reserved0 = NULL,
    .__reserved1 = NULL,
    .__reserved2 = NULL,
    .__reserved3 = NULL,
    ._free = BR_CMETHOD_REF(br_device_pixelmap_gl, free),
    ._identifier = BR_CMETHOD_REF(br_device_pixelmap_gl, identifier),
    ._type = BR_CMETHOD_REF(br_device_pixelmap_gl, type),
    ._isType = BR_CMETHOD_REF(br_device_pixelmap_gl, isType),
    ._device = BR_CMETHOD_REF(br_device_pixelmap_gl, device),
    ._space = BR_CMETHOD_REF(br_device_pixelmap_gl, space),

    ._templateQuery = BR_CMETHOD_REF(br_device_pixelmap_gl, templateQuery),
    ._query = BR_CMETHOD_REF(br_object, query),
    ._queryBuffer = BR_CMETHOD_REF(br_object, queryBuffer),
    ._queryMany = BR_CMETHOD_REF(br_object, queryMany),
    ._queryManySize = BR_CMETHOD_REF(br_object, queryManySize),
    ._queryAll = BR_CMETHOD_REF(br_object, queryAll),
    ._queryAllSize = BR_CMETHOD_REF(br_object, queryAllSize),

    ._validSource = BR_CMETHOD_REF(br_device_pixelmap_mem, validSource),
    ._resize = BR_CMETHOD_REF(br_device_pixelmap_gl, resize),
    ._match = BR_CMETHOD_REF(br_device_pixelmap_gl, match),
    ._allocateSub = BR_CMETHOD_REF(br_device_pixelmap_gl, allocateSub),

    ._copy = BR_CMETHOD_REF(br_device_pixelmap_gen, copy),
    ._copyTo = BR_CMETHOD_REF(br_device_pixelmap_gen, copyTo),
    ._copyFrom = BR_CMETHOD_REF(br_device_pixelmap_gen, copyFrom),
    ._fill = BR_CMETHOD_REF(br_device_pixelmap_gen, fill),
    ._doubleBuffer = BR_CMETHOD_REF(br_device_pixelmap_fail, doubleBuffer),

    ._copyDirty = BR_CMETHOD_REF(br_device_pixelmap_gen, copyDirty),
    ._copyToDirty = BR_CMETHOD_REF(br_device_pixelmap_gen, copyToDirty),
    ._copyFromDirty = BR_CMETHOD_REF(br_device_pixelmap_gen, copyFromDirty),
    ._fillDirty = BR_CMETHOD_REF(br_device_pixelmap_gen, fillDirty),
    ._doubleBufferDirty = BR_CMETHOD_REF(br_device_pixelmap_gen, doubleBufferDirty),

    ._rectangle = BR_CMETHOD_REF(br_device_pixelmap_gen, rectangle),
    ._rectangle2 = BR_CMETHOD_REF(br_device_pixelmap_gen, rectangle2),
    ._rectangleCopy = BR_CMETHOD_REF(br_device_pixelmap_gl, rectangleCopy),
    ._rectangleCopyTo = BR_CMETHOD_REF(br_device_pixelmap_gl, rectangleCopyTo),
    ._rectangleCopyFrom = BR_CMETHOD_REF(br_device_pixelmap_gl, rectangleCopyFrom),
    ._rectangleStretchCopy = BR_CMETHOD_REF(br_device_pixelmap_gl, rectangleStretchCopy),
    ._rectangleStretchCopyTo = BR_CMETHOD_REF(br_device_pixelmap_gl, rectangleStretchCopyTo),
    ._rectangleStretchCopyFrom = BR_CMETHOD_REF(br_device_pixelmap_gl, rectangleStretchCopyFrom),
    ._rectangleFill = BR_CMETHOD_REF(br_device_pixelmap_gl, rectangleFill),
    ._pixelSet = BR_CMETHOD_REF(br_device_pixelmap_mem, pixelSet),
    ._line = BR_CMETHOD_REF(br_device_pixelmap_mem, line),
    ._copyBits = BR_CMETHOD_REF(br_device_pixelmap_fail, copyBits),

    ._text = BR_CMETHOD_REF(br_device_pixelmap_gl, text),
    ._textBounds = BR_CMETHOD_REF(br_device_pixelmap_gen, textBounds),

    ._rowSize = BR_CMETHOD_REF(br_device_pixelmap_fail, rowSize),
    ._rowQuery = BR_CMETHOD_REF(br_device_pixelmap_fail, rowQuery),
    ._rowSet = BR_CMETHOD_REF(br_device_pixelmap_fail, rowSet),

    ._pixelQuery = BR_CMETHOD_REF(br_device_pixelmap_fail, pixelQuery),
    ._pixelAddressQuery = BR_CMETHOD_REF(br_device_pixelmap_fail, pixelAddressQuery),

    ._pixelAddressSet = BR_CMETHOD_REF(br_device_pixelmap_fail, pixelAddressSet),
    ._originSet = BR_CMETHOD_REF(br_device_pixelmap_mem, originSet),

    ._flush = BR_CMETHOD_REF(br_device_pixelmap_gl, flush),
    ._synchronise = BR_CMETHOD_REF(br_device_pixelmap_fail, synchronise),
    ._directLock = BR_CMETHOD_REF(br_device_pixelmap_gl, directLock),
    ._directUnlock = BR_CMETHOD_REF(br_device_pixelmap_gl, directUnlock),
    ._getControls = BR_CMETHOD_REF(br_device_pixelmap_fail, getControls),
    ._setControls = BR_CMETHOD_REF(br_device_pixelmap_fail, setControls)
};
