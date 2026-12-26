#version 450
layout(set = 2, binding = 1) uniform Source { uvec4 value; } source;
layout(location = 0) in vec4 shade;
layout(location = 0) out vec4 color;
void main() {
  color = shade * vec4(source.value);
}
