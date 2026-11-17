#pragma once

// One Metal shading language version for every shader the runtime compiles.
//
// Metal picks the default language version from the SDK the host application
// was linked against. A library that leaves the version unset therefore
// compiles the same shader text under different language rules in two
// applications, while the text the shader translator emits is verified under
// one version only. The runtime names the version at every compile from
// source: the translated shaders and its own helper shaders alike.

#import <Metal/Metal.h>

#include <cstdlib>
#include <cstring>

namespace appgl {

// The pinned version is 4.0. APPGL_METAL_LANGUAGE_VERSION=4.1 selects 4.1 for
// a measurement run; any other value keeps the pinned version. Read once.
inline MTLLanguageVersion metalShaderLanguageVersion() {
    static const MTLLanguageVersion version = [] {
        const char* request = std::getenv("APPGL_METAL_LANGUAGE_VERSION");
        if (request != nullptr && std::strcmp(request, "4.1") == 0) {
            return MTLLanguageVersion4_1;
        }
        return MTLLanguageVersion4_0;
    }();
    return version;
}

// Compile options that carry the language version and nothing else, for the
// call sites that would otherwise pass nil. The object lives for the whole
// process and is never modified after its creation: callers do not release
// it, and a caller that hands it to an owning wrapper retains it first.
inline MTLCompileOptions* metalCompileOptions() {
    static MTLCompileOptions* const options = [] {
        MTLCompileOptions* created = [MTLCompileOptions new];
        created.languageVersion = metalShaderLanguageVersion();
        return created;
    }();
    return options;
}

} // namespace appgl
