/* gfx_opengl.cpp -- host OpenGL context setup and the frame, clear and present entry points of the
 * GfxRenderingAPI. Geometry, textures and shaders belong to the native renderer (tgfx_gl.c); the
 * slots filled in at the bottom are the only ones tgfx_frame.c calls, and the rest of the table
 * is NULL. */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(GFX_USE_OSMESA)
#include "gfx_osmesa.h"
#elif defined(GFX_USE_EGL)
#include <EGL/egl.h>
#include "gfx_egl.h"   /* gfx_egl_save_depth: TUROK_CAPTURE_DEPTH dump */
#else
#include <SDL.h>
#endif

#ifndef _LANGUAGE_C
#define _LANGUAGE_C
#endif
#include <PR/gbi.h>

#include "glad/glad.h"

#include "system.h"
#include "gfx_rendering_api.h"

static bool gl_es = false;
static bool gl_core_profile = false;
static GLuint opengl_vbo;
static GLuint opengl_vao;

static void APIENTRY gl_debug(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar *msg, const void *p) {
    sysLogPrintf(LOG_WARNING, "GL: (%05x) %s", id, msg);
}

static void gfx_opengl_enable_debug(void) {
    if (GLAD_GL_KHR_debug) {
        glEnable(GL_DEBUG_OUTPUT);
    }
    if (glDebugMessageControl != NULL) {
        // enable everything except some specific spam messages
        const GLuint disable[] = {
            0x20061, /* "Framebuffer detailed info" */
            0x20071  /* "Buffer detailed info" */
        };
        glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, NULL, GL_TRUE);
        glDebugMessageControl(GL_DEBUG_SOURCE_API, GL_DEBUG_TYPE_OTHER, GL_DONT_CARE, 2, disable, GL_FALSE);
    }
    if (glDebugMessageCallback != NULL) {
        glDebugMessageCallback(gl_debug, NULL);
    }
}

static bool gfx_opengl_supports_framebuffers(void) {
    if (GLVersion.major > 2) {
        // GL3.0+ supports everything we need, but we'll still check it for sanity
        return (glad_glFramebufferRenderbuffer && glad_glBlitFramebuffer && glad_glRenderbufferStorageMultisample);
    }
    if (GLAD_GL_ARB_framebuffer_object) {
        // some implementations might be missing these
        return (glad_glBlitFramebuffer && glad_glRenderbufferStorageMultisample);
    }
    if (GLAD_GL_EXT_framebuffer_object && GLAD_GL_EXT_framebuffer_blit && GLAD_GL_EXT_framebuffer_multisample) {
        // sanity check
        return (glad_glFramebufferRenderbuffer && glad_glBlitFramebuffer && glad_glRenderbufferStorageMultisample);
    }
    // nothing
    return false;
}

static bool gfx_opengl_supports_shaders(void) {
    if (GLVersion.major > 2) {
        // should support GLSL130+
        return true;
    }

    // check supported GLSL version
    const char *ver = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);
    if (ver) {
        int maj = 0, min = 0;
        sscanf(ver, "%d.%d", &maj, &min);
        if (maj > 1 || (maj == 1 && min > 20)) {
            // above 120, should be fine
            return true;
        }
    }

    // check for extension that adds textureSize
    return GLAD_GL_EXT_gpu_shader4;
}

static void gfx_opengl_log_info(void) {
    const char *version = (const char *)glGetString(GL_VERSION);
    const char *vendor = (const char *)glGetString(GL_VENDOR);
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    const char *glsl_version = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);
    sysLogPrintf(LOG_NOTE, "GL: version: %s", version ? version : "unknown");
    sysLogPrintf(LOG_NOTE, "GL: vendor: %s", vendor ? vendor : "unknown");
    sysLogPrintf(LOG_NOTE, "GL: renderer: %s", renderer ? renderer : "unknown");
    sysLogPrintf(LOG_NOTE, "GL: GLSL version: %s", glsl_version ? glsl_version : "unknown");
    sysLogPrintf(LOG_NOTE, "GL: ARB_framebuffer_object: %s", gfx_opengl_supports_framebuffers() ? "yes" : "no");
    sysLogPrintf(LOG_NOTE, "GL: ARB_depth_clamp: %s", GLAD_GL_ARB_depth_clamp ? "yes" : "no");
    sysLogPrintf(LOG_NOTE, "GL: ARB_texture_mirror_clamp_to_edge: %s", GLAD_GL_ARB_texture_mirror_clamp_to_edge ? "yes" : "no");
}

