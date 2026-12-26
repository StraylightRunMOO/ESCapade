void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    vec2 uv = fragCoord / iResolution.xy;
    vec4 t = texture(iChannel0, uv);
    fragColor = vec4(t.rgb * vec3(1.0, 0.92, 0.78), t.a);
}
