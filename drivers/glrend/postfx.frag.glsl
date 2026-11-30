##ifdef GL_ES
#version 300 es
precision mediump float;
##endif
##ifdef GL_CORE
#version 140
##endif

/*
 * Finishing touches on the 3D view: smoother edges, a soft glow round bright
 * lights and windows, and a slightly richer colour.
 */
in vec2 uv;
out vec4 fragColour;

uniform sampler2D picture; /* the finished view, with mipmaps */
uniform vec2 texel;        /* size of one pixel of it */

float luma(in vec3 c)
{
    return dot(c, vec3(0.299, 0.587, 0.114));
}

vec3 at(in vec2 p)
{
    return textureLod(picture, p, 0.0).rgb;
}

/* edge smoothing after Timothy Lottes' FXAA */
vec3 smoothed(in vec2 p)
{
    vec3 middle = at(p);
    float nw = luma(at(p + vec2(-0.5, -0.5) * texel));
    float ne = luma(at(p + vec2(0.5, -0.5) * texel));
    float sw = luma(at(p + vec2(-0.5, 0.5) * texel));
    float se = luma(at(p + vec2(0.5, 0.5) * texel));
    float m = luma(middle);
    float low = min(m, min(min(nw, ne), min(sw, se)));
    float high = max(m, max(max(nw, ne), max(sw, se)));
    if (high - low < max(0.04, high * 0.12)) {
        return middle;
    }
    vec2 along = vec2((sw + se) - (nw + ne), (nw + sw) - (ne + se));
    float reduce = max((nw + ne + sw + se) * 0.03125, 0.0078125);
    along = clamp(along / (min(abs(along.x), abs(along.y)) + reduce), vec2(-8.0), vec2(8.0)) * texel;
    vec3 near = 0.5 * (at(p - along / 6.0) + at(p + along / 6.0));
    vec3 far = 0.5 * near + 0.25 * (at(p - along * 0.5) + at(p + along * 0.5));
    float f = luma(far);
    return (f < low || f > high) ? near : far;
}

/* what shines out of the bright parts, gathered from smaller copies of the view */
vec3 glow(in vec2 p)
{
    vec3 total = vec3(0.0);
    for (int level = 3; level <= 5; level++) {
        vec2 step = texel * exp2(float(level));
        vec3 sum = vec3(0.0);
        for (int y = -1; y <= 1; y++) {
            for (int x = -1; x <= 1; x++) {
                vec3 c = textureLod(picture, p + vec2(float(x), float(y)) * step, float(level)).rgb;
                float weight = (x == 0 ? 2.0 : 1.0) * (y == 0 ? 2.0 : 1.0);
                /* by how bright it looks, so deep reds and blues stay put */
                sum += weight * c * clamp((luma(c) - 0.6) / 0.4, 0.0, 1.0);
            }
        }
        total += sum / 16.0;
    }
    return total / 3.0;
}

void main()
{
    vec3 c = smoothed(uv);

    /* screen blend, so bright parts never clip */
    vec3 g = min(glow(uv) * 0.45, 1.0);
    c = 1.0 - (1.0 - c) * (1.0 - g);

    /* a little more colour and contrast */
    c = mix(vec3(luma(c)), c, 1.05);
    c = clamp(c, 0.0, 1.0);
    c = mix(c, c * c * (3.0 - 2.0 * c), 0.08);

    fragColour = vec4(c, 1.0);
}