#if defined(GFX_USE_OSMESA)
#define GL_PROC_ADDR(n) OSMesaGetProcAddress(n)
#elif defined(GFX_USE_EGL)
#define GL_PROC_ADDR(n) ((void *)eglGetProcAddress(n))
#else
#define GL_PROC_ADDR(n) SDL_GL_GetProcAddress(n)
#endif

static void *gl_load_proc(const char *name) {
    void *ret = GL_PROC_ADDR(name);
    if (ret) {
        return ret;
    }

    // try with postfixes
    static const char *post[] = { "ARB", "EXT" };
    char tmp[256] = { 0 };
    for (size_t i = 0; i < sizeof(post) / sizeof(*post); ++i) {
        snprintf(tmp, sizeof(tmp), "%s%s", name, post[i]);
        ret = GL_PROC_ADDR(tmp);
        if (ret) {
            return ret;
        }
    }

    sysLogPrintf(LOG_ERROR, "GL: could not find function: %s", name);

    return NULL;
}

static void gfx_opengl_init_extensions(void) {
    // patch up some extension values and pointers
    if (!GLAD_GL_ARB_depth_clamp) {
        if (GLAD_GL_EXT_depth_clamp || GLAD_GL_NV_depth_clamp) {
            GLAD_GL_ARB_depth_clamp = 1;
        } else if (!gl_es && GLVersion.major >= 3) {
            // GL3.2+ should have depth_clamp as part of the spec, but some devices don't report it for some reason
            GLAD_GL_ARB_depth_clamp = (GLVersion.major > 3 || (GLVersion.major == 3 && GLVersion.minor >= 2));
        }
    }

    if (!GLAD_GL_ARB_texture_mirror_clamp_to_edge) {
        GLAD_GL_ARB_texture_mirror_clamp_to_edge = GLAD_GL_EXT_texture_mirror_clamp_to_edge;
    }

    if (GLVersion.major < 3 && !GLAD_GL_ARB_framebuffer_object) {
        if (GLAD_GL_EXT_framebuffer_object && GLAD_GL_EXT_framebuffer_blit && GLAD_GL_EXT_framebuffer_multisample) {
            // because of the way glad works we'll have to copy the pointers over
            glad_glGenFramebuffers = glad_glGenFramebuffersEXT;
            glad_glGenRenderbuffers = glad_glGenRenderbuffersEXT;
            glad_glDeleteFramebuffers = glad_glDeleteFramebuffersEXT;
            glad_glDeleteRenderbuffers = glad_glDeleteRenderbuffersEXT;
            glad_glBindFramebuffer = glad_glBindFramebufferEXT;
            glad_glBindRenderbuffer = glad_glBindRenderbufferEXT;
            glad_glFramebufferRenderbuffer = glad_glFramebufferRenderbufferEXT;
            glad_glFramebufferTexture2D = glad_glFramebufferTexture2DEXT;
            glad_glRenderbufferStorage = glad_glRenderbufferStorageEXT;
            glad_glRenderbufferStorageMultisample = glad_glRenderbufferStorageMultisampleEXT;
            glad_glBlitFramebuffer = glad_glBlitFramebufferEXT;
        }
    }
}

