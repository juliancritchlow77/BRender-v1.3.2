##ifdef GL_ES
#version 300 es
precision mediump float;
precision mediump int;
precision lowp usampler2D;
##endif
##ifdef GL_CORE
#version 140
#extension GL_ARB_explicit_attrib_location:require
##endif

#define MAX_LIGHTS                   48 /* Must match up with BRender */
#define MAX_CLIP_PLANES              6

#define ENABLE_GAMMA_CORRECTION      0
#define ENABLE_SIMULATE_8BIT_COLOUR  0
#define ENABLE_SIMULATE_16BIT_COLOUR 0

#define UV_SOURCE_MODEL              0
#define UV_SOURCE_ENV_L              1
#define UV_SOURCE_ENV_I              2

// 3dfx driver uses a fog table. This approximates the behavior :/
#define FOGGING_EMULATE_3DFX_DENSITY_MULTIPLIER 80

struct br_light
{
    vec4 position;    /* (X, Y, Z, 1) */
    vec4 direction;   /* (X, Y, Z, 0), normalised */
    vec4 half_;       /* (X, Y, Z, 0), normalised */
    vec4 colour;      /* (R, G, B, 0), normalised */
    vec4 iclq;        /* (intensity, constant, linear, attenutation) */
    vec2 spot_angles; /* (inner, outer), if (0.0, 0.0), then this is a point light. */
};

layout(std140) uniform br_scene_state
{
    vec4 eye_view; /* Eye position in view-space */
    br_light lights[MAX_LIGHTS];
    uint num_lights;

    vec4 clip_planes[MAX_CLIP_PLANES];
    uint num_clip_planes;

    float hither_z;
    float yon_z;
};

layout(std140) uniform br_model_state
{
    mat4 model_view;
    mat4 projection;
    mat4 projection_brender;
    mat4 mvp;
    mat4 normal_matrix;
    mat4 environment;
    mat4 map_transform;
    vec4 surface_colour;
    vec4 clear_colour;
    vec4 eye_m; /* Eye position in model-space */

    float ka; /* Ambient mod */
    float ks; /* Specular mod (doesn't seem to be used by Croc) */
    float kd; /* Diffuse mod */
    float power;
    uint lighting; /* Is this surface lit? */
    int uv_source;
    bool disable_colour_key;
    bool disable_texture;
    bool fog_enabled;
    vec3 fog_colour;
    float fog_min;
    float fog_max;
    float alpha;
    uint prelit;
};

in vec4 position;
in vec2 uv;
in vec4 normal;
in vec4 colour;

in vec3 rawPosition;
in vec3 rawNormal;

in vec3 v_frag_pos;

out vec4 fragColour;

uniform sampler2D main_texture;
// 1 while a replacement model is being drawn: light it per pixel
uniform float hd_light;
// 1 while a solid texture-pack picture is being drawn: give it surface relief
uniform float hd_relief;

/*
 * Treat the picture's brightness as height and shade the bumps from a low
 * evening sun. Only the difference a bump makes is applied, so flat areas keep
 * exactly the picture's own brightness.
 *
 * It must not flicker: heights are compared at least two texels apart through
 * the mipmaps, and the effect fades out where the picture is drawn smaller than
 * it is, where bumps would be smaller than a pixel.
 */
float surfaceHeight(in vec2 coord, in vec2 dx, in vec2 dy)
{
    return dot(textureGrad(main_texture, coord, dx, dy).rgb, vec3(0.3, 0.59, 0.11));
}

