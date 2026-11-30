/*
 * Replacement models from the application's texture pack.
 *
 * A pack may hold <model name>.hdm (a detailed mesh) with <model name>.hdm.tga
 * (its colours). It is drawn instead of the model of that name; the game's own
 * model stays as it is for everything else (physics, damage, collisions).
 * Damage still shows: each vertex of the detailed mesh follows the movement of
 * the nearest vertices of the game's model away from where they first were.
 *
 * A name "base~part" takes its colours from <base>.hdm.tga, shared by all such
 * names; with a base starting "PED_" or "THING" it is lit without gloss, and with a base
 * starting "FX" it is not lit but adds its colours to what is behind it (black
 * adds nothing), fading where a surface is seen edge on.
 *
 * File: "HDM1" (or "HDM2": lit without gloss), u32 vertices, u32 indices, 8 floats per vertex (position,
 * normal, texture coordinates), u32 indices.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brassert.h"
#include "drv.h"
#include "formats.h"

#define HD_NEAR 4     /* game vertices each detailed vertex follows */
#define HD_FLOATS 8
#define HD_UNUSED 1e9f /* a vertex of the game's model that no face uses */

/* how one detailed mesh hangs on one version of a game model */
typedef struct hd_binding {
    struct hd_binding* next;
    int ncontrol;      /* vertices in the game's model */
    float* rest;       /* their first positions */
    int* follow;       /* HD_NEAR game vertices per detailed vertex */
    float* weight;
} hd_binding;

typedef struct hd_source {
    char name[64];
    float* vertices;   /* NULL: the pack has nothing for this name */
    float min[3], max[3];
    int nvertices, nindices;
    GLuint texture, vbo, ibo, vao;
    int light; /* the hd_light value: 1 glossy, 2 matte (people), 3 fire (adds its own light) */
    hd_binding* bindings;
} hd_source;

struct hd_instance {
    hd_source* source;
    GLuint vbo, vao;   /* 0: undamaged, drawn from the source's own */
};

/* every model name seen, with or without a replacement */
static hd_source** hd_sources;
static int hd_nsources, hd_room;

/*
 * A name "base~part" shares its colours with every other part of that base:
 * <base>.hdm.tga, loaded once.
 */
typedef struct hd_shared {
    struct hd_shared* next;
    char path[512];
    GLuint texture;
} hd_shared;

static hd_shared* hd_shared_textures;

