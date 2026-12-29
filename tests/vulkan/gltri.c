/* The triangle of vktri through OpenGL ES, to compare what the two drivers
 * send (ASAHI_SHIM_VERBOSE=2 with the drm shim).
 *
 *   gltri [-i] [-z] */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define W 256
#define H 256

static const float verts[] = {
   0.0f, -0.8f, 1, 0, 0, /**/ 0.8f, 0.8f, 0, 1, 0, /**/ -0.8f, 0.8f, 0, 0, 1,
};
static const char *vs =
   "#version 300 es\n"
   "layout(location = 0) in vec2 pos;\n"
   "layout(location = 1) in vec3 col;\n"
   "out highp vec3 vcol;\n"
   "void main() { gl_Position = vec4(pos, 0.0, 1.0); vcol = col; }\n";
static const char *fs =
   "#version 300 es\n"
   "in highp vec3 vcol;\n"
   "layout(location = 0) out highp vec4 frag;\n"
   "void main() { frag = vec4(vcol, 1.0); }\n";

static GLuint
shader(GLenum type, const char *text)
{
   GLuint s = glCreateShader(type);
   glShaderSource(s, 1, &text, NULL);
   glCompileShader(s);
   GLint ok;
   glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
   if (!ok) {
      char log[1024];
      glGetShaderInfoLog(s, sizeof log, NULL, log);
      fprintf(stderr, "%s", log);
      exit(1);
   }
   return s;
}

int
main(int argc, char **argv)
{
   bool indexed = false, depth = false;
   int opt;
   while ((opt = getopt(argc, argv, "iz")) != -1) {
      indexed |= opt == 'i';
      depth |= opt == 'z';
   }

   EGLDisplay d =
      eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
   if (!eglInitialize(d, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API))
      return fprintf(stderr, "no EGL display\n"), 1;
   EGLContext c = eglCreateContext(
      d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT,
      (EGLint[]){EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE});
   if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c))
      return fprintf(stderr, "no context\n"), 1;
   printf("%s\n", glGetString(GL_RENDERER));

   GLuint fb, tex[2], buf[2];
   glGenFramebuffers(1, &fb);
   glBindFramebuffer(GL_FRAMEBUFFER, fb);
   glGenTextures(2, tex);
   glBindTexture(GL_TEXTURE_2D, tex[0]);
   glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
   glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                          tex[0], 0);
   if (depth) {
      glBindTexture(GL_TEXTURE_2D, tex[1]);
      glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT32F, W, H);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                             GL_TEXTURE_2D, tex[1], 0);
      glEnable(GL_DEPTH_TEST);
   }

   GLuint p = glCreateProgram();
   glAttachShader(p, shader(GL_VERTEX_SHADER, vs));
   glAttachShader(p, shader(GL_FRAGMENT_SHADER, fs));
   glLinkProgram(p);
   glUseProgram(p);
   glGenBuffers(2, buf);
   glBindBuffer(GL_ARRAY_BUFFER, buf[0]);
   glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STATIC_DRAW);
   glVertexAttribPointer(0, 2, GL_FLOAT, false, 20, (void *)0);
   glVertexAttribPointer(1, 3, GL_FLOAT, false, 20, (void *)8);
   glEnableVertexAttribArray(0);
   glEnableVertexAttribArray(1);
   glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[1]);
   glBufferData(GL_ELEMENT_ARRAY_BUFFER, 8, (GLushort[]){0, 1, 2, 0},
                GL_STATIC_DRAW);

   glClearColor(0.2f, 0.4f, 0.6f, 1);
   glClear(GL_COLOR_BUFFER_BIT | (depth ? GL_DEPTH_BUFFER_BIT : 0));
   for (int i = 0; i < 1 + depth; i++) {
      glViewport(0, 0, i ? W / 2 : W, H);
      glDepthRangef(0.4f * i, 0.5f + 0.4f * i);
      if (indexed)
         glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, 0);
      else
         glDrawArrays(GL_TRIANGLES, 0, 3);
   }
   glFinish();
   GLenum e = glGetError();
   if (e)
      printf("GL error %#x\n", e);
   return e != 0;
}
