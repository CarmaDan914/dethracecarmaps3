#include <stdint.h>
#include <string.h>
#include <rsxkit/rsxkit.h>
/*
 * Support routines for rendering models
 */
#include "brassert.h"
#include "drv.h"
#include <string.h>

static void apply_blend_mode(state_stack* self) {
    /* C_result = (C_source * F_Source) + (C_dest * F_dest) */

    /* NB: srcAlpha and dstAlpha are all GL_ONE and GL_ZERO respectively. */
    switch (self->prim.blend_mode) {
    default:
        /* fallthrough */
    case BRT_BLEND_STANDARD:
        /* fallthrough */
    case BRT_BLEND_DIMMED:
        /*
         * 3dfx blending mode = 1
         * Colour = (alpha * src) + ((1 - alpha) * dest)
         * Alpha  = (1     * src) + (0           * dest)
         */
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
        break;

    case BRT_BLEND_SUMMED:
        /*
         * 3fdx blending mode = 4
         * Colour = (alpha * src) + (1 * dest)
         * Alpha  = (1     * src) + (0 * dest)
         */
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
        break;

    case BRT_BLEND_PREMULTIPLIED:
        /*
         * 3dfx qblending mode = 2
         * Colour = (1 * src) + ((1 - alpha) * dest)
         * Alpha  = (1 * src) + (0           * dest)
         */
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
        break;
    }
    GL_CHECK_ERROR();
}

static void apply_depth_properties(state_stack* state, uint32_t states) {
    br_boolean depth_valid = BR_TRUE; /* Defaulting to BR_TRUE to keep existing behaviour. */
    GLenum depth_test = GL_NONE;

    /* Only use the states we want (if valid). */
    states = state->valid & states;

    if (states & MASK_STATE_OUTPUT) {
        depth_valid = state->output.depth != NULL;
    }

    if (states & MASK_STATE_SURFACE) {
        if (state->surface.force_front || state->surface.force_back)
            depth_test = GL_FALSE;
        else
            depth_test = GL_TRUE;
    }

    if (depth_valid == BR_TRUE) {
        if (depth_test == GL_TRUE)
            glEnable(GL_DEPTH_TEST);
        else if (depth_test == GL_FALSE)
            glDisable(GL_DEPTH_TEST);
    }

    if (states & MASK_STATE_PRIMITIVE) {
        if (state->prim.flags & PRIMF_DEPTH_WRITE)
            glDepthMask(GL_TRUE);
        else
            glDepthMask(GL_FALSE);

        GLenum depthFunc;
        switch (state->prim.depth_test) {
        case BRT_LESS:
            depthFunc = GL_LESS;
            break;
        case BRT_GREATER:
            depthFunc = GL_GREATER;
            break;
        case BRT_LESS_OR_EQUAL:
            depthFunc = GL_LEQUAL;
            break;
        case BRT_GREATER_OR_EQUAL:
            depthFunc = GL_GEQUAL;
            break;
        case BRT_EQUAL:
            depthFunc = GL_EQUAL;
            break;
        case BRT_NOT_EQUAL:
            depthFunc = GL_NOTEQUAL;
            break;
        case BRT_NEVER:
            depthFunc = GL_NEVER;
            break;
        case BRT_ALWAYS:
            depthFunc = GL_ALWAYS;
            break;
        default:
            depthFunc = GL_LESS;
        }
        glDepthFunc(depthFunc);
    }
    GL_CHECK_ERROR();
}

// take a pixelmap and palette and convert 8 bit to 32 bit just in time
static void update_paletted_texture(br_pixelmap *src, br_uint_32 *palette) {
    uint32_t* buffer = BrScratchAllocate(sizeof(uint32_t) * src->width * src->height);
    uint32_t* buffer_ptr = buffer;
    br_uint_8* src_px = src->pixels;

    for (int y = 0; y < src->height; y++) {
        for (int x = 0; x < src->width; x++) {
            int index = src_px[y * src->row_bytes + x];
            *buffer_ptr = (0xff000000 | BR_BLU(palette[index]) << 16 | BR_GRN(palette[index]) << 8 | BR_RED(palette[index]));
            buffer_ptr++;
        }
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, src->width, src->height, GL_RGBA, GL_UNSIGNED_BYTE, buffer);
    glGenerateMipmap(GL_TEXTURE_2D);
    BrScratchFree(buffer);
    GL_CHECK_ERROR();
}

