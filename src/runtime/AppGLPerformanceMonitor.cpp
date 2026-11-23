// GL_AMD_performance_monitor: performance monitors and one group of
// counters.
//
// The group holds the pipeline statistics the runtime counts for the query
// targets of GL 4.6 section 4.2 (VERTICES_SUBMITTED to
// CLIPPING_OUTPUT_PRIMITIVES): each counter of a monitor's session counts
// what a query of its target would count over the session, by the same
// counting. While a session is active the monitor keeps, for each selected
// counter, a query object of the counter's target active, under a name the
// query commands never hand out (they count up from 1) and with an index no
// query command takes (an index is below MAX_VERTEX_STREAMS), so the drawing
// and dispatch commands count into it as into any active query of the
// target, and the application's own queries of the same target are not
// affected. Every counter is a 64-bit unsigned integer (UNSIGNED_INT64_AMD)
// of range [0, 2^64 - 1], and a result holds, for each selected counter in
// counter order, the group, the counter and the 64-bit value.
//
// One session is active at a time: BeginPerfMonitorAMD while a monitor is
// active generates INVALID_OPERATION, as the extension's errors say. Where
// its text leaves the behaviour open:
//  - BeginPerfMonitorAMD, EndPerfMonitorAMD and GetPerfMonitorCounterDataAMD
//    generate INVALID_VALUE for a name that is not a monitor's, as
//    SelectPerfMonitorCountersAMD and DeletePerfMonitorsAMD do;
//  - a session may begin with no counter selected, and its result is empty;
//  - SelectPerfMonitorCountersAMD during a session restarts the counters of
//    the new selection, and the session stays active;
//  - an unknown counter in SelectPerfMonitorCountersAMD's list generates
//    INVALID_VALUE, as an unknown group does, and leaves the selection;
//  - GetPerfMonitorCounterDataAMD writes nothing when dataSize is below the
//    four bytes of one value, writes 0 for each of its three names while no
//    result is available, and for PERFMON_RESULT_AMD writes the whole
//    records that fit;
//  - GetPerfMonitorCounterInfoAMD and GetPerfMonitorCounterDataAMD generate
//    INVALID_ENUM for a pname they do not take (GL 4.6 section 2.3.1);
//  - the two string queries write at most bufSize - 1 characters and a null
//    terminator and return the length without the terminator, as
//    GetShaderInfoLog does (GL 4.6 section 7.14);
//  - a negative count or size is INVALID_VALUE (GL 4.6 section 2.3.1).
// Every command generates INVALID_OPERATION between Begin and End
// (compatibility profile section 10.7.5) and executes at once while a display
// list is compiled.

#include "AppGLPerformanceMonitor.h"

#include <cstdint>
#include <cstring>
#include <limits>

#include "AppGLRuntime.h"
#include "../context/GLContext.h"
#include "../extensions/ExtensionAdvertising.h"
#include "../generated/gl_function_ids.gen.h"
#include "../objects/GLObjectStore.h"

