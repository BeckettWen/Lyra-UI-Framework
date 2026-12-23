#version 450

layout(set = 0, binding = 0) uniform sampler2D sourceImage;
layout(push_constant) uniform BlurPushConstants {
    vec2 texelSize;
    float sigma;
    float horizontal;
} pc;

layout(location = 0) out vec4 outColor;

void main() {
    vec2 uv = gl_FragCoord.xy * pc.texelSize;
    if (pc.sigma <= 0.0) {
        vec4 source = texture(sourceImage, uv);
        if (pc.horizontal < -0.5 && source.a > 0.0001)
            source.rgb /= source.a;
        outColor = source;
        return;
    }

    const float weights[9] = float[9](
        0.02763055, 0.06628225, 0.12383154, 0.18017382,
        0.20416369,
        0.18017382, 0.12383154, 0.06628225, 0.02763055
    );
    vec2 axis = (pc.horizontal > 0.5)
        ? vec2(pc.texelSize.x, 0.0)
        : vec2(0.0, pc.texelSize.y);
    float sigma = max(pc.sigma, 0.5);
    vec4 sum = vec4(0.0);
    for (int tap = -4; tap <= 4; ++tap) {
        float offset = float(tap) * sigma * 0.5;
        sum += texture(sourceImage, uv + axis * offset) * weights[tap + 4];
    }
    outColor = sum;
}