static void apply_stored_properties(HVIDEO hVideo, state_stack* state, uint32_t states, shader_data_model* model, GLuint tex_default) {
    br_boolean blending_on;

    /* Only use the states we want (if valid). */
    states = state->valid & states;

    if (states & MASK_STATE_CULL) {
        /*
         * Apply culling states. These are a bit confusing:
         * BRT_ONE_SIDED - Simple, cull back faces. From BRT_ONE_SIDED.
         *
         * BRT_TWO_SIDED - This means the face is two-sided, not to cull
         *                 both sides. From BR_MATF_TWO_SIDED. In the .3ds file
         *                 format, the "two sided" flag means the material is
         *                 visible from the back, or "not culled". fmt/load3ds.c
         *                 sets BR_MATF_TWO_SIDED if this is set, so assume this is
         *                 the correct behaviour.
         *
         * BRT_NONE      - Confusing, this is set if the material has
         *                 BR_MATF_ALWAYS_VISIBLE, but is overridden if
         *                 BR_MATF_TWO_SIDED is set. Assume it means the same
         *                 as BR_MATF_TWO_SIDED.
         */
        switch (state->cull.type) {
        case BRT_ONE_SIDED:
        default: /* Default BRender policy, so default. */
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            break;

        case BRT_TWO_SIDED:
        case BRT_NONE:
            glDisable(GL_CULL_FACE);
            break;
        }
    }

    if (states & MASK_STATE_SURFACE) {
        glActiveTexture(GL_TEXTURE0);

        if (state->surface.colour_source == BRT_SURFACE) {
            br_uint_32 colour = state->surface.colour;
            float r = BR_RED(colour) / 255.0f;
            float g = BR_GRN(colour) / 255.0f;
            float b = BR_BLU(colour) / 255.0f;
            //
            BrVector4Set(&model->surface_colour, r, g, b, state->surface.opacity);
        } else {
            BrVector4Set(&model->surface_colour, 0.0f, 1.0f, 1.0f, state->surface.opacity);
        }

        model->ka = state->surface.ka;
        model->ks = state->surface.ks;
        model->kd = state->surface.kd;
        model->power = state->surface.power;

        switch (state->surface.mapping_source) {
        case BRT_GEOMETRY_MAP:
        default:
            model->uv_source = 0;
            break;

        case BRT_ENVIRONMENT_LOCAL:
            model->uv_source = 1;
            break;

        case BRT_ENVIRONMENT_INFINITE:
            model->uv_source = 2;
            break;
        }

        BrMatrix4Copy23(&model->map_transform, &state->surface.map_transform);

        model->prelit = state->surface.prelighting;
        model->lighting = state->surface.lighting;
    }

    if (states & MASK_STATE_PRIMITIVE) {

        if (state->prim.flags & PRIMF_COLOUR_WRITE)
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        else
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);

        if (state->prim.colour_map) {
            model->disable_colour_key = !(state->prim.flags & PRIMF_COLOUR_KEY);

            glBindTexture(GL_TEXTURE_2D, BufferStoredGLGetTexture(state->prim.colour_map));

            // has the 8 bit color source changed?
            if (state->prim.colour_map->paletted_source_dirty == BR_TRUE) {
                update_paletted_texture(state->prim.colour_map->source, state->prim.colour_map->palette_pointer->entries);
                state->prim.colour_map->paletted_source_dirty = BR_FALSE;
                state->prim.colour_map->palette_revision = state->prim.colour_map->palette_pointer->revision;
            }
            // or has the palette changed?
            else if (state->prim.colour_map->palette_pointer != NULL && state->prim.colour_map->palette_revision != state->prim.colour_map->palette_pointer->revision) {
                update_paletted_texture(state->prim.colour_map->source, state->prim.colour_map->palette_pointer->entries);
                state->prim.colour_map->palette_revision = state->prim.colour_map->palette_pointer->revision;
            }

            // glUniform1i(hVideo->brenderProgram.uniforms.main_texture, hVideo->brenderProgram.mainTextureBinding);
            model->disable_texture = 0;

        } else {

            // todo?
            model->disable_colour_key = 0;
            glBindTexture(GL_TEXTURE_2D, tex_default);
            model->disable_texture = 1;
            // BrVector4Set(&model->surface_colour, 0, 1, 0, 1);
            // glBindTexture(GL_TEXTURE_2D, 27);
            // glUniform1i(hVideo->brenderProgram.uniforms.main_texture, hVideo->brenderProgram.mainTextureBinding);
        }

        GLenum minFilter, magFilter;
        GLfloat maxAnisotropy;
        if (state->prim.filter == BRT_LINEAR && state->prim.mip_filter == BRT_LINEAR) {
            minFilter = GL_LINEAR_MIPMAP_LINEAR;
            magFilter = GL_LINEAR;
            maxAnisotropy = hVideo->maxAnisotropy;
        } else if (state->prim.filter == BRT_LINEAR && state->prim.mip_filter == BRT_NONE) {
            minFilter = GL_LINEAR;
            magFilter = GL_LINEAR;
            maxAnisotropy = 1.0f;
        } else if (state->prim.filter == BRT_NONE && state->prim.mip_filter == BRT_LINEAR) {
            minFilter = GL_NEAREST_MIPMAP_NEAREST;
            magFilter = GL_NEAREST;
            maxAnisotropy = hVideo->maxAnisotropy;
        } else if (state->prim.filter == BRT_NONE && state->prim.mip_filter == BRT_NONE) {
            minFilter = GL_NEAREST;
            magFilter = GL_NEAREST;
            maxAnisotropy = 1.0f;
        } else {
            assert(0);
        }

        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)minFilter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)magFilter);

        if (GLAD_GL_EXT_texture_filter_anisotropic)
            glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, maxAnisotropy);

        blending_on = (state->prim.flags & PRIMF_BLEND) || (state->prim.colour_map != NULL && state->prim.colour_map->blended);
        if (blending_on) {
            glEnable(GL_BLEND);
            model->alpha = state->prim.alpha_val / 255.0f;
            apply_blend_mode(state);
        } else {
            glDisable(GL_BLEND);
        }

        model->fog_enabled = state->prim.fog_enabled;
        BrVector3Set(&model->fog_colour, BR_RED(state->prim.fog_colour) / 255.0f, BR_GRN(state->prim.fog_colour) / 255.0f, BR_BLU(state->prim.fog_colour) / 255.0f);
        model->fog_min = state->prim.fog_min;
        model->fog_max = state->prim.fog_max;
    }
    apply_depth_properties(state, states);
    GL_CHECK_ERROR();
}


