##ifdef GL_ES
#version 300 es
precision mediump float;
##endif
##ifdef GL_CORE
#version 140
##endif

out vec2 uv;

void main()
{
    /* one triangle over the whole viewport */
    vec2 corner = vec2(float((gl_VertexID & 1) << 2), float((gl_VertexID & 2) << 1));
    uv = corner * 0.5;
    gl_Position = vec4(corner - 1.0, 0.0, 1.0);
}
