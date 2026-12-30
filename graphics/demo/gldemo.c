// SPDX-License-Identifier: MPL-2.0
// OpenGL cube. opengl32.dll next to this file is Mesa's, on top of Vulkan
#include "common.h"
#include <GL/gl.h>
#include <GL/glext.h>
#define F(X) X(PFNGLCREATESHADERPROC, glCreateShader) X(PFNGLSHADERSOURCEPROC, glShaderSource) X(PFNGLCOMPILESHADERPROC, glCompileShader) X(PFNGLGETSHADERIVPROC, glGetShaderiv) X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, glCreateProgram) X(PFNGLATTACHSHADERPROC, glAttachShader) X(PFNGLLINKPROGRAMPROC, glLinkProgram) X(PFNGLUSEPROGRAMPROC, glUseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) X(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv) X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray)
#define X(t, n) static t n;
F(X)
#undef X
static const char *VS = "#version 330\nuniform mat4 m; out vec2 uv; flat out int face;\n"
"const vec3 N[6] = vec3[](vec3(1,0,0), vec3(-1,0,0), vec3(0,1,0), vec3(0,-1,0), vec3(0,0,1), vec3(0,0,-1));\n"
"const vec2 Q[6] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(1,1), vec2(-1,-1), vec2(1,1), vec2(-1,1));\n"
"void main() { face = gl_VertexID / 6; uv = Q[gl_VertexID % 6]; vec3 n = N[face], a = n.yzx, b = cross(n, a); gl_Position = m * vec4(n + a * uv.x + b * uv.y, 1); gl_Position.z = 2 * gl_Position.z - gl_Position.w; }\n";
static const char *FS = "#version 330\nin vec2 uv; flat in int face; out vec4 color;\n"
"const vec3 C[4] = vec3[](vec3(0.949,0.314,0.133), vec3(0.498,0.729,0.0), vec3(1.0,0.725,0.0), vec3(0.0,0.643,0.937));\n"
"void main() { vec2 a = abs(uv); int q = (uv.x > 0 ? 1 : 0) + (uv.y > 0 ? 2 : 0); bool gap = min(a.x, a.y) < 0.05 || max(a.x, a.y) > 0.9; color = vec4(gap ? vec3(0.12, 0.14, 0.2) : C[q] * (1.0 - 0.12 * float(face % 3)), 1); }\n";
static HDC Dc; static GLint M; static uint32_t Px[SIDE * SIDE];
static GLuint sh(GLenum t, const char *s) { char e[2000] = ""; GLint ok; GLuint o = glCreateShader(t); glShaderSource(o, 1, &s, NULL); glCompileShader(o); glGetShaderiv(o, GL_COMPILE_STATUS, &ok); if (!ok) { glGetShaderInfoLog(o, sizeof e, NULL, e); say("shader: %s\n", e); } return o; }
static void draw(float a) { float m[16]; turn(a, m); glViewport(0, 0, SIDE, SIDE); glClearColor(0.063f, 0.094f, 0.125f, 1); glClear(GL_COLOR_BUFFER_BIT); glUniformMatrix4fv(M, 1, GL_FALSE, m); glDrawArrays(GL_TRIANGLES, 0, 36); }
static int frame(float a) { Step = "frame"; draw(a); Step = "present"; return !SwapBuffers(Dc); }
int main(int c, char **v)
{
	begin(c, v, "gldemo.txt"); say("OPENGL\n"); if (window("OpenGL")) return 1; Dc = GetDC(Win);
	PIXELFORMATDESCRIPTOR p = { sizeof p, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 }; p.cDepthBits = 24;
	Step = "pixel format"; int f = ChoosePixelFormat(Dc, &p); if (!f || !SetPixelFormat(Dc, f, &p)) { say("pixel format %d: error %lu\n", f, GetLastError()); return 2; }
	Step = "context"; HGLRC g = wglCreateContext(Dc); if (!g || !wglMakeCurrent(Dc, g)) { say("no context: error %lu\n", GetLastError()); return 2; }
	Step = "first questions"; say("%s | %s | %s\n", glGetString(GL_VENDOR), glGetString(GL_RENDERER), glGetString(GL_VERSION));
#define X(t, n) if (!(n = (t)wglGetProcAddress(#n))) { say(#n " is missing\n"); return 2; }
	F(X)
#undef X
	BOOL (WINAPI *si)(int) = (void *)wglGetProcAddress("wglSwapIntervalEXT"); if (si) si(0);
	Step = "shaders"; GLuint o = glCreateProgram(), va; glAttachShader(o, sh(GL_VERTEX_SHADER, VS)); glAttachShader(o, sh(GL_FRAGMENT_SHADER, FS)); glLinkProgram(o); glUseProgram(o); M = glGetUniformLocation(o, "m"); glGenVertexArrays(1, &va); glBindVertexArray(va); glEnable(GL_CULL_FACE);
	Step = "first frame"; draw(0.7f); Step = "read back"; glReadPixels(0, 0, SIDE, SIDE, GL_BGRA, GL_UNSIGNED_BYTE, Px); int bad = check(Px, "gl.bmp", 1); if (glGetError()) { say("OpenGL reports an error\n"); bad = 1; }
	bad |= loop("OpenGL", frame); say(bad ? "OPENGL: SOMETHING IS WRONG\n" : "OPENGL WORKS\n"); return bad ? 3 : 0;
}
