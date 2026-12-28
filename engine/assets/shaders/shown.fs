#version 330

// How a surface is drawn, in place of its colour (render::Shown): each of its triangles in
// a colour of its own, or how far each pixel is. With depth.vs: nothing comes from the
// vertices but where they fall.
//
// It's a program of its own, and not a part of lighting.fs, because in Mesa's software
// renderer (llvmpipe, 26.0) a shader that asks which triangle it's in, gl_PrimitiveID, gets
// whatever else its vertices send mixed up, even while it makes no use of the answer.

uniform int  shown;  // 1, each triangle; 2, the distances
uniform vec2 pixels; // the image's size
uniform vec2 spread; // how far to the side its edges look, a unit ahead of the camera

out vec4 finalColor;

// How far the pixel is along the way the camera looks, which is what the depth buffer
// tells apart: the w the vertex shader left, whose inverse comes here.
float ahead() { return 1.0 / gl_FragCoord.w; }

// A colour for a triangle, by its number in its mesh: two side by side look apart.
// (As lit from the eye, by the way its plane faces, so that the shape shows.)
vec3 triangle_color() {
    uint v = uint(gl_PrimitiveID) * 747796405u + 2891336453u; // PCG's hash, as the tracer's
    v = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
    v = (v >> 22u) ^ v;
    float hue = float(v & 0xffffu) / 65535.0, value = 0.75 + 0.25 * float(v >> 16u) / 65535.0;
    vec3  tint = 0.6 + 0.4 * cos(6.2831853 * (hue + vec3(0.0, 0.33, 0.67)));
    vec3  point = ahead() * vec3((2.0 * gl_FragCoord.xy / pixels - 1.0) * spread, -1.0); // from the eye
    vec3  plane = normalize(cross(dFdx(point), dFdy(point)));
    return tint * value * (0.4 + 0.6 * abs(dot(plane, normalize(point))));
}

void main() {
    finalColor = vec4(shown == 1 ? triangle_color() : vec3(1.0 / (1.0 + 0.1 * ahead())), 1.0);
}