void StoredGLRenderGroup(
    br_geometry_stored* self,
    br_renderer* renderer,
    const gl_groupinfo* groupinfo)
{
    state_cache* cache = &renderer->state.cache;

    br_device_pixelmap* colour_target =
        renderer->state.current->output.colour;

    if (!renderer->has_begun ||
        !colour_target ||
        !self->rsx_vertices_mem ||
        !self->rsx_normals_mem ||
        !self->rsx_indices_mem ||
        !groupinfo ||
        groupinfo->count <= 0)
        return;

    uint32_t first =
        (uint32_t)((br_uintptr_t)groupinfo->offset /
        sizeof(uint32_t));

    uint32_t count = (uint32_t)groupinfo->count;

    if (first >= self->rsx_index_count ||
        count > self->rsx_index_count - first)
        return;

    StateGLUpdateModel(
        cache,
        &renderer->state.current->matrix);

    float mvp[16];

    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            mvp[i * 4 + j] =
                cache->model.mvp.m[j][i];
        }
    }

    rsxkit_draw draw;
    memset(&draw, 0, sizeof(draw));

    draw.blend = RSXKIT_BLEND_OFF;
    draw.cull = RSXKIT_CULL_NONE;
    draw.depth =
        renderer->state.current->output.depth
        ? (RSXKIT_DEPTH_TEST | RSXKIT_DEPTH_WRITE)
        : 0;
    draw.ntex = 0;
    draw.fog = 0;
    draw.alpha_ref = 0;

    br_device_pixelmap* owner = colour_target->sub_pixelmap ?
        colour_target->rsx_owner : colour_target;
    if (!owner || !owner->pm_width || !owner->pm_height)
        return;

    /* Map the subpixelmap clip space into the full target clip space. */
    if (colour_target->sub_pixelmap) {
        float sx = (float)colour_target->pm_width / owner->pm_width;
        float sy = (float)colour_target->pm_height / owner->pm_height;
        float tx = (2.0f * colour_target->pm_base_x + colour_target->pm_width) / owner->pm_width - 1.0f;
        float ty = 1.0f - (2.0f * colour_target->pm_base_y + colour_target->pm_height) / owner->pm_height;
        for (unsigned j = 0; j < 4; ++j) {
            mvp[j] = sx * mvp[j] + tx * mvp[12 + j];
            mvp[4 + j] = sy * mvp[4 + j] + ty * mvp[12 + j];
        }
    }
    draw.scissor[0] = colour_target->pm_base_x;
    draw.scissor[1] = colour_target->pm_base_y;
    draw.scissor[2] = colour_target->pm_base_x + colour_target->pm_width;
    draw.scissor[3] = colour_target->pm_base_y + colour_target->pm_height;

    /*
     * Select primitive state from the group material,
     * default material or current renderer state.
     */
    const state_stack* material_state =
        renderer->state.current;

    if (groupinfo->stored &&
        (groupinfo->stored->state.valid &
         MASK_STATE_PRIMITIVE)) {

        material_state = &groupinfo->stored->state;

    } else if (groupinfo->default_state &&
               (groupinfo->default_state->state.valid &
                MASK_STATE_PRIMITIVE)) {

        material_state =
            &groupinfo->default_state->state;
    }

    /*
     * Select surface state independently of primitive state.
     */
    const state_stack* surface_state =
        renderer->state.current;

    if (groupinfo->stored &&
        (groupinfo->stored->state.valid &
         MASK_STATE_SURFACE)) {

        surface_state = &groupinfo->stored->state;

    } else if (groupinfo->default_state &&
               (groupinfo->default_state->state.valid &
                MASK_STATE_SURFACE)) {

        surface_state =
            &groupinfo->default_state->state;
    }

    const state_surface* surface =
        &surface_state->surface;

    if (!(material_state->prim.flags & PRIMF_COLOUR_WRITE))
        draw.blend = RSXKIT_BLEND_NONE;
    else if (material_state->prim.flags & PRIMF_BLEND)
        draw.blend = RSXKIT_BLEND_ALPHA;
    if (!(material_state->prim.flags & PRIMF_DEPTH_WRITE))
        draw.depth &= ~RSXKIT_DEPTH_WRITE;
    if (draw.depth) {
        switch (material_state->prim.depth_test) {
        case BRT_NEVER: return;
        case BRT_LESS: draw.depth |= RSXKIT_DEPTH_LESS; break;
        case BRT_EQUAL: draw.depth |= RSXKIT_DEPTH_EQUAL; break;
        case BRT_GREATER_OR_EQUAL: draw.depth |= RSXKIT_DEPTH_GEQUAL; break;
        case BRT_ALWAYS: draw.depth |= RSXKIT_DEPTH_ALWAYS; break;
        default: break;
        }
    }

    /* BRender extra_prim opacity is expressed in 0..255 units.
     * HUD dim rectangles use 128, not surface.opacity (normally 1). */
    float opacity = surface->opacity;
    if ((material_state->prim.flags & PRIMF_BLEND) &&
        material_state->prim.alpha_val != 1.0f) {
        opacity = material_state->prim.alpha_val / 255.0f;
    }
    if (opacity < 0.0f) opacity = 0.0f;
    if (opacity > 1.0f) opacity = 1.0f;

    const int vertex_colour =
        surface->colour_source == BRT_GEOMETRY ||
        surface->prelighting;

    const int modulate =
        (material_state->prim.flags &
         PRIMF_MODULATE) != 0;

    const float material_rgb[3] = {
        BR_RED(surface->colour) / 255.0f,
        BR_GRN(surface->colour) / 255.0f,
        BR_BLU(surface->colour) / 255.0f
    };

    br_buffer_stored* texture =
        material_state->prim.colour_map;

    if (texture &&
        BufferStoredRSXRefresh(texture) == BRE_OK &&
        texture->rsx_texture_valid &&
        texture->rsx_texture_mem) {

        draw.ntex = 1;
        draw.tex[0] = texture->rsx_texture;
        draw.tex[0].filter = material_state->prim.filter == BRT_LINEAR
            ? RSXKIT_FILTER_LINEAR : RSXKIT_FILTER_NEAREST;

        /*
         * Native RSX texture colour modulation.
         */
        for (unsigned c = 0; c < 3; ++c) {

            if (!modulate) {
                draw.k[RSXKIT_K_T0][0][c] = 1.0f;

            } else if (vertex_colour) {
                draw.k[RSXKIT_K_T0][1][c] = 1.0f;

            } else {
                draw.k[RSXKIT_K_T0][0][c] =
                    material_rgb[c];
            }
        }

        /* Only keyed materials use the black-pixel alpha mask.
         * Other materials retain opaque black and material opacity. */
        if (material_state->prim.flags & PRIMF_COLOUR_KEY) {
            draw.alpha_ref = 1;
            draw.k[RSXKIT_K_T0][0][3] = opacity;
        } else {
            draw.k[RSXKIT_K_ONE][0][3] = opacity;
        }

    } else {

        /*
         * Untextured geometry: vertex or surface colour.
         */
        for (unsigned c = 0; c < 3; ++c) {

            if (vertex_colour) {
                draw.k[RSXKIT_K_ONE][1][c] = 1.0f;
            } else {
                draw.k[RSXKIT_K_ONE][0][c] =
                    material_rgb[c];
            }
        }

        draw.k[RSXKIT_K_ONE][0][3] = opacity;
    }

    /* Match brender.frag.glsl: 1 - exp(-80/fog_max * (depth/yon)^2).
     * RSX evaluates this at vertices, then interpolates the colour terms.
     * The original PC shader does not enforce fog_min (return commented out).
     */
    if (material_state->prim.fog_enabled &&
        material_state->prim.fog_max > 0.0f && cache->scene.yon_z > 0.0f) {
        float yon = cache->scene.yon_z;
        float mv[16];
        for (unsigned i = 0; i < 4; ++i)
            for (unsigned j = 0; j < 4; ++j)
                mv[i * 4 + j] = cache->model.mv.m[j][i];
        rsxkit_brender_model_view(mv);
        draw.fog = 2;
        draw.fog_color[0] = BR_RED(material_state->prim.fog_colour) / 255.0f;
        draw.fog_color[1] = BR_GRN(material_state->prim.fog_colour) / 255.0f;
        draw.fog_color[2] = BR_BLU(material_state->prim.fog_colour) / 255.0f;
        draw.fog_color[3] = (80.0f / material_state->prim.fog_max) / (yon * yon);
    } else {
        rsxkit_brender_model_view(NULL);
    }

    rsxkit_brender_mvp(mvp);
    /* Original BRender environment mapping, evaluated per vertex on RSX. */
    int mapping = 0;
    if (draw.ntex && surface->mapping_source == BRT_ENVIRONMENT_LOCAL) mapping = 1;
    if (draw.ntex && surface->mapping_source == BRT_ENVIRONMENT_INFINITE) mapping = 2;
    /* Geometry UVs also use the material map matrix (e.g. scrolling sky).
     * Only reflection modes need the environment matrix and eye vector. */
    const float uv_rows[8] = {
        surface->map_transform.m[0][0], surface->map_transform.m[1][0], surface->map_transform.m[2][0], 0,
        surface->map_transform.m[0][1], surface->map_transform.m[1][1], surface->map_transform.m[2][1], 0
    };
    if (mapping) {
        float environment[16];
        for (unsigned i = 0; i < 4; ++i)
            for (unsigned j = 0; j < 4; ++j)
                environment[i * 4 + j] = cache->model.environment.m[j][i];
        rsxkit_brender_mapping(mapping, cache->model.eye_m.v, environment, uv_rows);
    } else {
        rsxkit_brender_mapping(0, NULL, NULL, draw.ntex ? uv_rows : NULL);
    }

    rsxkit_brender_light(
        0.0f, 0.0f, 1.0f,
        1.0f, 0.0f, 0);

    rsxkit_brender_specular(0.0f, 16.0f);

    rsxkit_vertices_color_aux(0);
    rsxkit_affine_shade(0);

    rsxkit_vertices(
        self->rsx_vertices_offset,
        RSXKIT_MEM_LOCAL);

    rsxkit_normals(
        self->rsx_normals_offset,
        RSXKIT_MEM_LOCAL,
        1);

    rsxkit_indices(
        self->rsx_indices_offset,
        RSXKIT_MEM_LOCAL,
        1);

    rsxkit_draw_triangles(
        &draw,
        first,
        count);

    renderer->scene_stats.face_group_count++;
    renderer->scene_stats.triangles_rendered_count += count / 3;
    renderer->scene_stats.triangles_drawn_count += count / 3;
    renderer->scene_stats.vertices_rendered_count += count;
}
