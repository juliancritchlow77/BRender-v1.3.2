/*
 * Finishing effects on the 3D view, used with a texture pack while the upgraded
 * graphics are switched on: the finished view is copied and drawn back through
 * postfx.frag. It is noted when the view is drawn and done just before something
 * else goes on top (the 2D head-up display, or another small 3D picture), so that
 * it happens once and leaves those untouched.
 */
#include "brassert.h"
#include "drv.h"
#include "postfx.frag.glsl.h"
#include "postfx.vert.glsl.h"

static GLuint postfx_program;
static GLint postfx_texel;
static GLuint postfx_texture;
static GLuint postfx_vao;
static int postfx_width, postfx_height;
static int postfx_broken;
static const void* postfx_waiting; /* the target holding a view not yet finished */
static int postfx_rect[4];

static int postfx_build(void) {
    GLuint vert, frag;

    vert = VIDEOI_CreateAndCompileShader("postfx.vert", GL_VERTEX_SHADER, POSTFX_VERT_GLSL, sizeof(POSTFX_VERT_GLSL));
    frag = VIDEOI_CreateAndCompileShader("postfx.frag", GL_FRAGMENT_SHADER, POSTFX_FRAG_GLSL, sizeof(POSTFX_FRAG_GLSL));
    if (vert != 0 && frag != 0) {
        postfx_program = VIDEOI_CreateAndCompileProgram(vert, frag);
    }
    if (vert != 0) {
        glDeleteShader(vert);
    }
    if (frag != 0) {
        glDeleteShader(frag);
    }
    if (postfx_program == 0) {
        return 0;
    }
    glUseProgram(postfx_program);
    glUniform1i(glGetUniformLocation(postfx_program, "picture"), 0);
    postfx_texel = glGetUniformLocation(postfx_program, "texel");
    glGenVertexArrays(1, &postfx_vao);
    glGenTextures(1, &postfx_texture);
    return 1;
}

static void postfx_apply(int x, int y, int width, int height) {
    GLint unit, bound;

    if (postfx_broken || width < 16 || height < 16) {
        return;
    }
    if (postfx_program == 0 && !postfx_build()) {
        BrLogPrintf("GLREND: screen effects are not available\n");
        postfx_broken = 1;
        return;
    }

    glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    glBindTexture(GL_TEXTURE_2D, postfx_texture);
    if (width != postfx_width || height != postfx_height) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        postfx_width = width;
        postfx_height = height;
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, width, height);
    glGenerateMipmap(GL_TEXTURE_2D);

    glViewport(x, y, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glUseProgram(postfx_program);
    glUniform2f(postfx_texel, 1.0f / width, 1.0f / height);
    glBindVertexArray(postfx_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    glBindTexture(GL_TEXTURE_2D, (GLuint)bound);
    glActiveTexture((GLenum)unit);
    GL_CHECK_ERROR();
}

/* x, y, width, height: the view just drawn into `target`, in window pixels */
void PostFxViewDrawnGL(const void* target, int x, int y, int width, int height) {
    postfx_waiting = target;
    postfx_rect[0] = x;
    postfx_rect[1] = y;
    postfx_rect[2] = width;
    postfx_rect[3] = height;
}

/* Something is about to be drawn into `next` (NULL: 2D pixels) */
void PostFxFinishGL(const void* next) {
    if (postfx_waiting != NULL && postfx_waiting != next) {
        postfx_waiting = NULL;
        postfx_apply(postfx_rect[0], postfx_rect[1], postfx_rect[2], postfx_rect[3]);
    }
}
