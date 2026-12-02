/*
 * Stored buffer methods
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <rsx/rsx.h>
#include <rsx/mm.h>
#include <rsxkit/rsxkit.h>


#include "brassert.h"
#include "drv.h"

/*
 * Default dispatch table for primitive state (defined at end of file)
 */
static struct br_buffer_stored_dispatch bufferStoredDispatch;

/*
 * Primitive state info. template
 */
#define F(f) offsetof(struct br_buffer_stored, f)

static struct br_tv_template_entry bufferStoredTemplateEntries[] = {
    { BRT(IDENTIFIER_CSTR), F(identifier), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY },
    { DEV(OPENGL_TEXTURE_U32), F(gl_tex), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY }
};

#undef F

/*
 * Set up a static device object
 */
struct br_buffer_stored* BufferStoredGLAllocate(br_renderer* renderer, br_token use, struct br_device_pixelmap* pm,
    br_token_value* tv) {
    struct br_buffer_stored* self;
    char* ident;

    switch (use) {

    case BRT_TEXTURE_O:
    case BRT_COLOUR_MAP_O:
        ident = "Colour-Map";
        break;

        // case BRT_INDEX_SHADE_O:
        //     ident = "Shade-Table";
        //     break;

        // case BRT_INDEX_BLEND_O:
        //     ident = "Blend-Table";
        //     break;

        // case BRT_SCREEN_DOOR_O:
        //     ident = "Screendoor-Table";
        //     break;

        // case BRT_INDEX_LIGHT_O:
        //     ident = "Lighting-Table";
        //     break;

        // case BRT_BUMP_O:
        //     ident = "Bump-Map";
        //     break;

        // case BRT_UNKNOWN:
        //     ident = "Unknown";
        //     break;

    default:
        return NULL;
    }

    self = BrResAllocate(renderer, sizeof(*self), BR_MEMORY_OBJECT);
    if (self == NULL)
        return NULL;

    memset(self, 0, sizeof(*self));

    self->dispatch = &bufferStoredDispatch;
    self->identifier = ident;
    self->device = ObjectDevice(renderer);
    self->renderer = renderer;
    self->gl_tex = 0;
    self->templates = BrTVTemplateAllocate(self, (br_tv_template_entry*)bufferStoredTemplateEntries,
        BR_ASIZE(bufferStoredTemplateEntries));

    if (BufferStoredUpdate(self, pm, tv) != BRE_OK) {
        BrResFreeNoCallback(self);
        return NULL;
    }

    ObjectContainerAddFront(renderer, (br_object*)self);

    return self;
}


static void release_rsx_texture(br_buffer_stored* self)
{
    if (self->rsx_texture_mem != NULL) {
        rsxkit_finish();
        rsxFree(self->rsx_texture_mem);
    }

    self->rsx_texture_mem = NULL;
    self->rsx_texture_size = 0;
    self->rsx_texture_valid = BR_FALSE;

    memset(&self->rsx_texture, 0,
           sizeof(self->rsx_texture));
}


