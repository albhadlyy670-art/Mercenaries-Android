#include "gfx/gl.h"

#include <SDL3/SDL.h>

#include "platform/log.h"

#define NW_GL_DEFINE(ret, name, params) PFN_nw_##name nw_##name;
NW_GL_FUNCTIONS(NW_GL_DEFINE)
#undef NW_GL_DEFINE

#ifdef __ANDROID__
/* Desktop-only calls: ES has no wireframe, and only the float form of glClearDepth. */
static void es_polygon_mode(GLenum face, GLenum mode) { (void)face; (void)mode; }
static void es_clear_depth(GLdouble depth)
{
    ((void (*)(GLfloat))SDL_GL_GetProcAddress("glClearDepthf"))((GLfloat)depth);
}
static SDL_FunctionPointer gl_proc(const char *name)
{
    if (!SDL_strcmp(name, "glPolygonMode")) return (SDL_FunctionPointer)es_polygon_mode;
    if (!SDL_strcmp(name, "glClearDepth")) return (SDL_FunctionPointer)es_clear_depth;
    return SDL_GL_GetProcAddress(name);
}
#else
#define gl_proc SDL_GL_GetProcAddress
#endif

bool nw_gl_load(void)
{
    bool ok = true;
#define NW_GL_LOAD(ret, name, params) \
    nw_##name = (PFN_nw_##name)gl_proc(#name); \
    if (!nw_##name) { \
        nw_log_error(NW_LOG_GL, "GL function %s is missing", #name); \
        ok = false; \
    }
    NW_GL_FUNCTIONS(NW_GL_LOAD)
#undef NW_GL_LOAD
    return ok;
}
