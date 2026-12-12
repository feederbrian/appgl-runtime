#ifndef APPGL_SHADER_VERTEX_STAGE_COST_H
#define APPGL_SHADER_VERTEX_STAGE_COST_H

// How much work one invocation of a vertex stage can do, read from its
// SPIR-V when the program links, before any draw.
//
// Each block of the entry point, and of every function it calls, counts its
// instructions once for each iteration of each loop around it. Every block
// counts as executed, so a branch also counts the arm it does not take. A
// loop counts its iterations when its exit test compares a variable that a
// constant step changes with a bound known before the loop starts: a
// constant, or a component of a value the stage selects from constant data
// (a start and a bound selected together are taken together). Any other loop
// counts once.

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace appgl {

struct VertexStageCost {
    // The module parsed and its entry point was found.
    bool parsed = false;
    // The estimate, in SPIR-V instructions; it saturates at
    // kVertexStageCostSaturated.
    std::uint64_t instructions = 0;
    // The loops met on the way from the entry point, and how many of them
    // had their iterations counted.
    std::uint32_t loops = 0;
    std::uint32_t countedLoops = 0;
    // The largest iteration count of one counted loop.
    std::uint64_t mostIterations = 0;
};

inline constexpr std::uint64_t kVertexStageCostSaturated = 1ull << 62;

// A vertex stage whose estimate reaches this many instructions is run on the
// CPU instead of the GPU. A GPU runs one vertex invocation without
// interruption, and when one runs long enough the GPU's own watchdog ends it
// and discards the draw's work (and other work submitted at that moment).
// Loops of this kind run at roughly 10 ns an instruction a vertex on the
// slowest GPU the library supports, so this is roughly 10 ms for one vertex:
// about half the time of the shortest vertex stage whose draws were seen
// discarded that way. APPGL_VERTEX_STAGE_CPU_THRESHOLD replaces the value
// (0 turns the route off).
inline constexpr std::uint64_t kVertexStageCpuThreshold = 1ull << 20;

VertexStageCost estimateVertexStageCost(
    const std::uint32_t* words, std::size_t wordCount,
    const std::string* entryPointName = nullptr,
    const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants = nullptr);

// The threshold in force: kVertexStageCpuThreshold, or the value of
// APPGL_VERTEX_STAGE_CPU_THRESHOLD when it is set to a number.
std::uint64_t vertexStageCpuThreshold();

}  // namespace appgl

#endif  // APPGL_SHADER_VERTEX_STAGE_COST_H
