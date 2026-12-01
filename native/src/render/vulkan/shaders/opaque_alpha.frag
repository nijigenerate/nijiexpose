#version 450
layout(push_constant) uniform Matte { vec4 color; } matte;
layout(location = 0) out vec4 outColor;
void main() {
    outColor = vec4(matte.color.rgb, 1.0);
}
