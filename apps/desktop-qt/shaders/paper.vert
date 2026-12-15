#version 440
layout(location=0) in vec4 vertex;
layout(location=1) in vec2 texCoord;
layout(location=2) in float piece;
layout(location=0) out vec2 uv;
layout(location=1) out float imagePiece;
layout(std140,binding=0) uniform buf { mat4 matrix; float opacity; int appearance; vec4 surface; vec4 address0; vec4 address1; } ub;
void main() { uv=texCoord; imagePiece=piece; gl_Position=ub.matrix*vertex; }
