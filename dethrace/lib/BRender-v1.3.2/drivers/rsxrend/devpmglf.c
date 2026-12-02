#include <string.h>
#include <sys/systime.h>
#include <stdint.h>

extern void PS3_UDP_Log(const char*, ...);
#ifdef DETHRACE_PS3_DIAGNOSTICS
static uint64_t perf_us(void) {
    uint64_t sec, nsec;
    sysGetCurrentTime(&sec, &nsec);
    return sec * 1000000ULL + nsec / 1000ULL;
}
static uint64_t perf_copy, perf_begin, perf_present, perf_end;
static unsigned perf_count;
#endif

/*
 * Device pixelmap implementation, front/screen edition.
 */

#include "drv.h"
#include <brassert.h>

/*
 * Default dispatch table for device (defined at end of file)
 */
static const struct br_device_pixelmap_dispatch devicePixelmapFrontDispatch;

// static br_error custom_query(br_value* pvalue, void** extra, br_size_t* pextra_size, void* block, struct br_tv_template_entry* tep) {
//     const br_device_pixelmap* self = block;

//     switch (tep->token) {
//     case BRT_OPENGL_EXT_PROCS_P:
//         pvalue->p = (void*)&self->asFront.ext_procs;
//         break;
//     default:
//         return BRE_UNKNOWN;
//     }

//     return BRE_OK;
// }

// static const br_tv_custom custom = {
//     .query = custom_query,
//     .set = NULL,
//     .extra_size = NULL,
// };

/*
 * Device pixelmap info. template
 */