static br_error update_rsx_texture(
    br_buffer_stored* self,
    br_pixelmap* pm)
{
    if (!pm || !pm->pixels ||
        (pm->flags & BR_PMF_NO_ACCESS))
        return BRE_FAIL;

    if (pm->type != BR_PMT_RGB_565 &&
        pm->type != BR_PMT_INDEX_8)
        return BRE_FAIL;

    const int indexed =
        pm->type == BR_PMT_INDEX_8;

    const int src_bpp = indexed ? 1 : 2;

    br_pixelmap* palette = NULL;
    br_device_clut* clut = NULL;

    br_colour colours[256];

    if (indexed) {

        palette = pm->map;

        if (palette) {

            if (!palette->pixels ||
                (palette->flags & BR_PMF_NO_ACCESS) ||
                palette->type != BR_PMT_RGBX_888 ||
                !((palette->width == 1 &&
                   palette->height >= 256) ||
                  (palette->width >= 256 &&
                   palette->height == 1)))
                return BRE_FAIL;

            for (int i = 0; i < 256; ++i) {

                int px = palette->base_x;
                int py = palette->base_y;

                if (palette->width == 1)
                    py += i;
                else
                    px += i;

                const uint8_t* entry =
                    (const uint8_t*)palette->pixels +
                    (ptrdiff_t)py * palette->row_bytes +
                    (ptrdiff_t)px * 4;

                memcpy(&colours[i], entry, 4);
            }

        } else {

            clut = self->device->clut;

            if (!clut)
                return BRE_FAIL;

            memcpy(colours, clut->entries,
                   sizeof(colours));
        }
    }

    uint32_t w = pm->width;
    uint32_t h = pm->height;

    if (!w || !h || w > 4096 || h > 4096)
        return BRE_FAIL;

    uint32_t pitch = (w * 4u + 63u) & ~63u;
    uint32_t size = pitch * h;

    void* mem = self->rsx_texture_mem;
    uint32_t offset = self->rsx_texture.offset;

    br_boolean reuse =
        mem != NULL &&
        self->rsx_texture_size == size &&
        self->rsx_texture.width == w &&
        self->rsx_texture.height == h;

    if (reuse) {
        rsxkit_finish();
    } else {
        mem = rsxMemalign(128, size);

        if (!mem)
            return BRE_FAIL;

        if (rsxAddressToOffset(mem, &offset) != 0) {
            rsxFree(mem);
            return BRE_FAIL;
        }
    }

    memset(mem, 0, size);

    for (uint32_t y = 0; y < h; ++y) {

        const uint8_t* src =
            (const uint8_t*)pm->pixels +
            ((ptrdiff_t)pm->base_y + y) *
                pm->row_bytes +
            (ptrdiff_t)pm->base_x * src_bpp;

        uint8_t* dst =
            (uint8_t*)mem + y * pitch;

        for (uint32_t x = 0; x < w; ++x) {

            if (indexed) {

                br_colour c = colours[src[x]];

                dst[x * 4 + 0] = BR_RED(c);
                dst[x * 4 + 1] = BR_GRN(c);
                dst[x * 4 + 2] = BR_BLU(c);

            } else {

                uint16_t pixel;
                memcpy(&pixel, src + x * 2, 2);

                uint8_t r = (pixel >> 11) & 31;
                uint8_t g = (pixel >> 5) & 63;
                uint8_t b = pixel & 31;

                dst[x * 4 + 0] = (r << 3) | (r >> 2);
                dst[x * 4 + 1] = (g << 2) | (g >> 4);
                dst[x * 4 + 2] = (b << 3) | (b >> 2);
            }

            /* Match BRender GL colour key: decoded RGB black. */
            dst[x * 4 + 3] = (dst[x * 4 + 0] == 0 &&
                              dst[x * 4 + 1] == 0 &&
                              dst[x * 4 + 2] == 0) ? 0 : 255;
        }
    }

    __sync_synchronize();

    if (!reuse)
        release_rsx_texture(self);

    self->rsx_texture_mem = mem;
    self->rsx_texture_size = size;

    memset(&self->rsx_texture, 0,
           sizeof(self->rsx_texture));

    self->rsx_texture.offset = offset;
    self->rsx_texture.pitch = pitch;
    self->rsx_texture.width = w;
    self->rsx_texture.height = h;
    self->rsx_texture.location = RSXKIT_MEM_LOCAL;
    self->rsx_texture.format = RSXKIT_RGBA8888;

    self->rsx_texture.wrap_s = RSXKIT_WRAP_REPEAT;
    self->rsx_texture.wrap_t = RSXKIT_WRAP_REPEAT;
    self->rsx_texture.filter = RSXKIT_FILTER_NEAREST;

    self->rsx_texture.xf[0] = 1.0f;
    self->rsx_texture.xf[1] = 1.0f;
    self->rsx_texture.xf[2] = 0.0f;
    self->rsx_texture.xf[3] = 0.0f;

    self->source = pm;
    self->source_flags = pm->flags;
    self->blended = BR_FALSE;
    self->paletted_source_dirty = BR_FALSE;
    self->palette_pointer = clut;
    self->palette_revision =
        clut ? clut->revision : 0;
    self->rsx_texture_valid = BR_TRUE;

    rsxkit_texture_sync();

    return BRE_OK;
}


br_error BufferStoredRSXRefresh(br_buffer_stored* self)
{
    if (!self || !self->source ||
        !self->rsx_texture_valid)
        return BRE_FAIL;

    if (self->source->type != BR_PMT_INDEX_8)
        return BRE_OK;

    br_device_clut* clut = NULL;

    if (!self->source->map) {

        clut = self->device->clut;

        if (!clut)
            return BRE_FAIL;
    }

    if (self->paletted_source_dirty ||
        self->palette_pointer != clut ||
        (clut &&
         self->palette_revision != clut->revision)) {

        return update_rsx_texture(
            self, self->source);
    }

    return BRE_OK;
}


static br_boolean is_compatible(br_buffer_stored* self, br_pixelmap* pm, GLenum internal_format) {
    if (self->source == NULL)
        return BR_FALSE;

    if (self->gl_tex == 0 || self->gl_internal_format == 0 || self->gl_format == 0 || self->gl_type == 0)
        return BR_FALSE;

    if (self->source->width != pm->width || self->source->height != pm->height)
        return BR_FALSE;

    if (self->gl_internal_format != internal_format)
        return BR_FALSE;

    return BR_TRUE;
}

static const char* gl_strerror(GLenum err) {
    static char errbuf[64];
    const char* s;

    switch (err) {
    case 0:
        s = "GL_NO_ERROR";
        break;
    case GL_INVALID_ENUM:
        s = "GL_INVALID_ENUM";
        break;
    case GL_INVALID_VALUE:
        s = "GL_INVALID_VALUE";
        break;
    case GL_INVALID_OPERATION:
        s = "GL_INVALID_OPERATION";
        break;
    case GL_INVALID_FRAMEBUFFER_OPERATION:
        s = "GL_INVALID_FRAMEBUFFER_OPERATION";
        break;
    case GL_OUT_OF_MEMORY:
        s = "GL_OUT_OF_MEMORY";
        break;
    default:
        s = NULL;
    }

    if (s != NULL)
        BrSprintfN(errbuf, sizeof(errbuf) - 1, "error %d (%s)", err, s);
    else
        BrSprintfN(errbuf, sizeof(errbuf) - 1, "error %d", err);

    errbuf[sizeof(errbuf) - 1] = '\0';
    return errbuf;
}

