// SPDX-License-Identifier: GPL-3.0-or-later
#version 440
// Cross-fade between two full-screen images (srcA = old, srcB = new), driven by progress 0..1.
// The new image also settles from a 3% zoom to 100% while it fades in.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float progress;
    float hasA;
    float aspA;
    float aspB;
    float aspS;
};
layout(binding = 1) uniform sampler2D srcA;
layout(binding = 2) uniform sampler2D srcB;

// Emulates PreserveAspectCrop: the texture is the whole image, the screen may have another aspect.
vec2 cover(vec2 uv, float ia) {
    if (ia > aspS) uv.x = 0.5 + (uv.x - 0.5) * aspS / ia;
    else uv.y = 0.5 + (uv.y - 0.5) * ia / aspS;
    return uv;
}

void main() {
    vec2 uv = qt_TexCoord0;
    float p = smoothstep(0.0, 1.0, progress);
    vec2 uvB = 0.5 + (uv - 0.5) / (1.0 + 0.03 * (1.0 - p));
    vec4 a = texture(srcA, cover(uv, aspA)) * hasA;
    vec4 b = texture(srcB, cover(uvB, aspB));
    fragColor = mix(a, b, p) * qt_Opacity;
}