static GLuint hd_make_vao(HVIDEO hVideo, GLuint vbo, GLuint ibo) {
    GLuint vao;
    const GLsizei stride = HD_FLOATS * sizeof(float);

    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(hVideo->brenderProgram.attributes.aPosition);
    glVertexAttribPointer(hVideo->brenderProgram.attributes.aPosition, 3, GL_FLOAT, GL_FALSE, stride, NULL);
    if (hVideo->brenderProgram.attributes.aNormal >= 0) {
        glEnableVertexAttribArray(hVideo->brenderProgram.attributes.aNormal);
        glVertexAttribPointer(hVideo->brenderProgram.attributes.aNormal, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
    }
    if (hVideo->brenderProgram.attributes.aUV >= 0) {
        glEnableVertexAttribArray(hVideo->brenderProgram.attributes.aUV);
        glVertexAttribPointer(hVideo->brenderProgram.attributes.aUV, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
    }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glBindVertexArray(0);
    return vao;
}

static hd_source* hd_find(HVIDEO hVideo, const char* ident) {
    hd_source* s;
    char path[512];
    unsigned char head[12];
    unsigned int nv, ni;
    uint32_t* indices = NULL;
    br_boolean keyed;
    GLint bound;
    hd_shared* shared;
    FILE* f;
    int i;

    for (i = 0; i < hd_nsources; i++) {
        if (strncmp(hd_sources[i]->name, ident, sizeof(hd_sources[i]->name) - 1) == 0) {
            return hd_sources[i];
        }
    }
    if (hd_nsources == hd_room) {
        hd_source** more = (hd_source**)realloc(hd_sources, (size_t)(hd_room + 256) * sizeof(*more));
        if (more == NULL) {
            return NULL;
        }
        hd_sources = more;
        hd_room += 256;
    }
    s = (hd_source*)calloc(1, sizeof(*s));
    if (s == NULL) {
        return NULL;
    }
    hd_sources[hd_nsources++] = s;
    strncpy(s->name, ident, sizeof(s->name) - 1);

    TexturePackFileName(path, sizeof(path), hVideo->texturePackDir, ident, ".hdm");
    f = fopen(path, "rb");
    if (f == NULL) {
        return s;
    }
    if (fread(head, 1, sizeof(head), f) != sizeof(head) || (memcmp(head, "HDM1", 4) != 0 && memcmp(head, "HDM2", 4) != 0)) {
        fclose(f);
        return s;
    }
    memcpy(&nv, head + 4, 4);
    memcpy(&ni, head + 8, 4);
    if (nv == 0 || nv > 2000000 || ni == 0 || ni > 6000000) {
        fclose(f);
        return s;
    }
    s->vertices = (float*)malloc((size_t)nv * HD_FLOATS * sizeof(float));
    indices = (uint32_t*)malloc((size_t)ni * sizeof(uint32_t));
    if (s->vertices == NULL || indices == NULL || fread(s->vertices, HD_FLOATS * sizeof(float), nv, f) != nv
        || fread(indices, sizeof(uint32_t), ni, f) != ni) {
        goto bad;
    }
    for (i = 0; i < (int)ni; i++) {
        if (indices[i] >= nv) {
            goto bad;
        }
    }
    fclose(f);
    f = NULL;
    for (i = 0; i < (int)nv * 3; i++) {
        float x = s->vertices[(size_t)(i / 3) * HD_FLOATS + i % 3];
        if (i < 3 || x < s->min[i % 3]) {
            s->min[i % 3] = x;
        }
        if (i < 3 || x > s->max[i % 3]) {
            s->max[i % 3] = x;
        }
    }

    if (strchr(s->name, '~') != NULL) {
        char base[64];
        strcpy(base, s->name);
        *strchr(base, '~') = '\0';
        TexturePackFileName(path, sizeof(path), hVideo->texturePackDir, base, ".hdm");
        s->light = strncmp(base, "PED_", 4) == 0 || strncmp(base, "THING", 5) == 0 ? 2
            : strncmp(base, "FX", 2) == 0                                               ? 3
                                                                                        : 1;
    }
    if (head[3] == '2') {
        s->light = 2; /* "HDM2": lit without gloss */
    }
    strncat(path, ".tga", sizeof(path) - strlen(path) - 1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    for (shared = hd_shared_textures; shared != NULL && strcmp(shared->path, path) != 0; shared = shared->next) {
    }
    if (shared != NULL) {
        s->texture = shared->texture;
    } else {
        s->texture = TexturePackImageGL(path, &keyed);
        if (s->texture != 0 && strchr(s->name, '~') != NULL && (shared = (hd_shared*)calloc(1, sizeof(*shared))) != NULL) {
            strncpy(shared->path, path, sizeof(shared->path) - 1);
            shared->texture = s->texture;
            shared->next = hd_shared_textures;
            hd_shared_textures = shared;
        }
    }
    if (s->texture == 0) {
        goto bad;
    }
    glBindTexture(GL_TEXTURE_2D, s->texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (GLAD_GL_EXT_texture_filter_anisotropic) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, hVideo->maxAnisotropy);
    }
    glBindTexture(GL_TEXTURE_2D, (GLuint)bound);

    s->nvertices = (int)nv;
    s->nindices = (int)ni;
    glBindVertexArray(0);
    glGenBuffers(1, &s->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)nv * HD_FLOATS * sizeof(float)), s->vertices, GL_STATIC_DRAW);
    glGenBuffers(1, &s->ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)ni * sizeof(uint32_t)), indices, GL_STATIC_DRAW);
    s->vao = hd_make_vao(hVideo, s->vbo, s->ibo);
    free(indices);
    BrLogPrintf("GLREND: replacement model for %s: %d triangles\n", ident, (int)ni / 3);
    return s;

bad:
    BrLogPrintf("GLREND: could not use the replacement model for %s\n", ident);
    if (f != NULL) {
        fclose(f);
    }
    free(indices);
    free(s->vertices);
    s->vertices = NULL;
    return s;
}

