/*
 * Stored buffer structure
 */
#ifndef _SBUFFER_H_
#define _SBUFFER_H_

#include <rsxkit/rsxkit.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef BR_BUFFER_STORED_PRIVATE

/*
 * Block structure
 */
typedef struct br_buffer_stored {
    /*
     * Dispatch table
     */
    struct br_buffer_stored_dispatch *dispatch;

    /*
     * Standard object identifier
     */
    const char *identifier;

    br_device   *device;
    br_renderer *renderer;

    /*
     * Source pixelmap
     */
    br_pixelmap *source;

    /*
     * Copy of source flags
     */
    br_uint_16 source_flags;

    /*
     * OpenGL texture handle
     */
    GLuint gl_tex;

    /*
     * Native RSX texture storage.
     */
    void *rsx_texture_mem;
    br_uint_32 rsx_texture_size;
    rsxkit_texture rsx_texture;
    br_boolean rsx_texture_valid;


    GLenum gl_internal_format;
    GLenum gl_format;
    GLenum gl_type;

    br_boolean blended;

    /*
     * Object query templates.
     * FIXME: These should be stored on the device, but that can't
     *  be done until everything's ported to C.
     */
    struct br_tv_template *templates;

    br_boolean paletted_source_dirty;
    br_uint_32 palette_revision;
    struct br_device_clut *palette_pointer;

} br_buffer_stored;

#endif

#ifdef __cplusplus
};
#endif
#endif
