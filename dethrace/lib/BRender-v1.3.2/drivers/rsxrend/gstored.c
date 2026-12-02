/*
 * Geometry format for version 1 models
 */
#include "brassert.h"
#include "drv.h"
#include "formats.h"
#include "state.h"
#include <math.h>
#include <string.h>
#include <stdint.h>
#include <rsx/rsx.h>
#include <rsx/mm.h>
#include <rsxkit/rsxkit.h>


/*
 * Default dispatch table for geometry type (defined at and of file)
 */
static const struct br_geometry_stored_dispatch geometryStoredDispatch;

/*
 * Geometry format info. template
 */
#define F(f) offsetof(br_geometry_stored, f)

static struct br_tv_template_entry templateEntries[] = {
    { BRT(IDENTIFIER_CSTR), F(identifier), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY },
    { BRT(GEOMETRY_V1_MODEL), F(gv1model), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY },
    { BRT(SHARED_B), F(shared), BRTV_QUERY | BRTV_ALL, BRTV_CONV_COPY },
};
#undef F


static void release_rsx_geometry(br_geometry_stored* self)
{
    if (self->rsx_vertices_mem ||
        self->rsx_normals_mem ||
        self->rsx_indices_mem) {

        rsxkit_finish();

        if (self->rsx_vertices_mem)
            rsxFree(self->rsx_vertices_mem);

        if (self->rsx_normals_mem)
            rsxFree(self->rsx_normals_mem);

        if (self->rsx_indices_mem)
            rsxFree(self->rsx_indices_mem);
    }

    self->rsx_vertices_mem = NULL;
    self->rsx_normals_mem = NULL;
    self->rsx_indices_mem = NULL;

    self->rsx_vertices_offset = 0;
    self->rsx_normals_offset = 0;
    self->rsx_indices_offset = 0;

    self->rsx_vertex_count = 0;
    self->rsx_index_count = 0;
}

static br_boolean build_rsx_geometry(
    br_geometry_stored* self,
    const struct v11model* model)
{
    size_t total_vertices = 0;
    size_t total_indices = 0;

    for (br_uint_32 i = 0; i < model->ngroups; ++i) {
        total_vertices += model->groups[i].nvertices;
        total_indices += (size_t)model->groups[i].nfaces * 3;
    }

    if (!total_vertices || !total_indices)
        return BR_FALSE;

    if (total_vertices > UINT32_MAX / sizeof(rsxkit_vertex) ||
        total_vertices > UINT32_MAX / (3 * sizeof(float)) ||
        total_indices > UINT32_MAX / sizeof(uint32_t))
        return BR_FALSE;

    self->rsx_vertices_mem =
        rsxMemalign(128, total_vertices * sizeof(rsxkit_vertex));

    self->rsx_normals_mem =
        rsxMemalign(128, total_vertices * 3 * sizeof(float));

    self->rsx_indices_mem =
        rsxMemalign(128, total_indices * sizeof(uint32_t));

    if (!self->rsx_vertices_mem ||
        !self->rsx_normals_mem ||
        !self->rsx_indices_mem)
        goto fail;

    if (rsxAddressToOffset(
            self->rsx_vertices_mem,
            &self->rsx_vertices_offset) != 0 ||
        rsxAddressToOffset(
            self->rsx_normals_mem,
            &self->rsx_normals_offset) != 0 ||
        rsxAddressToOffset(
            self->rsx_indices_mem,
            &self->rsx_indices_offset) != 0)
        goto fail;

    rsxkit_vertex* vertices = self->rsx_vertices_mem;
    float* normals = self->rsx_normals_mem;
    uint32_t* indices = self->rsx_indices_mem;

    uint32_t vertex_base = 0;
    uint32_t index_base = 0;

    for (br_uint_32 i = 0; i < model->ngroups; ++i) {

        const struct v11group* gp = model->groups + i;

        self->groups[i].group = model->groups + i;
        self->groups[i].count = (GLsizei)gp->nfaces * 3;

        self->groups[i].offset =
            (void*)(br_uintptr_t)
            ((size_t)index_base * sizeof(uint32_t));

        for (br_uint_32 v = 0; v < gp->nvertices; ++v) {

            uint32_t dst = vertex_base + v;
            rsxkit_vertex* out = vertices + dst;

            out->pos[0] = gp->position[v].v[0];
            out->pos[1] = gp->position[v].v[1];
            out->pos[2] = gp->position[v].v[2];
            out->pos[3] = 1.0f;

            out->st[0] = gp->map[v].v[0];
            out->st[1] = gp->map[v].v[1];

            br_colour c = gp->vertex_colours[v];

            out->rgba[0] = BR_RED(c);
            out->rgba[1] = BR_GRN(c);
            out->rgba[2] = BR_BLU(c);
            out->rgba[3] = BR_ALPHA(c);

            out->pad = 0;

            normals[dst * 3 + 0] = gp->normal[v].v[0];
            normals[dst * 3 + 1] = gp->normal[v].v[1];
            normals[dst * 3 + 2] = gp->normal[v].v[2];
        }

        for (br_uint_32 f = 0; f < gp->nfaces; ++f) {

            const br_vector3_u16* fp = gp->vertex_numbers + f;

            for (unsigned j = 0; j < 3; ++j) {

                if (fp->v[j] >= gp->nvertices)
                    goto fail;

                indices[index_base++] =
                    vertex_base + fp->v[j];
            }
        }

        vertex_base += gp->nvertices;
    }

    self->rsx_vertex_count = vertex_base;
    self->rsx_index_count = index_base;

    __sync_synchronize();

    return BR_TRUE;

fail:
    release_rsx_geometry(self);
    return BR_FALSE;
}