#define F(f) offsetof(br_device_pixelmap, f)
#define FF(f) offsetof(br_device_pixelmap, asFront.f)
static struct br_tv_template_entry devicePixelmapFrontTemplateEntries[] = {
    { BRT(WIDTH_I32), F(pm_width), BRTV_QUERY | BRTV_ALL, BRTV_CONV_I32_U16, 0 },
    { BRT(HEIGHT_I32), F(pm_height), BRTV_QUERY | BRTV_ALL, BRTV_CONV_I32_U16, 0 },
    { BRT(PIXEL_TYPE_U8), F(pm_type), BRTV_QUERY | BRTV_ALL, BRTV_CONV_I32_U8, 0 },
    { BRT(OUTPUT_FACILITY_O), F(output_facility), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { BRT(FACILITY_O), F(output_facility), BRTV_QUERY, BRTV_CONV_COPY, 0 },
    { BRT(IDENTIFIER_CSTR), F(pm_identifier), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { BRT(MSAA_SAMPLES_I32), F(msaa_samples), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { BRT(OPENGL_CALLBACKS_P), 0, BRTV_QUERY | BRTV_ALL, BRTV_CONV_DIRECT },
    { BRT(OPENGL_VERSION_CSTR), FF(gl_version), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { BRT(OPENGL_VENDOR_CSTR), FF(gl_vendor), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { BRT(OPENGL_RENDERER_CSTR), FF(gl_renderer), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },

    { DEV(OPENGL_NUM_EXTENSIONS_I32), FF(gl_num_extensions), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY, 0 },
    { DEV(OPENGL_EXTENSIONS_PL), FF(gl_extensions), BRTV_QUERY | BRTV_ALL, BRTV_CONV_LIST, 0 },
    {
        BRT_CLUT_O,
        0,
        F(clut),
        BRTV_QUERY | BRTV_ALL,
        BRTV_CONV_COPY,
    }
};
#undef FF
#undef F

struct pixelmapNewTokens {
    br_int_32 width;
    br_int_32 height;
    br_int_32 pixel_bits;
    br_uint_8 pixel_type;
    int msaa_samples;
    br_device_gl_callback_procs* callbacks;
    const char* vertex_shader;
    const char* fragment_shader;
};

#define F(f) offsetof(struct pixelmapNewTokens, f)
static struct br_tv_template_entry pixelmapNewTemplateEntries[] = {
    { BRT(WIDTH_I32), F(width), BRTV_SET, BRTV_CONV_COPY },
    { BRT(HEIGHT_I32), F(height), BRTV_SET, BRTV_CONV_COPY },
    { BRT(PIXEL_BITS_I32), F(pixel_bits), BRTV_SET, BRTV_CONV_COPY },
    { BRT(PIXEL_TYPE_U8), F(pixel_type), BRTV_SET, BRTV_CONV_COPY },
    { BRT(MSAA_SAMPLES_I32), F(msaa_samples), BRTV_SET, BRTV_CONV_COPY },
    { BRT(OPENGL_CALLBACKS_P), F(callbacks), BRTV_SET, BRTV_CONV_COPY },
    { BRT(OPENGL_FRAGMENT_SHADER_STR), F(fragment_shader), BRTV_SET, BRTV_CONV_COPY }
};
#undef F





br_device_pixelmap* DevicePixelmapGLAllocateFront(br_device* dev, br_output_facility* outfcty, br_token_value* tv) {
    br_device_pixelmap* self;
    br_int_32 count;
    GLint red_bits = 0, grn_bits = 0, blu_bits = 0, alpha_bits = 0;
    struct pixelmapNewTokens pt = {
        .width = -1,
        .height = -1,
        .pixel_bits = -1,
        .pixel_type = BR_PMT_MAX,
        .msaa_samples = 0,
        .callbacks = NULL,
        .vertex_shader = NULL,
        .fragment_shader = NULL
    };
    char tmp[80];

    if (dev->templates.pixelmapNewTemplate == NULL) {
        dev->templates.pixelmapNewTemplate = BrTVTemplateAllocate(dev, pixelmapNewTemplateEntries,
            BR_ASIZE(pixelmapNewTemplateEntries));
    }

    BrTokenValueSetMany(&pt, &count, NULL, tv, dev->templates.pixelmapNewTemplate);

    if(pt.width <= 0 || pt.height <= 0)
        return NULL;

    if ((pt.pixel_type = DeviceGLTypeOrBits(pt.pixel_type, pt.pixel_bits)) == BR_PMT_MAX)
        return NULL;

    self = BrResAllocate(dev->res, sizeof(br_device_pixelmap), BR_MEMORY_OBJECT);

    if (!self)
        return NULL;

    memset(self, 0, sizeof(*self));

    BrSprintfN(tmp, sizeof(tmp) - 1, "RSX:Screen:%dx%d", pt.width, pt.height);
    self->pm_identifier = BrResStrDup(self, tmp);
    self->dispatch = &devicePixelmapFrontDispatch;
    self->device = dev;
    self->output_facility = outfcty;
    self->use_type = BRT_NONE;
    self->msaa_samples = pt.msaa_samples;
    self->screen = self;
    self->clut = dev->clut;

    self->pm_type = pt.pixel_type;
    self->pm_width = pt.width;
    self->pm_height = pt.height;
    self->pm_flags |= BR_PMF_NO_ACCESS;

    /*
     * Make a copy, so they can't switch things out from under us.
     */
    if (pt.callbacks != NULL)
        self->asFront.callbacks = *pt.callbacks;

    self->msaa_samples = 0;

    self->asFront.gl_version = BrResStrDup(self, "RSXKit");
    self->asFront.gl_vendor = BrResStrDup(self, "Sony / NVIDIA");
    self->asFront.gl_renderer = BrResStrDup(self, "PS3 RSX");

    self->asFront.gl_num_extensions = 0;
    self->asFront.gl_extensions = BrResAllocate(
        self, sizeof(char*), BR_MEMORY_DRIVER);
    self->asFront.gl_extensions[0] = NULL;

    self->asFront.num_refs = 0;
    self->asFront.tex_white = 0;
    self->asFront.tex_checkerboard = 0;

    self->asFront.rsx_screen_target =
        rsxkit_target_create(pt.width, pt.height);

    if (!self->asFront.rsx_screen_target) {

        BrLogPrintf(
            "RSXREND: Screen target allocation failed\n");

        BrResFreeNoCallback(self);
        return NULL;
    }

    BrLogPrintf(
        "RSXREND: Logical screen target created %dx%d\n",
        pt.width, pt.height);


    BrLogPrintf("RSXREND: Screen initialized %dx%d\n",
        pt.width, pt.height);

    ObjectContainerAddFront(self->output_facility, (br_object*)self);

    return self;
}

static void BR_CMETHOD_DECL(br_device_pixelmap_glf, free)(br_object* _self) {
    br_device_pixelmap* self = (br_device_pixelmap*)_self;

    //BrLogPrintf("GLREND: Freeing %s\n", self->pm_identifier);

    //UASSERT(self->asFront.num_refs == 0);






    ObjectContainerRemove(self->output_facility, (br_object*)self);

    if (self->asFront.rsx_screen_target) {

        rsxkit_target_destroy(
            self->asFront.rsx_screen_target);

        self->asFront.rsx_screen_target = NULL;
    }

    DevicePixelmapGLFree(self);

    BrResFreeNoCallback(self);
}

const char* BR_CMETHOD_DECL(br_device_pixelmap_glf, identifier)(br_object* self) {
    return ((br_device_pixelmap*)self)->pm_identifier;
}

br_token BR_CMETHOD_DECL(br_device_pixelmap_glf, type)(br_object* self) {
    (void)self;
    return BRT_DEVICE_PIXELMAP;
}

br_boolean BR_CMETHOD_DECL(br_device_pixelmap_glf, isType)(br_object* self, br_token t) {
    (void)self;
    return (t == BRT_DEVICE_PIXELMAP) || (t == BRT_OBJECT);
}

br_device* BR_CMETHOD_DECL(br_device_pixelmap_glf, device)(br_object* self) {
    (void)self;
    return ((br_device_pixelmap*)self)->device;
}

br_size_t BR_CMETHOD_DECL(br_device_pixelmap_glf, space)(br_object* self) {
    (void)self;
    return sizeof(br_device_pixelmap);
}

struct br_tv_template* BR_CMETHOD_DECL(br_device_pixelmap_glf, templateQuery)(br_object* _self) {
    br_device_pixelmap* self = (br_device_pixelmap*)_self;

    if (self->device->templates.devicePixelmapFrontTemplate == NULL)
        self->device->templates.devicePixelmapFrontTemplate = BrTVTemplateAllocate(
            self->device, devicePixelmapFrontTemplateEntries, BR_ASIZE(devicePixelmapFrontTemplateEntries));

    return self->device->templates.devicePixelmapFrontTemplate;
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_glf, resize)(
    br_device_pixelmap* self,
    br_int_32 width,
    br_int_32 height)
{
    if (!self ||
        width <= 0 || height <= 0 ||
        width > 4096 || height > 4096)
        return BRE_FAIL;

    if (self->pm_width == width &&
        self->pm_height == height &&
        self->asFront.rsx_screen_target)
        return BRE_OK;

    rsxkit_target* target =
        rsxkit_target_create(width, height);

    if (!target)
        return BRE_FAIL;

    if (self->asFront.rsx_screen_target)
        rsxkit_target_destroy(
            self->asFront.rsx_screen_target);

    self->asFront.rsx_screen_target = target;

    self->pm_width = width;
    self->pm_height = height;

    BrLogPrintf(
        "RSXREND: Logical screen resized %dx%d\n",
        width, height);

    return BRE_OK;
}


static br_error rsx_present_screen(
    br_device_pixelmap* self)
{
    static const rsxkit_view view = {
        RSXKIT_SCALE_FIT,
        RSXKIT_FILTER_NEAREST,
        0.0f
    };

    if (!self ||
        !self->asFront.rsx_screen_target ||
        rsxkit_lost())
        return BRE_FAIL;

#ifdef DETHRACE_PS3_DIAGNOSTICS
    uint64_t t0 = perf_us();
#endif
    rsxkit_frame_begin(0x000000);
#ifdef DETHRACE_PS3_DIAGNOSTICS
    uint64_t t1 = perf_us();
#endif

    rsxkit_target_present(
        self->asFront.rsx_screen_target,
        NULL,
        self->pm_width,
        self->pm_height,
        &view,
        NULL);

#ifdef DETHRACE_PS3_DIAGNOSTICS
    uint64_t t2 = perf_us();
#endif
    rsxkit_frame_end();
#ifdef DETHRACE_PS3_DIAGNOSTICS
    perf_begin += t1 - t0;
    perf_present += t2 - t1;
    perf_end += perf_us() - t2;
    if (++perf_count == 60) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("PRESENT: copy=%.2f begin=%.2f submit=%.2f end=%.2f ms (60 presents)\n",
            perf_copy / 60000.0, perf_begin / 60000.0,
            perf_present / 60000.0, perf_end / 60000.0);
#endif
        perf_copy = perf_begin = perf_present = perf_end = 0;
        perf_count = 0;
    }
#endif


    return rsxkit_lost() ? BRE_FAIL : BRE_OK;
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_glf, doubleBuffer)(
    br_device_pixelmap* self,
    br_device_pixelmap* src)
{
    if (!self || !src)
        return BRE_FAIL;

    if (self == src)
        return rsx_present_screen(self);

    if (ObjectDevice(src) != self->device)
        return BRE_UNSUPPORTED;

    if (self->use_type != BRT_NONE ||
        src->use_type != BRT_OFFSCREEN)
        return BRE_UNSUPPORTED;

    const br_rectangle dr = {
        0, 0,
        self->pm_width,
        self->pm_height
    };

    const br_rectangle sr = {
        0, 0,
        src->pm_width,
        src->pm_height
    };

#ifdef DETHRACE_PS3_DIAGNOSTICS
    uint64_t copy_start = perf_us();
#endif
    br_error err = rsx_copy_target_rectangle(
        self, src, &dr, &sr);
#ifdef DETHRACE_PS3_DIAGNOSTICS
    perf_copy += perf_us() - copy_start;
#endif

    if (err != BRE_OK)
        return err;

    return rsx_present_screen(self);
}


/*
 * Default dispatch table for device pixelmap
 */

br_error BR_CMETHOD_DECL(br_device_pixelmap_glf, rectangleCopy)(
    br_device_pixelmap* self,
    br_point* p,
    br_device_pixelmap* src,
    br_rectangle* sr)
{
    if (!self || !p || !src || !sr)
        return BRE_FAIL;

    if (ObjectDevice(src) != self->device)
        return BRE_UNSUPPORTED;

    if (sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    br_rectangle clipped;
    br_point dp;

    if (PixelmapRectangleClipTwo(
            &clipped, &dp, sr, p,
            (br_pixelmap*)self,
            (br_pixelmap*)src) == BR_CLIP_REJECT)
        return BRE_OK;

    const br_rectangle dr = {
        dp.x, dp.y,
        clipped.w, clipped.h
    };

    br_error err = rsx_copy_target_rectangle(
        self, src, &dr, &clipped);

    if (err != BRE_OK)
        return err;

    return rsx_present_screen(self);
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_glf, rectangleStretchCopy)(
    br_device_pixelmap* self,
    br_rectangle* dr,
    br_device_pixelmap* src,
    br_rectangle* sr)
{
    if (!self || !dr || !src || !sr)
        return BRE_FAIL;

    if (ObjectDevice(src) != self->device)
        return BRE_UNSUPPORTED;

    if (dr->w <= 0 || dr->h <= 0 ||
        sr->w <= 0 || sr->h <= 0)
        return BRE_OK;

    br_rectangle clipped_src;
    br_rectangle clipped_dst;

    if (PixelmapRectanglesClipTwo(
            &clipped_src, &clipped_dst,
            sr, dr,
            (br_pixelmap*)self,
            (br_pixelmap*)src) == BR_CLIP_REJECT)
        return BRE_OK;

    br_error err = rsx_copy_target_rectangle(
        self, src,
        &clipped_dst, &clipped_src);

    if (err != BRE_OK)
        return err;

    return rsx_present_screen(self);
}


br_error BR_CMETHOD_DECL(br_device_pixelmap_glf, rectangleFill)(
    br_device_pixelmap* self,
    br_rectangle* rect,
    br_uint_32 colour)
{
    if (!self || !rect ||
        !self->asFront.rsx_screen_target)
        return BRE_FAIL;

    if (self->pm_type != BR_PMT_RGB_565)
        return BRE_UNSUPPORTED;

    br_rectangle clipped;

    if (PixelmapRectangleClip(
            &clipped, rect,
            (br_pixelmap*)self) == BR_CLIP_REJECT)
        return BRE_OK;

    if (clipped.w <= 0 || clipped.h <= 0)
        return BRE_OK;

    uint16_t c = (uint16_t)colour;

    uint32_t r = (c >> 11) & 31u;
    uint32_t g = (c >> 5) & 63u;
    uint32_t b = c & 31u;

    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);

    uint32_t rgb = (r << 16) | (g << 8) | b;

    const float region[4] = {
        clipped.x,
        clipped.y,
        clipped.x + clipped.w,
        clipped.y + clipped.h
    };

    if (rsxkit_bind(
            self->asFront.rsx_screen_target,
            NULL,
            self->pm_width,
            self->pm_height) != RSXKIT_OK)
        return BRE_FAIL;

    rsxkit_clear(
        RSXKIT_CLEAR_COLOR,
        rgb,
        1.0f,
        region);

    return rsx_present_screen(self);
}

br_error BR_CMETHOD_DECL(br_device_pixelmap_glf, fill)(
    br_device_pixelmap* self,
    br_uint_32 colour)
{
    if (!self)
        return BRE_FAIL;

    br_rectangle rect = {
        -self->pm_origin_x,
        -self->pm_origin_y,
        self->pm_width,
        self->pm_height
    };

    return _M_br_device_pixelmap_glf_rectangleFill(
        self, &rect, colour);
}

static const struct br_device_pixelmap_dispatch devicePixelmapFrontDispatch = {
    .__reserved0 = NULL,
    .__reserved1 = NULL,
    .__reserved2 = NULL,
    .__reserved3 = NULL,
    ._free = BR_CMETHOD_REF(br_device_pixelmap_glf, free),
    ._identifier = BR_CMETHOD_REF(br_device_pixelmap_glf, identifier),
    ._type = BR_CMETHOD_REF(br_device_pixelmap_glf, type),
    ._isType = BR_CMETHOD_REF(br_device_pixelmap_glf, isType),
    ._device = BR_CMETHOD_REF(br_device_pixelmap_glf, device),
    ._space = BR_CMETHOD_REF(br_device_pixelmap_glf, space),

    ._templateQuery = BR_CMETHOD_REF(br_device_pixelmap_glf, templateQuery),
    ._query = BR_CMETHOD_REF(br_object, query),
    ._queryBuffer = BR_CMETHOD_REF(br_object, queryBuffer),
    ._queryMany = BR_CMETHOD_REF(br_object, queryMany),
    ._queryManySize = BR_CMETHOD_REF(br_object, queryManySize),
    ._queryAll = BR_CMETHOD_REF(br_object, queryAll),
    ._queryAllSize = BR_CMETHOD_REF(br_object, queryAllSize),

    ._validSource = BR_CMETHOD_REF(br_device_pixelmap_mem, validSource),
    ._resize = BR_CMETHOD_REF(br_device_pixelmap_glf, resize),
    ._match = BR_CMETHOD_REF(br_device_pixelmap_gl, match),
    ._allocateSub = BR_CMETHOD_REF(br_device_pixelmap_fail, allocateSub),

    ._copy = BR_CMETHOD_REF(br_device_pixelmap_fail, copy),
    ._copyTo = BR_CMETHOD_REF(br_device_pixelmap_fail, copyTo),
    ._copyFrom = BR_CMETHOD_REF(br_device_pixelmap_fail, copyFrom),
    ._fill = BR_CMETHOD_REF(br_device_pixelmap_glf, fill),
    ._doubleBuffer = BR_CMETHOD_REF(br_device_pixelmap_glf, doubleBuffer),

    ._copyDirty = BR_CMETHOD_REF(br_device_pixelmap_fail, copyDirty),
    ._copyToDirty = BR_CMETHOD_REF(br_device_pixelmap_fail, copyToDirty),
    ._copyFromDirty = BR_CMETHOD_REF(br_device_pixelmap_fail, copyFromDirty),
    ._fillDirty = BR_CMETHOD_REF(br_device_pixelmap_fail, fillDirty),
    ._doubleBufferDirty = BR_CMETHOD_REF(br_device_pixelmap_fail, doubleBufferDirty),

    ._rectangle = BR_CMETHOD_REF(br_device_pixelmap_fail, rectangle),
    ._rectangle2 = BR_CMETHOD_REF(br_device_pixelmap_fail, rectangle2),
    ._rectangleCopy = BR_CMETHOD_REF(br_device_pixelmap_glf, rectangleCopy),
    ._rectangleCopyTo = BR_CMETHOD_REF(br_device_pixelmap_fail, rectangleCopyTo),
    ._rectangleCopyFrom = BR_CMETHOD_REF(br_device_pixelmap_fail, rectangleCopyFrom),
    ._rectangleStretchCopy = BR_CMETHOD_REF(br_device_pixelmap_glf, rectangleStretchCopy),
    ._rectangleStretchCopyTo = BR_CMETHOD_REF(br_device_pixelmap_fail, rectangleStretchCopyTo),
    ._rectangleStretchCopyFrom = BR_CMETHOD_REF(br_device_pixelmap_fail, rectangleStretchCopyFrom),
    ._rectangleFill = BR_CMETHOD_REF(br_device_pixelmap_glf, rectangleFill),
    ._pixelSet = BR_CMETHOD_REF(br_device_pixelmap_fail, pixelSet),
    ._line = BR_CMETHOD_REF(br_device_pixelmap_fail, line),
    ._copyBits = BR_CMETHOD_REF(br_device_pixelmap_fail, copyBits),

    ._text = BR_CMETHOD_REF(br_device_pixelmap_fail, text),
    ._textBounds = BR_CMETHOD_REF(br_device_pixelmap_gen, textBounds),

    ._rowSize = BR_CMETHOD_REF(br_device_pixelmap_fail, rowSize),
    ._rowQuery = BR_CMETHOD_REF(br_device_pixelmap_fail, rowQuery),
    ._rowSet = BR_CMETHOD_REF(br_device_pixelmap_fail, rowSet),

    ._pixelQuery = BR_CMETHOD_REF(br_device_pixelmap_fail, pixelQuery),
    ._pixelAddressQuery = BR_CMETHOD_REF(br_device_pixelmap_fail, pixelAddressQuery),

    ._pixelAddressSet = BR_CMETHOD_REF(br_device_pixelmap_fail, pixelAddressSet),
    ._originSet = BR_CMETHOD_REF(br_device_pixelmap_mem, originSet),

    ._flush = BR_CMETHOD_REF(br_device_pixelmap_fail, flush),
    ._synchronise = BR_CMETHOD_REF(br_device_pixelmap_fail, synchronise),
    ._directLock = BR_CMETHOD_REF(br_device_pixelmap_fail, directLock),
    ._directUnlock = BR_CMETHOD_REF(br_device_pixelmap_fail, directUnlock),
    ._getControls = BR_CMETHOD_REF(br_device_pixelmap_fail, getControls),
    ._setControls = BR_CMETHOD_REF(br_device_pixelmap_fail, setControls)
};
