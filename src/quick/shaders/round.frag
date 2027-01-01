#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 dimensions;
    float corner;
    vec2 fit;
};
layout(binding = 1) uniform sampler2D source;
void main() {
    vec2 uv = qt_TexCoord0 - vec2(.5);
    vec2 d = abs(uv) * dimensions - dimensions * .5 + vec2(corner);
    float edge = length(max(d, vec2(0))) - corner;
    float aa = max(fwidth(edge), .001);
    float mask = 1.0 - smoothstep(-.5 * aa, .5 * aa, edge);
    fragColor = texture(source, uv * fit + vec2(.5)) * (qt_Opacity * mask);
}