namespace appgl {
namespace {

struct PerfMonitorCounter {
    const char* name;
    GLenum target;
};

// The one group's counters; a counter's ID is its index.
constexpr PerfMonitorCounter kCounters[] = {
    {"Vertices submitted", GL_VERTICES_SUBMITTED},
    {"Primitives submitted", GL_PRIMITIVES_SUBMITTED},
    {"Vertex shader invocations", GL_VERTEX_SHADER_INVOCATIONS},
    {"Tessellation control shader patches", GL_TESS_CONTROL_SHADER_PATCHES},
    {"Geometry shader invocations", GL_GEOMETRY_SHADER_INVOCATIONS},
    {"Geometry shader primitives emitted", GL_GEOMETRY_SHADER_PRIMITIVES_EMITTED},
    {"Compute shader invocations", GL_COMPUTE_SHADER_INVOCATIONS},
    {"Clipping input primitives", GL_CLIPPING_INPUT_PRIMITIVES},
    {"Clipping output primitives", GL_CLIPPING_OUTPUT_PRIMITIVES},
    // Counted on the GPU by the draws' fragment functions.
    {"Fragment shader invocations", GL_FRAGMENT_SHADER_INVOCATIONS},
};
constexpr std::uint32_t kCounterCount =
    static_cast<std::uint32_t>(sizeof(kCounters) / sizeof(kCounters[0]));
static_assert(kCounterCount <= 16, "a monitor's session names hold 16 counters");

constexpr GLuint kGroup = 0;
constexpr const char* kGroupName = "Pipeline statistics";

// One record of PERFMON_RESULT_AMD: the group, the counter, the value.
constexpr GLsizei kRecordBytes = 2 * sizeof(GLuint) + sizeof(GLuint64);

constexpr GLuint kSessionQueryIndex = std::numeric_limits<GLuint>::max();

// The query object that counts counter `counter` of monitor `monitor`.
GLuint sessionQueryName(GLuint monitor, std::uint32_t counter) {
    return std::numeric_limits<GLuint>::max() - (monitor * 16u + counter);
}

// The current context, or null while the name is not requested (a call
// through the exported symbol then returns at once) or no context is
// current.
GLContext* perfMonitorContext() {
    if (!extensions::amdPerformanceMonitorRequested()) {
        return nullptr;
    }
    return Runtime::shared().currentContext();
}

bool outsideBeginEnd(GLContext* context, const char* command) {
    if (context->immediateModeActiveCompat()) {
        context->pushError(GL_INVALID_OPERATION, command,
                           "cannot be called inside glBegin/glEnd");
        return false;
    }
    return true;
}

bool anyMonitorActive(GLContext* context) {
    bool active = false;
    context->objects().perfMonitors().forEach(
        [&](GLuint /*id*/, GLPerfMonitorObject& monitor) {
            active = active || monitor.active;
        });
    return active;
}

// The counters of a session begin: each selected counter's query object is
// made (or remade) and begun as BeginQuery begins a query of its target.
void beginSessionQueries(GLContext* context, GLuint monitor, std::uint32_t selected) {
    auto& queries = context->objects().queries();
    for (std::uint32_t c = 0; c < kCounterCount; ++c) {
        if ((selected & (1u << c)) == 0) {
            continue;
        }
        GLQueryObject* query = queries.insertReserved(sessionQueryName(monitor, c));
        if (query == nullptr) {
            continue;
        }
        context->discardOcclusionQuery(*query);
        *query = GLQueryObject{};
        query->target = kCounters[c].target;
        query->boundTarget = kCounters[c].target;
        query->index = kSessionQueryIndex;
        query->active = true;
        context->noteMeshDrawCountsBegan(*query);
        context->noteQueryBegan(query->target);
    }
}

// The counters of a session end, as EndQuery ends a query; their counts are
// read when the result is.
void endSessionQueries(GLContext* context, GLuint monitor, std::uint32_t selected) {
    auto& queries = context->objects().queries();
    for (std::uint32_t c = 0; c < kCounterCount; ++c) {
        if ((selected & (1u << c)) == 0) {
            continue;
        }
        GLQueryObject* query = queries.get(sessionQueryName(monitor, c));
        if (query == nullptr || !query->active) {
            continue;
        }
        query->active = false;
        context->noteQueryEnded(query->target);
        context->noteOcclusionQueryEnded(*query);
        context->noteMeshDrawCountsEnded(*query);
    }
}

// The counters and the results of a monitor are dropped (a new selection, a
// deleted monitor).
void dropSessionQueries(GLContext* context, GLuint monitor, std::uint32_t selected) {
    auto& queries = context->objects().queries();
    for (std::uint32_t c = 0; c < kCounterCount; ++c) {
        if ((selected & (1u << c)) == 0) {
            continue;
        }
        const GLuint name = sessionQueryName(monitor, c);
        GLQueryObject* query = queries.get(name);
        if (query == nullptr) {
            continue;
        }
        if (query->active) {
            query->active = false;
            context->noteQueryEnded(query->target);
        }
        context->discardOcclusionQuery(*query);
        queries.erase(name);
    }
}

// The value of a counter of an ended session: the count its query object
// holds, once the work it counted on the GPU has completed.
GLuint64 sessionCount(GLContext* context, GLuint monitor, std::uint32_t counter) {
    GLQueryObject* query = context->objects().queries().get(sessionQueryName(monitor, counter));
    if (query == nullptr) {
        return 0;
    }
    context->resolveOcclusionQueryIfPending(*query);
    return query->result;
}

std::uint32_t selectedCount(std::uint32_t selected) {
    std::uint32_t count = 0;
    for (std::uint32_t c = 0; c < kCounterCount; ++c) {
        count += (selected >> c) & 1u;
    }
    return count;
}

void writeName(const char* name, GLsizei bufSize, GLsizei* length, GLchar* out) {
    const GLsizei full = static_cast<GLsizei>(std::strlen(name));
    if (out == nullptr || bufSize == 0) {
        // Nothing is written; with no buffer at all, the length the name
        // needs without the terminator.
        if (length != nullptr) {
            *length = (out == nullptr && bufSize == 0) ? full : 0;
        }
        return;
    }
    const GLsizei written = full < bufSize - 1 ? full : bufSize - 1;
    std::memcpy(out, name, static_cast<std::size_t>(written));
    out[written] = '\0';
    if (length != nullptr) {
        *length = written;
    }
}

}  // namespace

void APIENTRY glGetPerfMonitorGroupsAMD(GLint* numGroups, GLsizei groupsSize, GLuint* groups) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glGetPerfMonitorGroupsAMD")) {
        return;
    }
    if (groupsSize < 0) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorGroupsAMD",
                           "groupsSize is negative");
        return;
    }
    if (numGroups != nullptr) {
        *numGroups = 1;
    }
    if (groupsSize > 0 && groups != nullptr) {
        groups[0] = kGroup;
    }
}