static void gfx_opengl_init(void) {
#if defined(GFX_USE_OSMESA) || defined(GFX_USE_EGL)
    if (!gladLoadGLLoader(gl_load_proc) || glGetString == NULL || glEnable == NULL) {
        sysFatalError("Could not load OpenGL (headless).");
    }
    // OSMesa (llvmpipe) / EGL surfaceless both hand us a compatibility desktop GL context.
    gl_core_profile = false;
    gl_es = false;
#else
    if (!gladLoadGLLoader(gl_load_proc) || glGetString == NULL || glEnable == NULL) {
        sysFatalError("Could not load OpenGL.\nReported SDL error: %s", SDL_GetError());
    }

    // check if we're using ES or core, which have more limited feature sets
    int val = 0;
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, &val);
    gl_core_profile = (val == SDL_GL_CONTEXT_PROFILE_CORE);
    gl_es = (val == SDL_GL_CONTEXT_PROFILE_ES);
#endif

    gfx_opengl_init_extensions();

    if (sysArgCheck("--debug-gl")) {
        gfx_opengl_enable_debug();
        // dump version info as early as possible
        gfx_opengl_log_info();
    }

    if (GLVersion.major < 2 || (GLVersion.major == 2 && GLVersion.minor < 1)) {
        const char *ver = (const char *)glGetString(GL_VERSION);
        sysFatalError("Could not load OpenGL 2.1.\nReported version: %d.%d (%s)",
            GLVersion.major, GLVersion.minor, ver ? ver : "unknown");
    }

    if (!gfx_opengl_supports_shaders()) {
        sysLogPrintf(LOG_WARNING, "GL: GLSL 1.30 may be unsupported");
        // maybe replace this with sysFatalError, though the GLSL compiler will cause that later anyway
    }

    glGenBuffers(1, &opengl_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, opengl_vbo);

    if (gl_core_profile || gl_es
#if defined(GFX_USE_EGL)
        /* EGL/GBM may hand back a CORE context (no default VAO) even when we request compat, and
         * the headless path hardcodes gl_core_profile=false — without a bound VAO glDrawArrays
         * silently renders nothing (the all-black FBO). Bind one unconditionally here; harmless
         * in a compat context. */
        || true
#endif
        ) {
        // warn user that funny things can happen
        sysLogPrintf(LOG_WARNING, "GL: using core profile or ES, watch out for errors");
        // core/es will explode if we don't use a VAO for our VBO
        glGenVertexArrays(1, &opengl_vao);
        glBindVertexArray(opengl_vao);
    }

    if (GLAD_GL_ARB_depth_clamp) {
        glEnable(GL_DEPTH_CLAMP);
    }
    glDepthFunc(GL_LEQUAL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static void gfx_opengl_start_frame(void) {
}

static void gfx_opengl_end_frame(void) {
    glFlush();
}

static void gfx_opengl_finish_render(void) {
}

/* The default framebuffer is the only render target; its size is whatever the window reports. */
static void gfx_opengl_update_framebuffer_parameters(int fb_id, uint32_t width, uint32_t height, uint32_t msaa_level,
                                                     bool opengl_invert_y, bool render_target, bool has_depth_buffer,
                                                     bool can_extract_depth) {
    (void) fb_id; (void) width; (void) height; (void) msaa_level; (void) opengl_invert_y;
    (void) render_target; (void) has_depth_buffer; (void) can_extract_depth;
}

/* There are no offscreen targets: draws go to the default framebuffer or the internal-resolution
 * target bound by internal_res_bind. */
bool gfx_opengl_start_draw_to_framebuffer(int fb_id, float noise_scale) {
    (void) fb_id; (void) noise_scale;
    return false;
}

void gfx_opengl_clear_framebuffer(bool clear_color, bool clear_depth) {
    /* TUROK_CAPTURE_DEPTH: dump on every depth-only clear. The mid-frame weapon z-clear is the last
     * one of the frame, so the file left after the capture frame holds the world's depth. */
    if (clear_depth && !clear_color) {
#if defined(GFX_USE_EGL)
        const char *dp = getenv("TUROK_CAPTURE_DEPTH");
        if (dp && *dp) gfx_egl_save_depth(dp);
#endif
    }
    glDisable(GL_SCISSOR_TEST);

    GLbitfield mask = 0;
    if (clear_color) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        mask |= GL_COLOR_BUFFER_BIT;
    }
    if (clear_depth) {
        glDepthMask(GL_TRUE);
        mask |= GL_DEPTH_BUFFER_BIT;
    }
    glClear(mask);
    if (clear_depth) {
        glDepthMask(GL_FALSE);   /* tgfx_gl sets the depth mask on every draw */
    }

    glEnable(GL_SCISSOR_TEST);
}

