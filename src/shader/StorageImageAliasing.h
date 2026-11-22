#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace appgl {

// GLSL 4.60 section 4.10: image variables that are not qualified restrict
// may refer to the same image memory, and a store through one of them is
// seen by a later load through another in the same invocation. Two image
// uniforms of one stage that the draw's image units point at the same
// texture level are two texture arguments of the Metal function bound to
// one texture, and Metal orders a load after a store, by the store's
// texture fence, only through the argument that made the store.
//
// The text below has the arguments of each group of such image variables
// merged into one: the first slot of a group keeps its argument, declared
// read_write; every use of the others names it instead, a function that
// took several of them takes it once, and each store through it is followed
// by its fence. A text the rewrite cannot read with certainty is left as it
// is: `msl` is empty and `declined` names the reason.
struct StorageImageAliasRewrite {
    std::string msl;
    const char* declined = nullptr;
    std::uint32_t mergedArguments = 0;
};

// slotGroups: each group holds the [[texture(N)]] slots of the image
// arguments of the text's entry function that hold one texture level; the
// first slot is the one that stays. A group of fewer than two slots is
// ignored.
StorageImageAliasRewrite mslWithAliasedStorageImagesMerged(
    const std::string& msl,
    const std::vector<std::vector<std::uint32_t>>& slotGroups);

}  // namespace appgl
