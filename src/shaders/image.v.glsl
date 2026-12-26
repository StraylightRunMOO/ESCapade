// Instanced image overlay. One triangle strip of 4 vertices per placement.
// a_origin_px is the top-left of the image in framebuffer pixels (Y down).

layout(location = 0) in vec2 a_origin_px;
layout(location = 1) in vec2 a_size_px;

out vec2 v_uv;

void main() {
    int vid = gl_VertexID;
    vec2 corner = vec2(float(vid == 1 || vid == 3),
                       float(vid == 2 || vid == 3));
    v_uv = corner;
    vec2 px = a_origin_px + corner * a_size_px;
    gl_Position = G.projection * vec4(px, 0.0, 1.0);
}