void APIENTRY glGetPerfMonitorCountersAMD(GLuint group, GLint* numCounters,
                                          GLint* maxActiveCounters, GLsizei counterSize,
                                          GLuint* counters) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glGetPerfMonitorCountersAMD")) {
        return;
    }
    if (group != kGroup) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorCountersAMD",
                           "group is not a counter group");
        return;
    }
    if (counterSize < 0) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorCountersAMD",
                           "counterSize is negative");
        return;
    }
    if (numCounters != nullptr) {
        *numCounters = static_cast<GLint>(kCounterCount);
    }
    // Every counter of the group can be active at once.
    if (maxActiveCounters != nullptr) {
        *maxActiveCounters = static_cast<GLint>(kCounterCount);
    }
    if (counters != nullptr) {
        for (std::uint32_t c = 0; c < kCounterCount &&
                                  static_cast<GLsizei>(c) < counterSize; ++c) {
            counters[c] = c;
        }
    }
}

void APIENTRY glGetPerfMonitorGroupStringAMD(GLuint group, GLsizei bufSize, GLsizei* length,
                                             GLchar* groupString) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glGetPerfMonitorGroupStringAMD")) {
        return;
    }
    if (group != kGroup) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorGroupStringAMD",
                           "group is not a counter group");
        return;
    }
    if (bufSize < 0) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorGroupStringAMD",
                           "bufSize is negative");
        return;
    }
    writeName(kGroupName, bufSize, length, groupString);
}

void APIENTRY glGetPerfMonitorCounterStringAMD(GLuint group, GLuint counter, GLsizei bufSize,
                                               GLsizei* length, GLchar* counterString) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glGetPerfMonitorCounterStringAMD")) {
        return;
    }
    if (group != kGroup || counter >= kCounterCount) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorCounterStringAMD",
                           group != kGroup ? "group is not a counter group"
                                           : "counter is not a counter of the group");
        return;
    }
    if (bufSize < 0) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorCounterStringAMD",
                           "bufSize is negative");
        return;
    }
    writeName(kCounters[counter].name, bufSize, length, counterString);
}

void APIENTRY glGetPerfMonitorCounterInfoAMD(GLuint group, GLuint counter, GLenum pname,
                                             void* data) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glGetPerfMonitorCounterInfoAMD")) {
        return;
    }
    if (group != kGroup || counter >= kCounterCount) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorCounterInfoAMD",
                           group != kGroup ? "group is not a counter group"
                                           : "counter is not a counter of the group");
        return;
    }
    switch (pname) {
        case GL_COUNTER_TYPE_AMD:
            if (data != nullptr) {
                *static_cast<GLenum*>(data) = GL_UNSIGNED_INT64_AMD;
            }
            return;
        case GL_COUNTER_RANGE_AMD:
            // Two values of the counter's type: the minimum and the maximum.
            if (data != nullptr) {
                const GLuint64 range[2] = {0, std::numeric_limits<GLuint64>::max()};
                std::memcpy(data, range, sizeof(range));
            }
            return;
        default:
            context->pushError(GL_INVALID_ENUM, "glGetPerfMonitorCounterInfoAMD",
                               "pname is not COUNTER_TYPE_AMD or COUNTER_RANGE_AMD");
            return;
    }
}

void APIENTRY glGenPerfMonitorsAMD(GLsizei n, GLuint* monitors) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glGenPerfMonitorsAMD")) {
        return;
    }
    if (n < 0) {
        context->pushError(GL_INVALID_VALUE, "glGenPerfMonitorsAMD", "n is negative");
        return;
    }
    if (monitors == nullptr) {
        return;
    }
    // A new monitor has every counter disabled and no result.
    for (GLsizei i = 0; i < n; ++i) {
        monitors[i] = context->objects().perfMonitors().create();
    }
}

