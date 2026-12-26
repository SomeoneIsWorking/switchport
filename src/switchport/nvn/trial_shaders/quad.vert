#version 450
layout(location = 0) in vec2 place;
layout(location = 1) in vec4 shade;
layout(location = 0) out vec4 color;
void main() {
  gl_Position = vec4(place, 0, 1);
  color = shade;
}
