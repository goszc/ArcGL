#pragma once

#include <atomic>

#include "compatibility/clear_policy.h"
#include "core/config.h"
#include "core/gl_types.h"
#include "hardware/hardware.h"

namespace arcgl {

// Real named-clear entry points captured by wglGetProcAddress dispatch. They are
// only written while the process initializes capabilities, before render calls.
void registerRealClearNamedFv(void* proc);
void registerRealClearNamedIv(void* proc);
void registerRealClearNamedFi(void* proc);

void APIENTRY wrappedClearNamedFramebufferfv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLfloat* value);
void APIENTRY wrappedClearNamedFramebufferiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLint* value);
void APIENTRY wrappedClearNamedFramebufferfi(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             GLfloat depth, GLint stencil);

}  // namespace arcgl
