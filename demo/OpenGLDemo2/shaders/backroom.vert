#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in float aMat;

uniform mat4 uView;
uniform mat4 uProj;

out vec3  vPos;
out vec3  vN;
out vec2  vUV;
out float vMat;

void main() {
    vPos = aPos; vN = aNormal; vUV = aUV; vMat = aMat;
    gl_Position = uProj * uView * vec4(aPos, 1.0);
}