#include <stdio.h>

static br_error updateMemory(
    br_buffer_stored* self,
    br_pixelmap* pm)
{
    if (pm == NULL)
        return BRE_FAIL;

    switch (pm->type) {

    case BR_PMT_RGB_565:
    case BR_PMT_INDEX_8:
        return update_rsx_texture(self, pm);

    default:
        return BRE_FAIL;
    }
}

static br_error BR_CMETHOD_DECL(br_buffer_stored_gl, update)(struct br_buffer_stored* self,
    struct br_device_pixelmap* pm, br_token_value* tv) {
    br_device* pm_device;
    (void)tv;

    if (pm->pm_type != BR_PMT_INDEX_8 && pm->pm_type != BR_PMT_RGB_565) {
        return BRE_FAIL;
    }

    /*
     * Find out where the pixelmap comes from
     */
    pm_device = ObjectDevice(pm);
    if (pm_device == NULL) {
        return updateMemory(self, (br_pixelmap*)pm);
    } else if (pm_device == self->device) {
        /* Native render-target textures: not implemented yet. */
        return BRE_FAIL;
    } else {
        /*
         * The pixelmap is from another device, we can't use it
         */
        return BRE_FAIL;
    }
}

static void BR_CMETHOD_DECL(br_buffer_stored_gl, free)(br_object* _self) {
    br_buffer_stored* self = (br_buffer_stored*)_self;

    release_rsx_texture(self);
    self->gl_tex = 0;

    ObjectContainerRemove(self->renderer, (br_object*)self);

    BrResFreeNoCallback(self);
}

static const char* BR_CMETHOD_DECL(br_buffer_stored_gl, identifier)(br_object* self) {
    return ((br_buffer_stored*)self)->identifier;
}

static br_token BR_CMETHOD_DECL(br_buffer_stored_gl, type)(br_object* self) {
    (void)self;
    return BRT_BUFFER_STORED;
}

static br_boolean BR_CMETHOD_DECL(br_buffer_stored_gl, isType)(br_object* self, br_token t) {
    (void)self;
    return (t == BRT_BUFFER_STORED) || (t == BRT_OBJECT);
}

static br_device* BR_CMETHOD_DECL(br_buffer_stored_gl, device)(br_object* self) {
    return ((br_buffer_stored*)self)->device;
}

static br_size_t BR_CMETHOD_DECL(br_buffer_stored_gl, space)(br_object* self) {
    return BrResSizeTotal(self);
}

static struct br_tv_template* BR_CMETHOD_DECL(br_buffer_stored_gl, templateQuery)(br_object* _self) {
    return ((br_buffer_stored*)_self)->templates;
}

GLuint BufferStoredGLGetTexture(br_buffer_stored* self) {
    if (self->source == NULL)
        return self->gl_tex;

    if (ObjectDevice(self->source) == self->device) {
        br_device_pixelmap* pm = (br_device_pixelmap*)self->source;
        switch (pm->use_type) {
        case BRT_NONE:
        default:
            return 0;

        case BRT_OFFSCREEN:
            return pm->asBack.glTex;

        case BRT_DEPTH:
            return pm->asDepth.glDepth;
        }
    }

    return self->gl_tex;
}

/*
 * Default dispatch table for device
 */
static struct br_buffer_stored_dispatch bufferStoredDispatch = {
    .__reserved0 = NULL,
    .__reserved1 = NULL,
    .__reserved2 = NULL,
    .__reserved3 = NULL,
    ._free = BR_CMETHOD_REF(br_buffer_stored_gl, free),
    ._identifier = BR_CMETHOD_REF(br_buffer_stored_gl, identifier),
    ._type = BR_CMETHOD_REF(br_buffer_stored_gl, type),
    ._isType = BR_CMETHOD_REF(br_buffer_stored_gl, isType),
    ._device = BR_CMETHOD_REF(br_buffer_stored_gl, device),
    ._space = BR_CMETHOD_REF(br_buffer_stored_gl, space),

    ._templateQuery = BR_CMETHOD_REF(br_buffer_stored_gl, templateQuery),
    ._query = BR_CMETHOD_REF(br_object, query),
    ._queryBuffer = BR_CMETHOD_REF(br_object, queryBuffer),
    ._queryMany = BR_CMETHOD_REF(br_object, queryMany),
    ._queryManySize = BR_CMETHOD_REF(br_object, queryManySize),
    ._queryAll = BR_CMETHOD_REF(br_object, queryAll),
    ._queryAllSize = BR_CMETHOD_REF(br_object, queryAllSize),

    ._update = BR_CMETHOD_REF(br_buffer_stored_gl, update),
};
