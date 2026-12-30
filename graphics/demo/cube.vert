#version 450
// SPDX-License-Identifier: MPL-2.0
layout(push_constant) uniform P { mat4 m; } p;
layout(location = 0) out vec2 uv;
layout(location = 1) flat out int face;
const vec3 N[6] = vec3[](vec3(1,0,0), vec3(-1,0,0), vec3(0,1,0), vec3(0,-1,0), vec3(0,0,1), vec3(0,0,-1));
const vec2 Q[6] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(1,1), vec2(-1,-1), vec2(1,1), vec2(-1,1));
void main()
{
	face = gl_VertexIndex / 6;
	uv = Q[gl_VertexIndex % 6];
	vec3 n = N[face], a = n.yzx, b = cross(n, a);
	gl_Position = p.m * vec4(n + a * uv.x + b * uv.y, 1);
}