br_geometry_stored* GeometryStoredGLAllocate(
    br_geometry_v1_model* gv1model,
    const char* id,
    br_renderer* r,
    struct v11model* model)
{
    br_geometry_stored* self;

    (void)r;

    if (!model || !model->groups || !model->ngroups)
        return NULL;

    self = BrResAllocate(
        gv1model->renderer_facility->object_list,
        sizeof(*self),
        BR_MEMORY_OBJECT);

    if (!self)
        return NULL;

    memset(self, 0, sizeof(*self));

    self->dispatch = &geometryStoredDispatch;
    self->identifier = id;
    self->device = gv1model->device;
    self->gv1model = gv1model;
    self->model = model;
    self->shared = BR_TRUE;

    self->groups = BrResAllocate(
        self,
        sizeof(gl_groupinfo) * model->ngroups,
        BR_MEMORY_OBJECT_DATA);

    if (!self->groups) {
        BrResFreeNoCallback(self);
        return NULL;
    }

    memset(self->groups, 0,
        sizeof(gl_groupinfo) * model->ngroups);

    if (!build_rsx_geometry(self, model)) {
        BrResFreeNoCallback(self);
        return NULL;
    }

    ObjectContainerAddFront(
        gv1model->renderer_facility,
        (br_object*)self);

    return self;
}

static void BR_CMETHOD(br_geometry_stored_gl, free)(
    br_object* _self)
{
    br_geometry_stored* self =
        (br_geometry_stored*)_self;

    ObjectContainerRemove(
        self->gv1model->renderer_facility,
        (br_object*)self);

    release_rsx_geometry(self);

    BrResFreeNoCallback(self);
}

static char* BR_CMETHOD(br_geometry_stored_gl, identifier)(br_object* self) {
    return ((br_geometry_stored*)self)->identifier;
}

static br_device* BR_CMETHOD(br_geometry_stored_gl, device)(br_object* self) {
    return ((br_geometry_stored*)self)->device;
}

static br_token BR_CMETHOD(br_geometry_stored_gl, type)(br_object* self) {
    return BRT_GEOMETRY_STORED;
}

static br_boolean BR_CMETHOD(br_geometry_stored_gl, isType)(br_object* self, br_token t) {
    return (t == BRT_GEOMETRY_STORED) || (t == BRT_GEOMETRY) || (t == BRT_OBJECT);
}

static br_int_32 BR_CMETHOD(br_geometry_stored_gl, space)(br_object* self) {
    return sizeof(br_geometry_stored);
}

static struct br_tv_template* BR_CMETHOD(br_geometry_stored_gl, templateQuery)(br_object* _self) {
    br_geometry_stored* self = (br_geometry_stored*)_self;

    if (self->device->templates.geometryStoredTemplate == NULL) {
        self->device->templates.geometryStoredTemplate = BrTVTemplateAllocate(self->device, templateEntries,
            BR_ASIZE(templateEntries));
    }

    return self->device->templates.geometryStoredTemplate;
}

static br_primitive* heapPrimitiveAdd(br_primitive_heap* heap, br_token type) {
    br_primitive* p = (br_primitive*)heap->current;

    ASSERT_MESSAGE("Out of heap space", p != NULL);

    p->type = type;

    heap->current += sizeof(br_primitive);
    return p;
}

enum {
    RM_FORCE_BACK = 0,
    RM_OPAQUE = 1,
    RM_TRANS = 2,
    RM_FORCE_FRONT = 3,
    RM_MAX = 4,
};