void APIENTRY glDeletePerfMonitorsAMD(GLsizei n, GLuint* monitors) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glDeletePerfMonitorsAMD")) {
        return;
    }
    if (n < 0) {
        context->pushError(GL_INVALID_VALUE, "glDeletePerfMonitorsAMD", "n is negative");
        return;
    }
    if (monitors == nullptr) {
        return;
    }
    auto& table = context->objects().perfMonitors();
    for (GLsizei i = 0; i < n; ++i) {
        GLPerfMonitorObject* monitor = table.get(monitors[i]);
        if (monitor == nullptr) {
            context->pushError(GL_INVALID_VALUE, "glDeletePerfMonitorsAMD",
                               "a name is not a performance monitor");
            continue;
        }
        // A monitor deleted during its session ends it.
        dropSessionQueries(context, monitors[i], monitor->selectedCounters);
        table.erase(monitors[i]);
    }
}

void APIENTRY glSelectPerfMonitorCountersAMD(GLuint monitor, GLboolean enable, GLuint group,
                                             GLint numCounters, GLuint* counterList) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glSelectPerfMonitorCountersAMD")) {
        return;
    }
    GLPerfMonitorObject* object = context->objects().perfMonitors().get(monitor);
    if (object == nullptr) {
        context->pushError(GL_INVALID_VALUE, "glSelectPerfMonitorCountersAMD",
                           "monitor is not a performance monitor");
        return;
    }
    if (group != kGroup) {
        context->pushError(GL_INVALID_VALUE, "glSelectPerfMonitorCountersAMD",
                           "group is not a counter group");
        return;
    }
    if (numCounters < 0) {
        context->pushError(GL_INVALID_VALUE, "glSelectPerfMonitorCountersAMD",
                           "numCounters is negative");
        return;
    }
    std::uint32_t listed = 0;
    if (counterList != nullptr) {
        for (GLint i = 0; i < numCounters; ++i) {
            if (counterList[i] >= kCounterCount) {
                context->pushError(GL_INVALID_VALUE, "glSelectPerfMonitorCountersAMD",
                                   "a counter is not a counter of the group");
                return;
            }
            listed |= 1u << counterList[i];
        }
    }
    // Any outstanding result is invalidated, and the result queries read 0
    // until a session ends again; a session in progress goes on with the
    // new selection's counters.
    dropSessionQueries(context, monitor, object->selectedCounters);
    object->selectedCounters = enable != GL_FALSE ? (object->selectedCounters | listed)
                                                  : (object->selectedCounters & ~listed);
    object->ended = false;
    if (object->active) {
        beginSessionQueries(context, monitor, object->selectedCounters);
    }
}

void APIENTRY glBeginPerfMonitorAMD(GLuint monitor) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glBeginPerfMonitorAMD")) {
        return;
    }
    GLPerfMonitorObject* object = context->objects().perfMonitors().get(monitor);
    if (object == nullptr) {
        context->pushError(GL_INVALID_VALUE, "glBeginPerfMonitorAMD",
                           "monitor is not a performance monitor");
        return;
    }
    if (anyMonitorActive(context)) {
        context->pushError(GL_INVALID_OPERATION, "glBeginPerfMonitorAMD",
                           "a performance monitor is already active");
        return;
    }
    beginSessionQueries(context, monitor, object->selectedCounters);
    object->active = true;
    object->ended = false;
}

void APIENTRY glEndPerfMonitorAMD(GLuint monitor) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glEndPerfMonitorAMD")) {
        return;
    }
    GLPerfMonitorObject* object = context->objects().perfMonitors().get(monitor);
    if (object == nullptr) {
        context->pushError(GL_INVALID_VALUE, "glEndPerfMonitorAMD",
                           "monitor is not a performance monitor");
        return;
    }
    if (!object->active) {
        context->pushError(GL_INVALID_OPERATION, "glEndPerfMonitorAMD",
                           "the performance monitor is not started");
        return;
    }
    endSessionQueries(context, monitor, object->selectedCounters);
    object->active = false;
    object->ended = true;
}