/* Internal-resolution render target: a self-contained FBO, colour texture and depth renderbuffer. */
static GLuint   s_ires_fbo = 0, s_ires_color = 0, s_ires_depth = 0;
static uint32_t s_ires_w = 0, s_ires_h = 0;

void gfx_opengl_internal_res_bind(uint32_t width, uint32_t height) {
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    if (!s_ires_fbo) {
        glGenFramebuffers(1, &s_ires_fbo);
        glGenTextures(1, &s_ires_color);
        glGenRenderbuffers(1, &s_ires_depth);
    }
    if (s_ires_w != width || s_ires_h != height) {
        glBindTexture(GL_TEXTURE_2D, s_ires_color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, (GLsizei)width, (GLsizei)height, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);

        glBindRenderbuffer(GL_RENDERBUFFER, s_ires_depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (GLsizei)width, (GLsizei)height);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);

        glBindFramebuffer(GL_FRAMEBUFFER, s_ires_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_ires_color, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s_ires_depth);

        s_ires_w = width;
        s_ires_h = height;
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, s_ires_fbo);
    }
}

/* Blits the internal target to screen_fb with GL_LINEAR (a genuine up/downscale). screen_fb is
 * cleared to black first, which gives the letterbox bars for an aspect-mismatched destination;
 * it is not always GL id 0 (the window backend supplies it). */
void gfx_opengl_internal_res_present(uint32_t screen_fb, int dst_x, int dst_y, int dst_width, int dst_height) {
    if (!s_ires_fbo) return;
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, screen_fb);
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s_ires_fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBlitFramebuffer(0, 0, (GLint)s_ires_w, (GLint)s_ires_h,
                       dst_x, dst_y, dst_x + dst_width, dst_y + dst_height,
                       GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glEnable(GL_SCISSOR_TEST);
}

struct GfxRenderingAPI gfx_opengl_api = {
    nullptr,   // get_name
    nullptr,   // get_max_texture_size
    nullptr,   // get_clip_parameters
    nullptr,   // unload_shader
    nullptr,   // load_shader
    nullptr,   // create_and_load_new_shader
    nullptr,   // lookup_shader
    nullptr,   // shader_get_info
    nullptr,   // clear_shaders
    nullptr,   // new_texture
    nullptr,   // select_texture
    nullptr,   // upload_texture
    nullptr,   // set_sampler_parameters
    nullptr,   // set_depth_mode
    nullptr,   // set_depth_range
    nullptr,   // set_viewport
    nullptr,   // set_scissor
    nullptr,   // set_use_alpha
    nullptr,   // draw_triangles
    gfx_opengl_init,
    nullptr,   // on_resize
    gfx_opengl_start_frame,
    gfx_opengl_end_frame,
    gfx_opengl_finish_render,
    nullptr,   // create_framebuffer
    gfx_opengl_update_framebuffer_parameters,
    gfx_opengl_start_draw_to_framebuffer,
    nullptr,   // copy_framebuffer
    gfx_opengl_clear_framebuffer,
    nullptr,   // resolve_msaa_color_buffer
    nullptr,   // get_framebuffer_texture_id
    nullptr,   // select_texture_fb
    nullptr,   // delete_texture
    nullptr,   // set_texture_filter
    nullptr,   // get_texture_filter
    nullptr,   // set_mipmap_filter
    nullptr,   // set_anisotropy_level
    nullptr,   // get_max_anisotropy_level
    nullptr,   // invalidate_texture_cache
    nullptr,   // set_fog
    gfx_opengl_internal_res_bind,
    gfx_opengl_internal_res_present,
};
