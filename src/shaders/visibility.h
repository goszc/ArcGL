#pragma once

#include "core/gl_types.h"

namespace arcgl {
void APIENTRY wrappedShaderSource(GLuint shader, GLsizei count, const char* const* strings,
                                 const GLint* lengths);
}  // namespace arcgl
