/*
 * Stored buffer structure
 */
#ifndef _SBUFFER_H_
#define _SBUFFER_H_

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

    /*
     * A replacement for the 8 bit texture from the application's texture
     * pack, if there is one: a second GL texture with its own mipmaps, drawn
     * instead of gl_tex. replacement_tried is set once the pack has been
     * looked in.
     */
    GLuint replacement_tex;
    br_boolean replacement_keyed;  /* has see-through (black) texels */
    br_boolean replacement_tried;
    br_boolean replacement_hashed; /* replacement_hash has been taken */
    br_uint_32 replacement_hash;   /* of the 8 bit pixels it replaces: if they change, the texture is animated */

} br_buffer_stored;

#endif

#ifdef __cplusplus
};
#endif
#endif
