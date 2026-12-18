// SPDX-License-Identifier: GPL-3.0-or-later
#version 440
// One picker card in a single pass: the image cover-cropped into a rounded rectangle, with a
// horizontal parallax shift. Replaces a MultiEffect mask, which needed two off-screen layers per card.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 px;          // card size in pixels
    float radius;     // corner radius in pixels
    float imgAspect;  // image width / height
    float parallax;   // -1..1: which part of the wider-than-card image shows
    float extra;      // how much wider than the card the image is drawn (0.16 = 16%)
};
layout(binding = 1) uniform sampler2D source;

void main() {
    vec2 uv = qt_TexCoord0;
    // The image fills a frame (1 + extra) times the card size; the card shows a window into it,
    // centred vertically and slid horizontally by parallax.
    float k = 1.0 / (1.0 + extra);
    vec2 f = vec2(uv.x * k + 0.5 * extra * k * (1.0 + parallax), uv.y * k + 0.5 * extra * k);
    // Cover-crop the image into that frame, which has the card's aspect.
    float cardAspect = px.x / max(px.y, 1.0);
    if (imgAspect > cardAspect) f.x = 0.5 + (f.x - 0.5) * cardAspect / imgAspect;
    else f.y = 0.5 + (f.y - 0.5) * imgAspect / cardAspect;
    // Rounded-rectangle coverage from a signed distance, anti-aliased over one pixel.
    vec2 q = abs((uv - 0.5) * px) - 0.5 * px + radius;
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    float a = clamp(0.5 - d, 0.0, 1.0);
    fragColor = texture(source, f) * a * qt_Opacity;
}