/* Is this game model about the shape the replacement was made for? Another car may use the same name. */
static int hd_fits(const hd_source* s, const float* control, int n) {
    float min[3] = { 1e30f, 1e30f, 1e30f }, max[3] = { -1e30f, -1e30f, -1e30f };
    float size = 0.0f;
    int i, k;

    for (i = 0; i < n; i++) {
        if (control[i * 3] == HD_UNUSED) {
            continue;
        }
        for (k = 0; k < 3; k++) {
            float x = control[i * 3 + k];
            min[k] = x < min[k] ? x : min[k];
            max[k] = x > max[k] ? x : max[k];
        }
    }
    for (k = 0; k < 3; k++) {
        size = max[k] - min[k] > size ? max[k] - min[k] : size;
    }
    for (k = 0; k < 3; k++) {
        if (fabsf(min[k] - s->min[k]) > 0.15f * size + 0.01f || fabsf(max[k] - s->max[k]) > 0.15f * size + 0.01f) {
            return 0;
        }
    }
    return 1;
}

static hd_binding* hd_bind(hd_source* s, const float* control, int n) {
    hd_binding* b;
    int *unique, nunique = 0;
    int i, j, k;

    for (b = s->bindings; b != NULL; b = b->next) {
        if (b->ncontrol == n) {
            /* the same model as before (damaged, perhaps), unless it is nowhere near where that one was */
            for (i = 0; i < n * 3; i++) {
                if (fabsf(control[i] - b->rest[i]) > 1.0f) {
                    break;
                }
            }
            if (i == n * 3) {
                return b;
            }
        }
    }

    if (!hd_fits(s, control, n)) {
        return NULL;
    }
    b = (hd_binding*)calloc(1, sizeof(*b));
    unique = (int*)malloc((size_t)n * sizeof(int));
    if (b == NULL || unique == NULL) {
        free(b);
        free(unique);
        return NULL;
    }
    b->ncontrol = n;
    b->rest = (float*)malloc((size_t)n * 3 * sizeof(float));
    b->follow = (int*)malloc((size_t)s->nvertices * HD_NEAR * sizeof(int));
    b->weight = (float*)malloc((size_t)s->nvertices * HD_NEAR * sizeof(float));
    if (b->rest == NULL || b->follow == NULL || b->weight == NULL) {
        free(b->rest);
        free(b->follow);
        free(b->weight);
        free(b);
        free(unique);
        return NULL;
    }
    memcpy(b->rest, control, (size_t)n * 3 * sizeof(float));

    /* the game's model repeats a vertex once per material that uses it: follow each place once */
    for (i = 0; i < n; i++) {
        if (control[i * 3] == HD_UNUSED) {
            continue;
        }
        for (j = 0; j < nunique; j++) {
            if (memcmp(control + i * 3, control + unique[j] * 3, 3 * sizeof(float)) == 0) {
                break;
            }
        }
        if (j == nunique) {
            unique[nunique++] = i;
        }
    }
    for (i = 0; i < s->nvertices; i++) {
        const float* p = s->vertices + (size_t)i * HD_FLOATS;
        float best[HD_NEAR];
        int which[HD_NEAR];
        float total = 0.0f;

        for (k = 0; k < HD_NEAR; k++) {
            best[k] = 1e30f;
            which[k] = unique[0];
        }
        for (j = 0; j < nunique; j++) {
            const float* c = control + unique[j] * 3;
            float dx = p[0] - c[0], dy = p[1] - c[1], dz = p[2] - c[2];
            float d = dx * dx + dy * dy + dz * dz;

            for (k = 0; k < HD_NEAR; k++) {
                if (d < best[k]) {
                    int m;
                    for (m = HD_NEAR - 1; m > k; m--) {
                        best[m] = best[m - 1];
                        which[m] = which[m - 1];
                    }
                    best[k] = d;
                    which[k] = unique[j];
                    break;
                }
            }
        }
        for (k = 0; k < HD_NEAR; k++) {
            float w = best[k] < 1e29f ? 1.0f / (best[k] * best[k] + 1e-10f) : 0.0f;
            b->follow[i * HD_NEAR + k] = which[k];
            b->weight[i * HD_NEAR + k] = w;
            total += w;
        }
        for (k = 0; k < HD_NEAR; k++) {
            b->weight[i * HD_NEAR + k] /= total;
        }
    }
    free(unique);
    b->next = s->bindings;
    s->bindings = b;
    return b;
}