static int get_render_mode(const state_stack* state) {
    if (state->valid & MASK_STATE_SURFACE) {
        if (state->surface.force_back)
            return RM_FORCE_BACK;

        if (state->surface.force_front)
            return RM_FORCE_FRONT;

        /* Transparent? Defer. */
        if (state->surface.opacity < BR_SCALAR(1.0f))
            return RM_TRANS;
    }

    if (state->valid & MASK_STATE_PRIMITIVE) {
        /* Blend flags set? Defer.*/
        if (state->prim.flags & PRIMF_BLEND)
            return RM_TRANS;

        /* Has a blend table? Defer. */
        if (state->prim.index_blend != NULL)
            return RM_TRANS;

        if (state->prim.colour_map && state->prim.colour_map->source) {
            /* Keyed transparency? Defer. */
            if (state->prim.colour_map->source->flags & BR_PMF_KEYED_TRANSPARENCY)
                return RM_TRANS;
        }
    }

    return RM_OPAQUE;
}

/*
 * Determine which bucket to dump things into. At least four are needed
 * for the various render types.
 *
 * | Type        | Ratio | DT | Order |
 * |-------------|-------|----|-------|
 * | Force back  |  5%   |    | BtF   |
 * | Opaque      | 80%   | X  | FtB   |
 * | Transparent | 10%   | X  | BtF   |
 * | Force front |  5%   |    | BtF   |
 *
 * DT  = Depth Tested
 * BtF = Back-to-front
 * TtB = Front-to-back
 */
static br_uint_16 calculate_bucket(const br_order_table* ot, const state_stack* state, br_scalar* depth) {
    const br_scalar ratio_force_frontback = BR_SCALAR(0.05);
    const br_scalar ratio_transparent = BR_SCALAR(0.10);
    br_uint_16 count_forced, count_opaque, count_trans;
    int render_mode;
    br_scalar ot_size;
    br_uint_16 base, count;
    br_scalar tmp_depth;
    br_boolean force_btf = (state->valid & MASK_STATE_OUTPUT) && state->output.depth == NULL;

    ASSERT(BR_ADD(BR_MUL(ratio_force_frontback, BR_SCALAR(2)), ratio_transparent) < BR_SCALAR(1.0));

    render_mode = get_render_mode(state);

    /*
     * Case 1 - A single bucket.
     * Force back/front geometry to the back/front and pray
     * for the best
     */
    if (ot->size == 1) {
        if (render_mode == RM_FORCE_BACK)
            *depth = BR_SCALAR_MAX;
        else if (render_mode == RM_FORCE_FRONT)
            *depth = BR_SCALAR(0.0);
        return 0;
    }

    /*
     * Case 2 - 2 buckets.
     */
    if (ot->size == 2) {
        switch (render_mode) {
        case RM_FORCE_BACK:
            *depth = BR_SCALAR_MAX;
        case RM_OPAQUE:
        default:
            return 1;
        case RM_FORCE_FRONT:
            *depth = BR_SCALAR(0.0);
        case RM_TRANS:
            return 0;
        }
    }

    /*
     * Case 3 - 3 buckets.
     */
    if (ot->size == 3) {
        switch (render_mode) {
        case RM_FORCE_BACK:
            *depth = BR_SCALAR_MAX;
        case RM_OPAQUE:
        default:
            return 2;

        case RM_TRANS:
            return 1;
        case RM_FORCE_FRONT:
            return 0;
        }
    }

    /*
     * Case 4 - 4 buckets.
     */
    if (ot->size == 4) {
        switch (render_mode) {
        case RM_FORCE_BACK:
            return 3;
        case RM_OPAQUE:
        default:
            return 2;
        case RM_TRANS:
            return 1;
        case RM_FORCE_FRONT:
            return 0;
        }
    }

    /*
     * Case 5 - >4 buckets
     */
    ot_size = BR_SCALAR(ot->size);
    count_forced = (br_uint_16)ceilf(ot_size * ratio_force_frontback);
    count_trans = (br_uint_16)((float)(ot->size - (count_forced << 1)) - ceilf(ot_size * ratio_transparent));
    count_opaque = ot->size - count_trans - (count_forced << 1);

    ASSERT(count_forced + count_opaque + count_trans + count_forced == ot->size);

    tmp_depth = *depth;
    switch (render_mode) {
    case RM_FORCE_FRONT:
        base = 0;
        count = count_forced;
        break;
    case RM_TRANS:
        base = count_forced;
        count = count_opaque;
        break;
    case RM_OPAQUE:
    default:
        base = count_forced + count_trans;
        count = count_opaque;

        if (!force_btf)
            tmp_depth = -tmp_depth;
        break;
    case RM_FORCE_BACK:
        base = count_forced + count_trans + count_opaque;
        count = count_forced;
        break;
    }

    return base + BrZsPrimitiveBucketSelect(&tmp_depth, BR_PRIMITIVE_POINT, ot->min_z, ot->max_z, count, ot->type);
}

