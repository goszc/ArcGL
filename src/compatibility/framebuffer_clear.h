#pragma once

#include "core/gl_types.h"

namespace arcgl {

// Named-clear compatibility wrappers. Genuine driver entry points and fallback
// helpers are resolved per current context through ContextDispatchManager
// (src/interception/context_dispatch.h); no process-global real pointers are
// registered here.
void APIENTRY wrappedClearNamedFramebufferfv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLfloat* value);
void APIENTRY wrappedClearNamedFramebufferiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLint* value);
void APIENTRY wrappedClearNamedFramebufferfi(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             GLfloat depth, GLint stencil);

}  // namespace arcgl