struct hd_instance* HdModelAttachGL(HVIDEO hVideo, const char* ident, const struct v11model* model) {
    struct hd_instance* inst;
    hd_source* s;
    hd_binding* b;
    float *control, *moved;
    int n = 0, at, i, k, changed = 0;

    if (hVideo->texturePackDir == NULL || ident == NULL) {
        return NULL;
    }
    s = hd_find(hVideo, ident);
    if (s == NULL || s->vertices == NULL) {
        return NULL;
    }
    /*
     * The prepared model's vertices can come in another order each time the game
     * rebuilds it, so go by the numbers of the game's own vertices.
     */
    for (i = 0; i < model->ngroups; i++) {
        const struct v11group* gp = model->groups + i;
        for (k = 0; k < gp->nvertices; k++) {
            if (gp->vertex_user[k] >= n) {
                n = gp->vertex_user[k] + 1;
            }
        }
    }
    if (n == 0) {
        return NULL;
    }
    control = (float*)malloc((size_t)n * 3 * sizeof(float));
    if (control == NULL) {
        return NULL;
    }
    for (i = 0; i < n * 3; i++) {
        control[i] = HD_UNUSED;
    }
    for (i = 0; i < model->ngroups; i++) {
        const struct v11group* gp = model->groups + i;
        for (k = 0; k < gp->nvertices; k++) {
            at = gp->vertex_user[k] * 3;
            control[at] = (float)gp->position[k].v[0];
            control[at + 1] = (float)gp->position[k].v[1];
            control[at + 2] = (float)gp->position[k].v[2];
        }
    }
    b = hd_bind(s, control, n);
    inst = (struct hd_instance*)calloc(1, sizeof(*inst));
    if (b == NULL || inst == NULL) {
        free(control);
        free(inst);
        return NULL;
    }
    inst->source = s;
    for (i = 0; i < n * 3; i++) {
        /* now each vertex's movement */
        control[i] = control[i] == HD_UNUSED || b->rest[i] == HD_UNUSED ? 0.0f : control[i] - b->rest[i];
        changed |= fabsf(control[i]) > 1e-6f;
    }
    if (changed) {
        moved = (float*)malloc((size_t)s->nvertices * HD_FLOATS * sizeof(float));
        if (moved != NULL) {
            memcpy(moved, s->vertices, (size_t)s->nvertices * HD_FLOATS * sizeof(float));
            for (i = 0; i < s->nvertices; i++) {
                float* p = moved + (size_t)i * HD_FLOATS;
                for (k = 0; k < HD_NEAR; k++) {
                    const float* d = control + b->follow[i * HD_NEAR + k] * 3;
                    float w = b->weight[i * HD_NEAR + k];
                    p[0] += w * d[0];
                    p[1] += w * d[1];
                    p[2] += w * d[2];
                }
            }
            glBindVertexArray(0);
            glGenBuffers(1, &inst->vbo);
            glBindBuffer(GL_ARRAY_BUFFER, inst->vbo);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)s->nvertices * HD_FLOATS * sizeof(float)), moved, GL_STATIC_DRAW);
            inst->vao = hd_make_vao(hVideo, inst->vbo, s->ibo);
            free(moved);
        }
    }
    free(control);
    return inst;
}

void HdModelFreeGL(struct hd_instance* inst) {
    if (inst == NULL) {
        return;
    }
    if (inst->vao != 0) {
        glDeleteVertexArrays(1, &inst->vao);
    }
    if (inst->vbo != 0) {
        glDeleteBuffers(1, &inst->vbo);
    }
    free(inst);
}

void HdModelBindGL(const struct hd_instance* inst) {
    glBindVertexArray(inst->vao != 0 ? inst->vao : inst->source->vao);
    glBindTexture(GL_TEXTURE_2D, inst->source->texture);
}

GLfloat HdModelLightGL(const struct hd_instance* inst) {
    return inst->source->light == 0 ? 1.0f : (GLfloat)inst->source->light;
}

GLsizei HdModelCountGL(const struct hd_instance* inst) {
    return (GLsizei)inst->source->nindices;
}
