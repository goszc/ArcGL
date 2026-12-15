#pragma once

#include <atomic>

#include "core/gl_types.h"

namespace arcgl {

void registerRealMultiDrawCountArb(void* proc);
void registerRealMultiDrawCountCore(void* proc);
bool registerRealMultiDrawIndirect(void* proc);

void APIENTRY wrappedMultiDrawElementsIndirectCountArb(GLenum mode, GLenum type, const void* indirect,
                                                       GLintptr drawcount, GLsizei maxdrawcount,
                                                       GLsizei stride);
void APIENTRY wrappedMultiDrawElementsIndirectCountCore(GLenum mode, GLenum type, const void* indirect,
                                                        GLintptr drawcount, GLsizei maxdrawcount,
                                                        GLsizei stride);

// Returns true only when a semantics-preserving substitution is configured and
// safe. Currently always false: the driver performance question is still under
// measurement and a generic MDI replacement cannot infer command-buffer
// inactive-entry semantics.
bool indirectCountSubstitutionAvailable();

}  // namespace arcgl