static br_boolean want_defer(const state_hidden* hidden) {
    if (hidden->type != BRT_BUCKET_SORT)
        return BR_FALSE;

    if (hidden->divert == BRT_NONE)
        return BR_FALSE;

    if (hidden->divert == BRT_ALL)
        return BR_TRUE;

    UASSERT(hidden->divert == BRT_BLENDED);

    return hidden->order_table != NULL && hidden->heap != NULL;
}

static br_error V1Model_RenderStored(struct br_geometry_stored* self, br_renderer* renderer, br_boolean on_screen, br_renderer_state_stored* default_state) {
    state_stack* state;
    br_primitive* prim;
    br_vector3 pos;
    br_boolean defer;
    br_scalar distance_from_zero;

    state = renderer->state.current;

    BrVector3Set(&pos, state->matrix.model_to_view.m[3][0], state->matrix.model_to_view.m[3][1],
        state->matrix.model_to_view.m[3][2]);
    distance_from_zero = BrVector3Length(&pos);

    defer = want_defer(&state->hidden);

    for (int i = 0; i < self->model->ngroups; ++i) {
        struct v11group* group = self->model->groups + i;
        gl_groupinfo* groupinfo = self->groups + i;
        br_renderer_state_stored* stored = (br_renderer_state_stored*)group->stored;

        /*
         * TODO: I *think* the group's material may change in between here and build_ibo()
         *  so always set this here.
         */
        groupinfo->stored = stored;
        groupinfo->default_state = default_state;

        if (defer) {
            br_order_table* ot = state->hidden.order_table;
            br_uint_16 bucket;
            state_stack* tmpstate;

            tmpstate = BrPoolBlockAllocate(renderer->state_pool);

            prim = heapPrimitiveAdd(state->hidden.heap, BRT_GEOMETRY_STORED);
            prim->stored = stored;
            prim->v[0] = self;
            prim->v[1] = tmpstate;
            prim->v[2] = groupinfo;

            *tmpstate = *state;

            /*
             * If the user set a function defer to them.
             */
            if (state->hidden.insert_fn != NULL) {
                state->hidden.insert_fn(prim, state->hidden.insert_arg1, state->hidden.insert_arg2,
                    state->hidden.insert_arg3, ot, &prim->depth);
                continue;
            }

            bucket = calculate_bucket(ot, stored ? &stored->state : state, &distance_from_zero);
            prim->depth = distance_from_zero;
            BrZsOrderTablePrimitiveInsert(ot, prim, bucket);
        } else {
            StoredGLRenderGroup(self, renderer, groupinfo);
        }
    }
    renderer->frame_stats.model_count++;
    return BRE_OK;
}

static br_error BR_CMETHOD(br_geometry_stored_gl, render)(br_geometry_stored* self, br_renderer* renderer, struct br_renderer_state_stored* default_state) {
    return V1Model_RenderStored(self, renderer, BR_FALSE, default_state);
}

static br_error BR_CMETHOD(br_geometry_stored_gl, renderOnScreen)(br_geometry_stored* self, br_renderer* renderer, struct br_renderer_state_stored* default_state) {
    return V1Model_RenderStored(self, renderer, BR_TRUE, default_state);
}

static const struct br_geometry_stored_dispatch geometryStoredDispatch = {
    .__reserved0 = NULL,
    .__reserved1 = NULL,
    .__reserved2 = NULL,
    .__reserved3 = NULL,
    ._free = BR_CMETHOD(br_geometry_stored_gl, free),
    ._identifier = BR_CMETHOD(br_geometry_stored_gl, identifier),
    ._type = BR_CMETHOD(br_geometry_stored_gl, type),
    ._isType = BR_CMETHOD(br_geometry_stored_gl, isType),
    ._device = BR_CMETHOD(br_geometry_stored_gl, device),
    ._space = BR_CMETHOD(br_geometry_stored_gl, space),

    ._templateQuery = BR_CMETHOD(br_geometry_stored_gl, templateQuery),
    ._query = BR_CMETHOD(br_object, query),
    ._queryBuffer = BR_CMETHOD(br_object, queryBuffer),
    ._queryMany = BR_CMETHOD(br_object, queryMany),
    ._queryManySize = BR_CMETHOD(br_object, queryManySize),
    ._queryAll = BR_CMETHOD(br_object, queryAll),
    ._queryAllSize = BR_CMETHOD(br_object, queryAllSize),

    ._render = BR_CMETHOD(br_geometry_stored_gl, render),
    ._renderOnScreen = BR_CMETHOD(br_geometry_stored_gl, renderOnScreen),
};
