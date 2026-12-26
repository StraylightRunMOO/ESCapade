void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    vec2 uv = fragCoord / iResolution.xy;
    vec2 c = uv * 2.0 - 1.0;
    c *= 1.0 + 0.07 * dot(c, c);
    vec2 suv = c * 0.5 + 0.5;
    if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    float ca = 0.0016;
    vec3 col;
    col.r = texture(iChannel0, suv + vec2(ca, 0.0)).r;
    col.g = texture(iChannel0, suv).g;
    col.b = texture(iChannel0, suv - vec2(ca, 0.0)).b;
    float scan = 0.86 + 0.14 * sin(suv.y * iResolution.y * 3.14159265);
    float vig = smoothstep(1.45, 0.35, length(c));
    float pulse = 0.97 + 0.03 * sin(iTime * 7.0);
    float mask = 0.96 + 0.04 * sin(suv.x * iResolution.x * 3.14159265);
    fragColor = vec4(col * scan * vig * pulse * mask, 1.0);
}
