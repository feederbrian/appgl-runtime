#pragma once

#include "../debug/CoverageStore.h"
#include "../generated/gl_dispatch.gen.h"

namespace appgl {

// GL_AMD_performance_monitor (AppGLPerformanceMonitor.cpp): the eleven
// commands of the extension, resolved while its name is requested
// (extensions::amdPerformanceMonitorRequested).
void installPerformanceMonitorDispatch(GLDispatchTable& dispatch, CoverageStore& coverage);

}  // namespace appgl