void APIENTRY glGetPerfMonitorCounterDataAMD(GLuint monitor, GLenum pname, GLsizei dataSize,
                                             GLuint* data, GLint* bytesWritten) {
    GLContext* context = perfMonitorContext();
    if (context == nullptr || !outsideBeginEnd(context, "glGetPerfMonitorCounterDataAMD")) {
        return;
    }
    GLPerfMonitorObject* object = context->objects().perfMonitors().get(monitor);
    if (object == nullptr) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorCounterDataAMD",
                           "monitor is not a performance monitor");
        return;
    }
    if (data == nullptr) {
        context->pushError(GL_INVALID_OPERATION, "glGetPerfMonitorCounterDataAMD",
                           "data is NULL");
        return;
    }
    if (pname != GL_PERFMON_RESULT_AVAILABLE_AMD && pname != GL_PERFMON_RESULT_SIZE_AMD &&
        pname != GL_PERFMON_RESULT_AMD) {
        context->pushError(GL_INVALID_ENUM, "glGetPerfMonitorCounterDataAMD",
                           "pname is not a result name");
        return;
    }
    if (dataSize < 0) {
        context->pushError(GL_INVALID_VALUE, "glGetPerfMonitorCounterDataAMD",
                           "dataSize is negative");
        return;
    }
    auto setWritten = [&](GLsizei bytes) {
        if (bytesWritten != nullptr) {
            *bytesWritten = static_cast<GLint>(bytes);
        }
    };
    if (dataSize < static_cast<GLsizei>(sizeof(GLuint))) {
        setWritten(0);
        return;
    }
    // A result is available once a session ended after the last selection.
    if (!object->ended || object->active) {
        data[0] = 0;
        setWritten(sizeof(GLuint));
        return;
    }
    const std::uint32_t selected = object->selectedCounters;
    switch (pname) {
        case GL_PERFMON_RESULT_AVAILABLE_AMD:
            data[0] = 1;
            setWritten(sizeof(GLuint));
            return;
        case GL_PERFMON_RESULT_SIZE_AMD:
            data[0] = static_cast<GLuint>(selectedCount(selected)) *
                      static_cast<GLuint>(kRecordBytes);
            setWritten(sizeof(GLuint));
            return;
        default: {
            GLsizei written = 0;
            for (std::uint32_t c = 0; c < kCounterCount; ++c) {
                if ((selected & (1u << c)) == 0) {
                    continue;
                }
                if (dataSize - written < kRecordBytes) {
                    break;
                }
                const GLuint64 value = sessionCount(context, monitor, c);
                GLuint* record = data + written / static_cast<GLsizei>(sizeof(GLuint));
                record[0] = kGroup;
                record[1] = c;
                std::memcpy(record + 2, &value, sizeof(value));
                written += kRecordBytes;
            }
            setWritten(written);
            return;
        }
    }
}

void installPerformanceMonitorDispatch(GLDispatchTable& dispatch, CoverageStore& coverage) {
    // appglGetProcAddress resolves each command only while the name is
    // requested at launch; see ExtensionAdvertising.h.
    dispatch.glGetPerfMonitorGroupsAMD = &glGetPerfMonitorGroupsAMD;
    dispatch.glGetPerfMonitorCountersAMD = &glGetPerfMonitorCountersAMD;
    dispatch.glGetPerfMonitorGroupStringAMD = &glGetPerfMonitorGroupStringAMD;
    dispatch.glGetPerfMonitorCounterStringAMD = &glGetPerfMonitorCounterStringAMD;
    dispatch.glGetPerfMonitorCounterInfoAMD = &glGetPerfMonitorCounterInfoAMD;
    dispatch.glGenPerfMonitorsAMD = &glGenPerfMonitorsAMD;
    dispatch.glDeletePerfMonitorsAMD = &glDeletePerfMonitorsAMD;
    dispatch.glSelectPerfMonitorCountersAMD = &glSelectPerfMonitorCountersAMD;
    dispatch.glBeginPerfMonitorAMD = &glBeginPerfMonitorAMD;
    dispatch.glEndPerfMonitorAMD = &glEndPerfMonitorAMD;
    dispatch.glGetPerfMonitorCounterDataAMD = &glGetPerfMonitorCounterDataAMD;
    for (auto id : {FunctionId::glGetPerfMonitorGroupsAMD,
                    FunctionId::glGetPerfMonitorCountersAMD,
                    FunctionId::glGetPerfMonitorGroupStringAMD,
                    FunctionId::glGetPerfMonitorCounterStringAMD,
                    FunctionId::glGetPerfMonitorCounterInfoAMD,
                    FunctionId::glGenPerfMonitorsAMD,
                    FunctionId::glDeletePerfMonitorsAMD,
                    FunctionId::glSelectPerfMonitorCountersAMD,
                    FunctionId::glBeginPerfMonitorAMD,
                    FunctionId::glEndPerfMonitorAMD,
                    FunctionId::glGetPerfMonitorCounterDataAMD}) {
        coverage.markImplemented(id, "GL_AMD_performance_monitor command.");
    }
}

}  // namespace appgl