float surfaceRelief(in vec2 coord)
{
    vec2 dx = dFdx(coord);
    vec2 dy = dFdy(coord);
    vec3 dpdx = dFdx(position.xyz);
    vec3 dpdy = dFdy(position.xyz);
    vec2 size = vec2(textureSize(main_texture, 0));
    float across = max(length(dx * size), 1e-4); /* texels per pixel */
    float down = max(length(dy * size), 1e-4);
    float fade = clamp(2.0 - max(across, down), 0.0, 1.0);
    if (fade <= 0.0) {
        return 1.0;
    }
    /* step to compare over, in pixels: one pixel, or two texels where that is wider */
    float sx = max(1.0, 2.0 / across);
    float sy = max(1.0, 2.0 / down);
    vec2 wide_x = dx * sx;
    vec2 wide_y = dy * sy;
    /* change in height per pixel */
    float hx = (surfaceHeight(coord + 0.5 * wide_x, wide_x, wide_y) - surfaceHeight(coord - 0.5 * wide_x, wide_x, wide_y)) / sx;
    float hy = (surfaceHeight(coord + 0.5 * wide_y, wide_x, wide_y) - surfaceHeight(coord - 0.5 * wide_y, wide_x, wide_y)) / sy;
    vec3 n = normalize(cross(dpdx, dpdy));
    vec3 r1 = cross(dpdy, n);
    vec3 r2 = cross(n, dpdx);
    float det = dot(dpdx, r1);
    vec3 slope = sign(det) * (hx * r1 + hy * r2);
    vec3 bumped = normalize(abs(det) * n - 0.012 * slope);
    vec3 sun = normalize(mat3(model_view) * vec3(0.45, 0.6, 0.35));
    return clamp(1.0 + fade * 0.6 * (dot(bumped, sun) - dot(n, sun)), 0.72, 1.28);
}

vec3 adjustBrightness(in vec3 colour, in float brightness)
{
    return colour + brightness;
}

/* use values between -1 and 1 */
vec3 adjustContrast(in vec3 colour, in float contrast)
{
    return 0.5 + (1.0 + contrast) * (colour - 0.5);
}

/* use values between -1 and 1 */
vec3 adjustExposure(in vec3 colour, in float exposure)
{
    // return (1.0 + exposure) * colour;
    return vec3(1.0) - exp(-colour * exposure);
}

vec3 adjustSaturation(in vec3 colour, in float saturation)
{
    /* https://www.w3.org/TR/WCAG21/#dfn-relative-luminance */
    const vec3 luminosityFactor = vec3(0.2126, 0.7152, 0.0722);
    vec3 grayscale = vec3(dot(colour, luminosityFactor));

    return mix(grayscale, colour, 1.0 + saturation);
}


vec2 SurfaceMapEnvironment(in vec3 eye, in vec3 normal, in mat4 model_to_environment) {
    vec3 r;
    vec4 wr;
    float d, cu, cv;

    /*
     * Generate reflected vector
     */
    r = reflect(eye, normalize(normal));

    /*
     * Rotate vector into the environment frame.
     * This should be the identity matrix if no environment is set.
     */
    wr = model_to_environment * vec4(r, 0.0);
    vec3 wr2 = normalize(wr.xyz);

    /*
     * Convert vector to environment coordinates
     */
    cu = 0.5 + atan(wr2.x, -wr2.z) * 0.159154943091895; /* 1/(2*PI) */
    cv = 0.5 + -wr2.y * 0.5;

    return vec2(cu, cv);
}

vec2 SurfaceMap(in vec3 position, in vec3 normal, in vec2 uv)
{
    if(uv_source == UV_SOURCE_ENV_L) {
        /*
         * Generate U,V for environment assuming local eye.
         *
         * softrend/mapping.c - SurfaceMapEnvironmentLocal()
         */
        vec3 eye = normalize(eye_m.xyz - position);
        uv = SurfaceMapEnvironment(eye, normal, environment);
    } else if(uv_source == UV_SOURCE_ENV_I) {
        /*
         * Generate U,V for environment assuming infinite eye.
         *
         * softrend/mapping.c - SurfaceMapEnvironmentInfinite()
         */
        vec3 eye = normalize(eye_m.xyz);
        uv = SurfaceMapEnvironment(eye, normal, environment);
    } else {
        /* nop */
    }

    /* Apply the map transformation. */
    return (map_transform * vec4(uv, 1.0, 0.0)).xy;
}


void processClipPlanes() {
    for(uint i = 0u; i < num_clip_planes; i++) {
        // calculate signed plane-vertex distance
        float d = dot(clip_planes[i], projection_brender * model_view * vec4(rawPosition.xyz, 1));
        if (d < 0.0) {
            discard;
        }
    }
}

