#version 450
// SPDX-License-Identifier: MPL-2.0
layout(location = 0) in vec2 uv;
layout(location = 1) flat in int face;
layout(location = 0) out vec4 color;
const vec3 C[4] = vec3[](vec3(0.949,0.314,0.133), vec3(0.498,0.729,0.0), vec3(1.0,0.725,0.0), vec3(0.0,0.643,0.937));
void main()
{
	/* the four squares on every side */
	vec2 a = abs(uv);
	int q = (uv.x > 0 ? 1 : 0) + (uv.y > 0 ? 2 : 0);
	bool gap = min(a.x, a.y) < 0.05 || max(a.x, a.y) > 0.9;
	color = vec4(gap ? vec3(0.12, 0.14, 0.2) : C[q] * (1.0 - 0.12 * float(face % 3)), 1);
}
