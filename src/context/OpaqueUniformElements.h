#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "../objects/GLObjectStore.h"

namespace appgl {

// The translator hoists an opaque struct member reached through arrays as ONE
// flattened array variable whose name carries every dimension size in place of
// the subscripts ("s[4].tex", "s[2].tex[4]"). GL names each element separately
// ("s[1].tex", "s[1].tex[2]"), so a binding with such a name maps to one GL
// uniform per element. Expands the name into those element names, row-major
// (last subscript fastest). Returns false for any other name: a plain array
// ("s"), a scalar member path ("s.tex") or a per-element name whose subscripts
// do not multiply to the array size.
inline bool expandHoistedOpaqueElementNames(const std::string& name,
                                            std::uint32_t arraySize,
                                            std::vector<std::string>& out)
{
    struct Piece {
        std::string text;
        int dim;   // < 0: literal text
    };
    std::vector<Piece> pieces;
    std::vector<int> dims;
    std::string literal;
    bool sawDot = false;
    for (std::size_t i = 0; i < name.size();) {
        if (name[i] != '[') {
            sawDot = sawDot || name[i] == '.';
            literal.push_back(name[i]);
            ++i;
            continue;
        }
        const std::size_t close = name.find(']', i);
        if (close == std::string::npos) return false;
        const std::string digits = name.substr(i + 1, close - i - 1);
        if (digits.empty() ||
            digits.find_first_not_of("0123456789") != std::string::npos) {
            return false;
        }
        const int dim = std::atoi(digits.c_str());
        if (dim <= 0) return false;
        pieces.push_back({literal, -1});
        literal.clear();
        pieces.push_back({std::string(), dim});
        dims.push_back(dim);
        i = close + 1;
    }
    if (!literal.empty()) pieces.push_back({literal, -1});
    if (dims.empty() || !sawDot) return false;
    unsigned long long product = 1;
    for (int dim : dims) product *= static_cast<unsigned long long>(dim);
    if (product != arraySize) return false;
    out.clear();
    out.reserve(arraySize);
    std::vector<int> subscript(dims.size(), 0);
    for (std::uint32_t flat = 0; flat < arraySize; ++flat) {
        unsigned long long rest = flat;
        for (std::size_t k = dims.size(); k-- > 0;) {
            subscript[k] = static_cast<int>(rest % static_cast<unsigned long long>(dims[k]));
            rest /= static_cast<unsigned long long>(dims[k]);
        }
        std::string elementName;
        std::size_t k = 0;
        for (const Piece& piece : pieces) {
            if (piece.dim < 0) {
                elementName += piece.text;
            } else {
                elementName += "[" + std::to_string(subscript[k++]) + "]";
            }
        }
        out.push_back(std::move(elementName));
    }
    return true;
}

struct OpaqueUniformElement {
    GLint location = -1;   // base location of the uniform that owns the element
    GLint index = 0;       // element within that uniform's value storage
    GLenum type = 0;
};

// Resolves one GL element name to the uniform slot holding its value: an exact
// uniform name, or trailing subscripts on an array uniform stored by its base
// name ("s[1].tex[2]" -> uniform "s[1].tex", element 2).
inline bool resolveOpaqueUniformElement(const std::vector<GLProgramUniformInfo>& uniforms,
                                        const std::string& elementName,
                                        OpaqueUniformElement& out)
{
    for (const auto& uniform : uniforms) {
        if (uniform.name == elementName && uniform.location >= 0) {
            out.location = uniform.location;
            out.index = 0;
            out.type = uniform.type;
            return true;
        }
    }
    std::vector<GLint> subscripts;
    std::size_t end = elementName.size();
    while (end > 0 && elementName[end - 1] == ']') {
        const std::size_t open = elementName.rfind('[', end - 1);
        if (open == std::string::npos) return false;
        subscripts.insert(subscripts.begin(),
                          std::atoi(elementName.substr(open + 1, end - 1 - open - 1).c_str()));
        end = open;
    }
    if (subscripts.empty() || end == 0) return false;
    const std::string baseName = elementName.substr(0, end);
    for (const auto& uniform : uniforms) {
        if (uniform.name != baseName || uniform.location < 0) continue;
        GLint flat = 0;
        if (uniform.arrayDimensions.empty()) {
            if (subscripts.size() != 1 || subscripts[0] < 0 ||
                subscripts[0] >= std::max<GLint>(uniform.arraySize, 1)) {
                return false;
            }
            flat = subscripts[0];
        } else {
            if (subscripts.size() != uniform.arrayDimensions.size()) return false;
            for (std::size_t i = 0; i < subscripts.size(); ++i) {
                const GLint dim = uniform.arrayDimensions[i];
                if (dim <= 0 || subscripts[i] < 0 || subscripts[i] >= dim) return false;
                flat = flat * dim + subscripts[i];
            }
        }
        out.location = uniform.location;
        out.index = flat;
        out.type = uniform.type;
        return true;
    }
    return false;
}

} // namespace appgl
