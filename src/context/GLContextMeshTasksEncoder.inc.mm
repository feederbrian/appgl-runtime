// This file is textually included by GLContextDraw.inc.mm. Do not compile it directly.
// It holds the GL_EXT_mesh_shader draw encoder: one draw of a program linked
// from a mesh shader, an optional task shader and an optional fragment shader
// (GLProgramObject::MeshPipelineExecutable) for one record of a mesh-tasks
// draw command (GLContext::MeshTasksDrawCall).

bool GLContext::encodeMeshTasksDraw(GLProgramObject& program,
                                    const MeshTasksDrawCall& call) {
    // Encoding the object, mesh and fragment functions into a render pass is
    // not part of this file yet: every call is refused, named on stderr, and
    // draws nothing.
    (void)program;
    reportMeshTasksDrawRefusal(
        "mesh-draw-route-not-built", call.command,
        impl_->state != nullptr ? impl_->state->currentProgram() : 0u,
        "the mesh pipeline draw route is not built yet");
    return false;
}
