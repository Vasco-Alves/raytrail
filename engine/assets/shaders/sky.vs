#version 330

// The scene's sky behind the rasterized world (render::draw_sky): one triangle
// over the whole target, made from the vertex index alone (no vertex buffer),
// at (-1,-1), (3,-1) and (-1,3) in clip space; its part on screen is the
// target, each pixel with its place in normalized device coordinates.

out vec2 ndc;

void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    ndc = p;
    gl_Position = vec4(p, 0.0, 1.0);
}
