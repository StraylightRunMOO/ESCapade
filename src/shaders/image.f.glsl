in vec2 v_uv;
uniform sampler2D u_tex;

out vec4 fragColor;

void main() {
    fragColor = prepare_color(texture(u_tex, v_uv));
}