void doDistanceFog() {
    if (fog_enabled) {

        // Compute exponential fog factor
        float linear_depth = (hither_z * yon_z / (yon_z - gl_FragCoord.z * (yon_z - hither_z)));

        if (linear_depth < fog_min) {
            //return;
        }

        float linear_depth_normalized = linear_depth / yon_z;
        float density = 1/fog_max * FOGGING_EMULATE_3DFX_DENSITY_MULTIPLIER;
        float fogging_factor = 1.0 - exp(-density * linear_depth_normalized * linear_depth_normalized);
        fragColour.rgb = mix(fragColour.rgb, fog_colour, clamp(fogging_factor, 0.0, 1.0));
    }
}

void main() {
    vec4 textureColour;

    processClipPlanes();

    vec2 mappedUV = SurfaceMap(rawPosition, rawNormal, uv);

    if (disable_texture) {
        textureColour = surface_colour;
    } else {
        textureColour = texture(main_texture, mappedUV);
        // full black pixel is transparent
        if(!disable_colour_key && textureColour.rgb == vec3(0)) {
            discard;
        }
    }

    if (hd_relief > 0.5 && !disable_texture) {
        textureColour.rgb *= surfaceRelief(mappedUV);
    }

    if (lighting == 1u) {
        fragColour.rgb = colour.rgb * textureColour.rgb;
    } else {
        fragColour.rgb = textureColour.rgb;
    }

    /* Perform gamma correction */
#if ENABLE_GAMMA_CORRECTION
    fragColour.rgb = pow(fragColour.rgb, vec3(1.0 / 1.2));
    // fragColour = adjustContrast(fragColour, 0.1);
    // fragColour = adjustExposure(fragColour, 2.0);
#endif

#if ENABLE_SIMULATE_8BIT_COLOUR
    fragColour = floor(fragColour.rgb * vec3(15.0)) / vec3(15.0);
#endif
#if ENABLE_SIMULATE_16BIT_COLOUR
    float r = floor(fragColour.r * 31.0) / 31.0;
    float g = floor(fragColour.g * 63.0) / 63.0;
    float b = floor(fragColour.b * 31.0) / 31.0;
    fragColour = vec3(r, g, b);
#endif

    if (hd_light > 2.5) {
        // fire: its own light, thinning out where one of its sheets is edge on
        float facing = abs(dot(normalize(normal.xyz), normalize(-position.xyz)));
        fragColour = vec4(textureColour.rgb * pow(facing, 1.4) * 0.62, 1.0);
        return;
    }

    if (hd_light > 1.5) {
        // people: the same key light, wrapped round and without gloss, so they
        // stay readable from any side
        vec3 n = normalize(normal.xyz);
        vec3 v = normalize(-position.xyz);
        if (dot(n, v) < 0.0) {
            n = -n;
        }
        vec3 l = normalize(vec3(0.25, 0.85, 0.46));
        float diffuse = 0.72 + 0.42 * max(dot(n, l), 0.0) + 0.10 * n.y;
        float sheen = pow(1.0 - max(dot(n, v), 0.0), 3.0) * 0.07;
        fragColour.rgb = fragColour.rgb * diffuse + sheen * vec3(0.9, 0.6, 0.45);
    } else if (hd_light > 0.5) {
        // a soft key light from above and in front, a gloss highlight and a
        // warm sheen from the evening sky on surfaces seen edge-on
        vec3 n = normalize(normal.xyz);
        vec3 v = normalize(-position.xyz);
        if (dot(n, v) < 0.0) {
            n = -n;
        }
        vec3 l = normalize(vec3(0.25, 0.85, 0.46));
        float diffuse = 0.50 + 0.52 * max(dot(n, l), 0.0) + 0.08 * n.y;
        float gloss = pow(max(dot(reflect(-l, n), v), 0.0), 22.0) * 0.34;
        float sheen = pow(1.0 - max(dot(n, v), 0.0), 4.0) * 0.20;
        fragColour.rgb = fragColour.rgb * diffuse + vec3(gloss) + sheen * vec3(0.9, 0.55, 0.35);
    }

    // Apply alpha transparency
    fragColour.a = alpha;

    // Apply lighting
    if (lighting == 1u && prelit == 0u) {
        fragColour.rgb *= vec3(ka, ka, ka);
    }

    doDistanceFog();
}
