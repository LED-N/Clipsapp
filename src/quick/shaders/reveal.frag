#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 dimensions;
    vec2 centre;
    float radius;
    vec4 inkColor;
};
layout(binding = 1) uniform sampler2D source;
void main() {
    float distanceToEdge = length(qt_TexCoord0 * dimensions - centre) - radius;
    vec4 old = texture(source, qt_TexCoord0);
    float glow = (1.0 - smoothstep(0.0, 30.0, abs(distanceToEdge))) * .12;
    fragColor = mix(old, inkColor, glow) * (smoothstep(-3., 12., distanceToEdge) * qt_Opacity);
}
