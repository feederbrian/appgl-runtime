#include "SampleCountEmulationMsl.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace appgl::sample_emulation {
namespace {

constexpr std::size_t kNone = std::string::npos;

// The names the rewrites give what they add. A text that already holds
// one is not rewritten again.
constexpr const char kLayer[] = "_ap_emu_layer";
constexpr const char kLayerOutput[] = "_ap_emu_layer_out";
constexpr const char kInstance[] = "_ap_emu_instance";
constexpr const char kBaseInstance[] = "_ap_emu_base_instance";
constexpr const char kTargetIndexInput[] = "_ap_emu_target_index";
constexpr const char kSliceInput[] = "_ap_emu_slice";
constexpr const char kSampleInput[] = "_ap_emu_sample";
constexpr const char kMaskInput[] = "_ap_emu_mask_in";
constexpr const char kCentre[] = "_ap_emu_centre";
constexpr const char kPointSizeOutput[] = "[[user(_ap_emu_point_size)]]";
constexpr const char kOffsets[] = "_appgl_SampleEmulationOffsets";
constexpr const char kScale[] = "_appgl_SampleEmulationScale";
constexpr const char kPositions[] = "_appgl_SampleEmulationPositions";
constexpr const char kPosition[] = "_appgl_SampleEmulationPosition";
constexpr const char kSampleOffset[] = "_appgl_SampleEmulationSampleOffset";
constexpr const char kMaskMarker[] = "// GL sample mask of an emulated slice";

bool identifierChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

std::string trimmed(const std::string& text) {
    const std::size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == kNone) {
        return std::string();
    }
    const std::size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

// A literal for a float that is a multiple of 1/256: exact in decimal.
std::string floatLiteral(float value) {
    char text[48];
    std::snprintf(text, sizeof(text), "%.9g", static_cast<double>(value));
    std::string literal(text);
    if (literal.find_first_of(".eEn") == kNone) {
        literal += ".0";
    }
    return literal;
}

std::string unsignedLiteral(std::uint32_t value) {
    return std::to_string(value) + "u";
}

struct Parameter {
    std::string text;       // as written, between the commas
    std::string name;       // the identifier before its attribute
    std::string attribute;  // "[[...]]", empty when it has none
};

// main0 of a text of `stage` ("vertex" or "fragment"): its return type,
// parentheses, parameters and body.
struct Entry {
    std::string returnType;
    std::size_t openParen = kNone;
    std::size_t closeParen = kNone;
    std::size_t bodyOpen = kNone;
    std::size_t bodyClose = kNone;
    std::vector<Parameter> parameters;
};

std::size_t matchingBrace(const std::string& text, std::size_t open) {
    if (open == kNone || open >= text.size() || text[open] != '{') {
        return kNone;
    }
    int depth = 0;
    for (std::size_t at = open; at < text.size(); ++at) {
        if (text[at] == '{') {
            ++depth;
        } else if (text[at] == '}' && --depth == 0) {
            return at;
        }
    }
    return kNone;
}

Parameter parameterOf(const std::string& text) {
    Parameter parameter;
    parameter.text = text;
    std::size_t nameEnd = text.size();
    const std::size_t attribute = text.find("[[");
    if (attribute != kNone) {
        const std::size_t attributeEnd = text.find("]]", attribute);
        if (attributeEnd != kNone) {
            parameter.attribute = text.substr(attribute, attributeEnd + 2 - attribute);
        }
        nameEnd = attribute;
    }
    while (nameEnd > 0 && !identifierChar(text[nameEnd - 1])) {
        --nameEnd;
    }
    std::size_t nameBegin = nameEnd;
    while (nameBegin > 0 && identifierChar(text[nameBegin - 1])) {
        --nameBegin;
    }
    parameter.name = text.substr(nameBegin, nameEnd - nameBegin);
    return parameter;
}

bool findEntry(const std::string& text, const char* stage, Entry* entry) {
    const std::string keyword = std::string(stage) + " ";
    std::size_t name = kNone;
    for (std::size_t at = text.find(" main0("); at != kNone;
         at = text.find(" main0(", at + 1)) {
        const std::size_t newline = text.rfind('\n', at);
        const std::size_t lineBegin = newline == kNone ? 0 : newline + 1;
        const std::size_t word = text.find(keyword, lineBegin);
        if (word != kNone && word < at &&
            (word == lineBegin || !identifierChar(text[word - 1]))) {
            if (name != kNone) {
                return false;  // two entry functions: not a form known here
            }
            name = at + 1;
        }
    }
    if (name == kNone) {
        return false;
    }
    std::size_t typeEnd = name - 1;
    while (typeEnd > 0 && text[typeEnd - 1] == ' ') {
        --typeEnd;
    }
    std::size_t typeBegin = typeEnd;
    while (typeBegin > 0 && identifierChar(text[typeBegin - 1])) {
        --typeBegin;
    }
    entry->returnType = text.substr(typeBegin, typeEnd - typeBegin);
    entry->openParen = name + 5;
    int depth = 0;
    std::size_t start = entry->openParen + 1;
    entry->parameters.clear();
    for (std::size_t at = entry->openParen; at < text.size(); ++at) {
        const char c = text[at];
        if (c == '(' || c == '[' || c == '<') {
            ++depth;
        } else if (c == ')' || c == ']' || c == '>') {
            --depth;
            if (depth == 0 && c == ')') {
                entry->closeParen = at;
                break;
            }
        } else if (c == ',' && depth == 1) {
            entry->parameters.push_back(parameterOf(text.substr(start, at - start)));
            start = at + 1;
        }
    }
    if (entry->closeParen == kNone) {
        return false;
    }
    const std::string last = text.substr(start, entry->closeParen - start);
    if (!trimmed(last).empty()) {
        entry->parameters.push_back(parameterOf(last));
    }
    entry->bodyOpen = text.find_first_not_of(" \t\r\n", entry->closeParen + 1);
    if (entry->bodyOpen == kNone || text[entry->bodyOpen] != '{') {
        return false;
    }
    entry->bodyClose = matchingBrace(text, entry->bodyOpen);
    return entry->bodyClose != kNone;
}

const Parameter* parameterWith(const Entry& entry, const char* attribute) {
    for (const Parameter& parameter : entry.parameters) {
        if (parameter.attribute == attribute) {
            return &parameter;
        }
    }
    return nullptr;
}

bool hasParameterAttributePrefix(const Entry& entry, const char* prefix) {
    for (const Parameter& parameter : entry.parameters) {
        if (parameter.attribute.compare(0, std::strlen(prefix), prefix) == 0) {
            return true;
        }
    }
    return false;
}

// The members of `struct <type>`: the positions of its braces.
bool findStruct(const std::string& text, const std::string& type,
                std::size_t* open, std::size_t* close) {
    const std::string head = "struct " + type;
    for (std::size_t at = text.find(head); at != kNone;
         at = text.find(head, at + 1)) {
        const std::size_t after = at + head.size();
        if (after < text.size() && identifierChar(text[after])) {
            continue;
        }
        const std::size_t brace = text.find_first_not_of(" \t\r\n", after);
        if (brace == kNone || text[brace] != '{') {
            continue;
        }
        *open = brace;
        *close = matchingBrace(text, brace);
        return *close != kNone;
    }
    return false;
}

// The member of the structure between `open` and `close` whose attribute
// starts with `prefix` ("[[position" matches [[position]] and
// [[position, invariant]]); empty when none has it.
std::string memberWith(const std::string& text, std::size_t open,
                       std::size_t close, const char* prefix) {
    const std::size_t length = std::strlen(prefix);
    for (std::size_t at = text.find(prefix, open); at != kNone && at < close;
         at = text.find(prefix, at + length)) {
        const char next = at + length < text.size() ? text[at + length] : '\0';
        if (prefix[length - 1] != ']' && next != ']' && next != ',') {
            continue;  // a longer attribute name
        }
        std::size_t end = at;
        while (end > open && text[end - 1] == ' ') {
            --end;
        }
        std::size_t begin = end;
        while (begin > open && identifierChar(text[begin - 1])) {
            --begin;
        }
        if (begin < end) {
            return text.substr(begin, end - begin);
        }
    }
    return std::string();
}

// After the line `using namespace metal;`: where program-scope
// declarations go.
std::size_t declarationPoint(const std::string& text, std::size_t before) {
    static constexpr const char* kNamespace = "using namespace metal;";
    const std::size_t at = text.find(kNamespace);
    if (at == kNone || at > before) {
        return kNone;
    }
    const std::size_t lineEnd = text.find('\n', at);
    return lineEnd == kNone ? text.size() : lineEnd + 1;
}

// `text` with every `return out;` of main0's body (between `bodyOpen` and
// `bodyClose`) made a block that runs `statements` first. False when there
// is none.
bool wrapReturns(std::string& text, std::size_t bodyOpen, std::size_t bodyClose,
                 const std::string& statements) {
    static constexpr const char kReturn[] = "return out;";
    static constexpr std::size_t kLength = sizeof(kReturn) - 1;
    std::string out;
    out.reserve(text.size() + 256);
    std::size_t copied = 0;
    std::size_t returns = 0;
    for (std::size_t at = text.find(kReturn, bodyOpen);
         at != kNone && at < bodyClose; at = text.find(kReturn, at + kLength)) {
        if (at > 0 && identifierChar(text[at - 1])) {
            continue;
        }
        out.append(text, copied, at - copied);
        out += "{ ";
        out += statements;
        out += " return out; }";
        copied = at + kLength;
        ++returns;
    }
    if (returns == 0) {
        return false;
    }
    out.append(text, copied, kNone);
    text = std::move(out);
    return true;
}

// The argument list of every call `callee(...)` at or after `from`: the
// position of the opening parenthesis and of the matching closing one.
struct Call {
    std::size_t open = kNone;
    std::size_t close = kNone;
};

std::vector<Call> callsOf(const std::string& text, const char* callee,
                          bool method, std::size_t from) {
    std::vector<Call> calls;
    const std::size_t length = std::strlen(callee);
    for (std::size_t at = text.find(callee, from); at != kNone;
         at = text.find(callee, at + length)) {
        const char before = at > 0 ? text[at - 1] : ' ';
        if (method ? before != '.' : (identifierChar(before) || before == '.')) {
            continue;
        }
        const std::size_t open = at + length;
        if (open >= text.size() || text[open] != '(') {
            continue;
        }
        int depth = 0;
        std::size_t close = kNone;
        for (std::size_t p = open; p < text.size(); ++p) {
            if (text[p] == '(') {
                ++depth;
            } else if (text[p] == ')' && --depth == 0) {
                close = p;
                break;
            }
        }
        if (close == kNone) {
            break;
        }
        calls.push_back({open, close});
    }
    return calls;
}

// `text` with the parameter `parameter` of main0 renamed to `name`: the name
// replaced inside the parameter's own text, which is unique in the list.
bool renameParameter(std::string& text, const Entry& entry,
                     const Parameter& parameter, const std::string& name) {
    const std::size_t at = text.find(parameter.text, entry.openParen);
    if (at == kNone || at > entry.closeParen) {
        return false;
    }
    const std::size_t attribute = parameter.text.find("[[");
    const std::size_t nameAt = parameter.text.rfind(
        parameter.name, attribute == kNone ? kNone : attribute);
    if (nameAt == kNone) {
        return false;
    }
    std::string renamed = parameter.text;
    renamed.replace(nameAt, parameter.name.size(), name);
    text.replace(at, parameter.text.size(), renamed);
    return true;
}

// A member of a structure: where its declaration lies, its type, name and
// attribute, and whether it is an array.
struct Member {
    std::size_t begin = kNone;  // the declaration's first character
    std::size_t end = kNone;    // the ';' that ends it
    std::string type;
    std::string name;
    std::string attribute;
    bool array = false;
};

std::vector<Member> membersOf(const std::string& text, std::size_t open,
                              std::size_t close) {
    std::vector<Member> members;
    std::size_t start = open + 1;
    for (std::size_t at = start; at < close; ++at) {
        if (text[at] != ';') {
            continue;
        }
        const std::string declaration = text.substr(start, at - start);
        const std::size_t first = declaration.find_first_not_of(" \t\r\n");
        if (first != kNone) {
            Member member;
            member.begin = start + first;
            member.end = at;
            const std::size_t attributeAt = declaration.find("[[");
            if (attributeAt != kNone) {
                const std::size_t attributeEnd = declaration.find("]]", attributeAt);
                member.attribute = declaration.substr(
                    attributeAt, attributeEnd == kNone ? kNone : attributeEnd + 2 - attributeAt);
            }
            std::string head = trimmed(declaration.substr(0, attributeAt));
            const std::size_t bracket = head.find('[');
            if (bracket != kNone) {
                member.array = true;
                head = trimmed(head.substr(0, bracket));
            }
            std::size_t nameBegin = head.size();
            while (nameBegin > 0 && identifierChar(head[nameBegin - 1])) {
                --nameBegin;
            }
            member.name = head.substr(nameBegin);
            member.type = trimmed(head.substr(0, nameBegin));
            members.push_back(member);
        }
        start = at + 1;
    }
    return members;
}

// An input the fragment function evaluates at the pixel's centre: a user
// input of a floating-point scalar or vector type without the flat,
// centroid or sample qualifier.
bool centreInput(const Member& member) {
    static constexpr const char* kTypes[] = {"float",  "float2", "float3", "float4",
                                             "half",   "half2",  "half3",  "half4"};
    bool floating = false;
    for (const char* type : kTypes) {
        floating = floating || member.type == type;
    }
    return floating && !member.array && member.attribute.compare(0, 7, "[[user(") == 0 &&
           member.attribute.find("flat") == kNone &&
           member.attribute.find("centroid") == kNone &&
           member.attribute.find("sample") == kNone;
}

bool namesInUse(const std::string& text) {
    return text.find("_ap_emu_") != kNone ||
           text.find("_appgl_SampleEmulation") != kNone;
}

// K slices of H samples hold N GL samples, the last slice at least one of
// them: N is above (K - 1) * H and at most K * H.
bool formIsKnown(const DrawForm& form) {
    return form.pattern != nullptr && form.layers >= 2 && form.hostSamples >= 2 &&
           form.samples > (form.layers - 1) * form.hostSamples &&
           form.samples <= form.layers * form.hostSamples &&
           form.pattern->samples == form.samples &&
           form.pattern->hostSamples == form.hostSamples &&
           form.pattern->layers == form.layers && form.samples <= 32 &&
           form.hostSamples <= 8;
}

// The GL samples the last slice holds: H unless N leaves it partly unused.
std::uint32_t formLastSliceSamples(const DrawForm& form) {
    return form.samples - (form.layers - 1) * form.hostSamples;
}

bool lastSliceShort(const DrawForm& form) {
    return formLastSliceSamples(form) < form.hostSamples;
}

// The samples of the invocation's slice that hold GL samples, as an
// expression of the slice (kLayer): every sample but in the last slice of a
// count that leaves it partly unused.
std::string sliceSampleMaskExpression(const DrawForm& form) {
    const std::uint32_t hostMask = (1u << form.hostSamples) - 1u;
    const std::uint32_t lastMask = (1u << formLastSliceSamples(form)) - 1u;
    return "(" + std::string(kLayer) + " == " + unsignedLiteral(form.layers - 1) + " ? " +
           unsignedLiteral(lastMask) + " : " + unsignedLiteral(hostMask) + ")";
}

// The slices' offsets, in pixels, x to the right and y down.
std::string offsetsDeclaration(const DrawForm& form) {
    std::string text = "constant float2 " + std::string(kOffsets) + "[" +
                       std::to_string(form.layers) + "] = {";
    for (std::uint32_t k = 0; k < form.layers; ++k) {
        if (k != 0) {
            text += ", ";
        }
        text += "float2(" +
                floatLiteral(static_cast<float>(form.pattern->offset[2 * k]) / 256.0f) +
                ", " +
                floatLiteral(static_cast<float>(form.pattern->offset[2 * k + 1]) / 256.0f) +
                ")";
    }
    text += "};\n";
    return text;
}

std::string formComment(const DrawForm& form) {
    return "// GL sample-count emulation: " + std::to_string(form.samples) +
           " samples in " + std::to_string(form.layers) + " slices of " +
           std::to_string(form.hostSamples) +
           (form.layered ? ", drawn in one layered pass\n"
                         : ", drawn one slice a pass\n");
}

}  // namespace

std::string layeredVertexMsl(const std::string& vertexMsl, const DrawForm& form,
                             std::uint32_t scaleSlot, const char** declined) {
    auto decline = [&](const char* why) {
        if (declined != nullptr) {
            *declined = why;
        }
        return std::string();
    };
    if (declined != nullptr) {
        *declined = nullptr;
    }
    if (!formIsKnown(form) || !form.layered) {
        return decline("form");
    }
    if (namesInUse(vertexMsl)) {
        return decline("names-in-use");
    }
    Entry entry;
    if (!findEntry(vertexMsl, "vertex", &entry) || entry.returnType.empty() ||
        entry.returnType == "void") {
        return decline("entry-function");
    }
    if (vertexMsl.find("[[ patch(") != kNone || vertexMsl.find("[[patch(") != kNone ||
        hasParameterAttributePrefix(entry, "[[amplification")) {
        return decline("entry-function");
    }
    std::size_t structOpen = kNone;
    std::size_t structClose = kNone;
    if (!findStruct(vertexMsl, entry.returnType, &structOpen, &structClose)) {
        return decline("output-structure");
    }
    const std::string position =
        memberWith(vertexMsl, structOpen, structClose, "[[position");
    if (position.empty()) {
        return decline("position-output");
    }
    if (!memberWith(vertexMsl, structOpen, structClose,
                    "[[viewport_array_index]]").empty()) {
        return decline("viewport-index");
    }
    const std::string layerMember = memberWith(
        vertexMsl, structOpen, structClose, "[[render_target_array_index]]");
    const Parameter* instance = parameterWith(entry, "[[instance_id]]");
    const Parameter* baseInstance = parameterWith(entry, "[[base_instance]]");
    const std::string instanceName = instance != nullptr ? instance->name : kInstance;
    const std::string baseName =
        baseInstance != nullptr ? baseInstance->name : kBaseInstance;
    if (instanceName.empty() || baseName.empty()) {
        return decline("instance-input");
    }
    const std::string k = unsignedLiteral(form.layers);

    // Edits from the end of the text backwards, so that each position found
    // above stays valid for the edits before it.
    std::string text = vertexMsl;
    const std::string layerTarget = layerMember.empty() ? kLayerOutput : layerMember;
    const std::string shift =
        "out." + position + ".xy += float2(-" + kOffsets + "[" + kLayer + "].x * " +
        kScale + ".x, " + kOffsets + "[" + kLayer + "].y * " + kScale + ".y) * out." +
        position + ".w; out." + layerTarget + " = " +
        (layerMember.empty() || !form.selectsLayer
             ? std::string(kLayer)
             : "out." + layerMember + " * " + k + " + " + kLayer) +
        ";";
    if (!wrapReturns(text, entry.bodyOpen, entry.bodyClose, shift)) {
        return decline("returns");
    }
    std::string prologue = "\n    const uint " + std::string(kLayer) + " = (" +
                           instanceName + " - " + baseName + ") % " + k + ";";
    if (instance != nullptr) {
        prologue += "\n    " + instanceName + " = (" + instanceName + " - " + baseName +
                    ") / " + k + " + " + baseName + ";";
    }
    text.insert(entry.bodyOpen + 1, prologue);
    std::string added;
    if (instance == nullptr) {
        added += ", uint " + std::string(kInstance) + " [[instance_id]]";
    }
    if (baseInstance == nullptr) {
        added += ", uint " + std::string(kBaseInstance) + " [[base_instance]]";
    }
    added += ", constant float2& " + std::string(kScale) + " [[buffer(" +
             std::to_string(scaleSlot) + ")]]";
    if (entry.parameters.empty()) {
        added.erase(0, 2);
    }
    text.insert(entry.closeParen, added);
    if (layerMember.empty()) {
        text.insert(structClose, "    uint " + std::string(kLayerOutput) +
                                     " [[render_target_array_index]];\n");
    }
    // A draw of lines or triangles: the point size, which GL rasterizes them
    // without, goes to an output no fragment function reads.
    if (!form.pointPrimitives) {
        static constexpr const char kPointSize[] = "[[point_size]]";
        const std::size_t pointSize = text.find(kPointSize, structOpen);
        const std::size_t close = text.find("};", structOpen);
        if (pointSize != kNone && close != kNone && pointSize < close) {
            text.replace(pointSize, std::strlen(kPointSize), kPointSizeOutput);
        }
    }
    const std::size_t declarations = declarationPoint(text, structOpen);
    if (declarations == kNone) {
        return decline("namespace-line");
    }
    text.insert(declarations, "\n" + formComment(form) + offsetsDeclaration(form));
    return text;
}

std::int32_t freeVertexBufferSlot(const std::string& vertexMsl,
                                  std::uint32_t layoutBuffers) {
    std::array<bool, 31> used{};
    for (std::uint32_t slot = 0; slot <= layoutBuffers && slot < used.size(); ++slot) {
        used[slot] = true;
    }
    // The runtime's own vertex values: the default uniform block (bound at
    // 16 whether or not the text names it), the graphics texture buffer
    // sizes, the multiview view mask and the argument buffers, the storage
    // buffer sizes, the fragment shading rate state; and 15 and 21, which
    // the fragment stage keeps for its own values.
    for (const std::size_t reserved :
         {15u, 16u, 21u, 22u, 24u, 25u, 26u, 27u, 28u, 29u, 30u}) {
        used[reserved] = true;
    }
    static constexpr const char* kAttribute = "[[buffer(";
    const std::size_t length = std::strlen(kAttribute);
    for (std::size_t at = vertexMsl.find(kAttribute); at != kNone;
         at = vertexMsl.find(kAttribute, at + length)) {
        const unsigned long index =
            std::strtoul(vertexMsl.c_str() + at + length, nullptr, 10);
        if (index < used.size()) {
            used[index] = true;
        }
    }
    for (std::int32_t slot = 20; slot >= 1; --slot) {
        if (!used[static_cast<std::size_t>(slot)]) {
            return slot;
        }
    }
    return -1;
}

std::string fragmentMslWithEmulatedSampleInputs(const std::string& fragmentMsl,
                                                const DrawForm& form,
                                                std::int32_t sliceSlot,
                                                const char** declined) {
    auto decline = [&](const char* why) {
        if (declined != nullptr) {
            *declined = why;
        }
        return std::string();
    };
    if (declined != nullptr) {
        *declined = nullptr;
    }
    if (!formIsKnown(form) || (!form.layered && sliceSlot < 0)) {
        return decline("form");
    }
    if (namesInUse(fragmentMsl)) {
        return decline("names-in-use");
    }
    Entry entry;
    if (!findEntry(fragmentMsl, "fragment", &entry)) {
        return decline("entry-function");
    }
    const std::string h = unsignedLiteral(form.hostSamples);
    const std::string k = unsignedLiteral(form.layers);
    const std::string shift = form.multisampleRasterization
        ? "(" + std::string(kLayer) + " * " + h + ")"
        : std::string("0u");

    std::string text = fragmentMsl;
    std::vector<std::pair<std::string, std::string>> renames;  // attribute, name
    std::string added;
    std::string prologue;
    const Parameter* target = parameterWith(entry, "[[render_target_array_index]]");
    if (form.layered) {
        // The slice is the render target array index less K times the GL
        // layer, which a read of gl_Layer gives back.
        if (target != nullptr) {
            renames.emplace_back("[[render_target_array_index]]", kTargetIndexInput);
            prologue += "\n    uint " + target->name + " = " + kTargetIndexInput + " / " +
                        k + ";";
        } else {
            added += ", uint " + std::string(kTargetIndexInput) +
                     " [[render_target_array_index]]";
        }
        prologue = "\n    const uint " + std::string(kLayer) + " = " +
                   kTargetIndexInput + " % " + k + ";" + prologue;
    } else {
        added += ", constant uint& " + std::string(kSliceInput) + " [[buffer(" +
                 std::to_string(sliceSlot) + ")]]";
        prologue = "\n    const uint " + std::string(kLayer) + " = " + kSliceInput + ";";
    }
    // GL's sample number and coverage input: the slice's samples k * H to
    // k * H + H - 1. The renamed inputs keep their attributes, so the
    // rewrites made after this one (per-sample shading, the GL shapes of the
    // coverage input, the post-depth stencil test) find them; each defines
    // the input's name again from them before the lines below run. The
    // coverage after the early tests (post_depth_coverage) is the slice's
    // own: each sample is tested in the slice that holds it.
    if (const Parameter* sample = parameterWith(entry, "[[sample_id]]")) {
        renames.emplace_back("[[sample_id]]", kSampleInput);
        prologue += "\n    uint " + sample->name + " = " + kSampleInput + " + " + shift + ";";
    }
    const char* maskAttribute = parameterWith(entry, "[[sample_mask]]") != nullptr
                                    ? "[[sample_mask]]"
                                    : "[[sample_mask, post_depth_coverage]]";
    if (const Parameter* mask = parameterWith(entry, maskAttribute)) {
        renames.emplace_back(maskAttribute, kMaskInput);
        // A last slice partly unused: its other samples, which hold no GL
        // sample, are not GL coverage.
        const std::string covered = form.multisampleRasterization && lastSliceShort(form)
            ? "(" + std::string(kMaskInput) + " & " + sliceSampleMaskExpression(form) + ")"
            : std::string(kMaskInput);
        prologue += "\n    uint " + mask->name + " = " + covered + " << " + shift + ";";
    }
    for (const auto& rename : renames) {
        Entry current;
        const Parameter* parameter = nullptr;
        if (!findEntry(text, "fragment", &current) ||
            (parameter = parameterWith(current, rename.first.c_str())) == nullptr ||
            !renameParameter(text, current, *parameter, rename.second)) {
            return decline("parameter");
        }
    }

    // The inputs evaluated at the pixel's centre. In the layered form slice
    // k's primitive is moved by minus the slice's offset, so the centre of
    // the pixel it rasterizes lies at the GL pixel's centre plus the offset;
    // GL 4.6 core section 14.3.1 asks for a point inside the pixel. Each such
    // input is read at the GL pixel's centre instead: the function starts by
    // taking from the value the rasterizer gave it the offset times the
    // input's derivatives, which is the value at the GL pixel's centre for an
    // input that varies linearly across the window, and to the second order
    // in the offset for one interpolated with perspective. Two inputs the
    // rasterizer gives equal values keep equal values, as GL draws them: each
    // is corrected by the same arithmetic of equal operands (an interpolant
    // evaluated at an offset is not: two of equal values can differ in their
    // last bits). The input structure, every read of it and an input bound to
    // a reference parameter stay as they are. An interpolation the function
    // makes at the centre (interpolate_at_center) is made at 0.5 - offset[k]
    // from the pixel's top-left corner, where Metal measures the offsets of
    // interpolate_at_offset from. Inputs with the flat, centroid or sample
    // qualifier need nothing: a centroid is a covered sample of the slice, a
    // point of the primitive inside the pixel, and a sample is the GL
    // sample's own position. Nor does a draw that shades every sample, whose
    // inputs the build gives the sample qualifier.
    const bool centreRead = form.layered && form.multisampleRasterization &&
                            !form.perSampleShading;
    std::string stageInName;
    std::vector<Member> centreMembers;
    if (centreRead) {
        Entry current;
        const Parameter* stageIn = nullptr;
        std::size_t structOpen = kNone;
        std::size_t structClose = kNone;
        if (findEntry(text, "fragment", &current) &&
            (stageIn = parameterWith(current, "[[stage_in]]")) != nullptr) {
            const std::size_t nameAt = stageIn->text.rfind(
                stageIn->name, stageIn->text.find("[["));
            const std::string stageInType =
                nameAt == kNone ? std::string() : trimmed(stageIn->text.substr(0, nameAt));
            if (!stageInType.empty() &&
                findStruct(text, stageInType, &structOpen, &structClose)) {
                stageInName = stageIn->name;
                for (const Member& member : membersOf(text, structOpen, structClose)) {
                    if (centreInput(member)) {
                        centreMembers.push_back(member);
                    }
                }
            }
        }
    }
    // The renames changed the lengths before the body: find it again.
    Entry renamed;
    if (!findEntry(text, "fragment", &renamed)) {
        return decline("entry-function");
    }

    // Calls inside main0's body: gl_SamplePosition (the translator's
    // get_sample_position(id)), interpolation at a sample, at the centre and
    // at an offset, and the raster sample count. Each edit replaces a callee's name
    // or a whole call without arguments, or inserts text at an argument
    // list's two ends, so that the edits of calls nested in an argument stay
    // apart. Applied last first, so that each position stays valid; of two
    // insertions at one position the closing one is applied first, so that
    // it lands after the other.
    struct Edit {
        std::size_t at;
        std::size_t length;
        std::string replacement;
        int closing;
    };
    std::vector<Edit> edits;
    const std::string body = text.substr(0, renamed.bodyClose);
    const bool layeredRaster = form.layered && form.multisampleRasterization;
    if (form.multisampleRasterization) {
        for (const Call& call : callsOf(body, "get_sample_position", false,
                                        renamed.bodyOpen)) {
            const std::size_t nameAt = call.open - std::strlen("get_sample_position");
            if (form.layered) {
                edits.push_back({nameAt, call.open - nameAt, kPosition, 0});
            } else {
                edits.push_back({call.open + 1, 0, "(", 0});
                edits.push_back({call.close, 0, ") % " + h, 1});
            }
        }
    }
    for (const Call& call : callsOf(body, "interpolate_at_sample", true,
                                    renamed.bodyOpen)) {
        const std::size_t nameAt = call.open - std::strlen("interpolate_at_sample");
        if (layeredRaster) {
            edits.push_back({nameAt, call.open - nameAt, "interpolate_at_offset", 0});
            edits.push_back({call.open + 1, 0, std::string(kSampleOffset) + "(", 0});
            edits.push_back({call.close, 0, std::string(", ") + kLayer + ")", 1});
        } else {
            edits.push_back({call.open + 1, 0, "(", 0});
            edits.push_back({call.close, 0, ") % " + h, 1});
        }
    }
    bool centreUsed = false;
    if (centreRead) {
        for (const Call& call : callsOf(body, "interpolate_at_center", true,
                                        renamed.bodyOpen)) {
            if (call.close != call.open + 1) {
                continue;
            }
            const std::size_t nameAt = call.open - std::strlen("interpolate_at_center");
            edits.push_back({nameAt, call.close + 1 - nameAt,
                             std::string("interpolate_at_offset(") + kCentre + ")", 0});
            centreUsed = true;
        }
    }
    if (layeredRaster) {
        // An offset from the pixel's corner (interpolateAtOffset) is one from
        // the GL pixel's corner: in the slice's moved raster it lies at minus
        // the slice's offset.
        for (const Call& call : callsOf(body, "interpolate_at_offset", true,
                                        renamed.bodyOpen)) {
            edits.push_back({call.open + 1, 0, "(", 0});
            edits.push_back({call.close, 0,
                             std::string(") - ") + kOffsets + "[" + kLayer + "]", 1});
        }
    }
    for (const Call& call : callsOf(body, "get_num_samples", false, renamed.bodyOpen)) {
        const std::size_t nameAt = call.open - std::strlen("get_num_samples");
        if (call.close == call.open + 1) {
            edits.push_back({nameAt, call.close + 1 - nameAt,
                             unsignedLiteral(form.samples), 0});
        }
    }
    if (centreUsed) {
        prologue += "\n    const float2 " + std::string(kCentre) + " = float2(0.5) - " + kOffsets +
                    "[" + kLayer + "];";
    }
    // Each centre input at the GL pixel's centre: v - (o.x dv/dx + o.y dv/dy)
    // with o the slice's offset, in the window's x to the right and y down,
    // as the rasterizer's derivatives are. Two fused multiply-adds in a fixed
    // order, which the compiler cannot round otherwise for one input than for
    // another.
    for (const Member& member : centreMembers) {
        const std::string input = stageInName + "." + member.name;
        const std::string offset = std::string(kOffsets) + "[" + kLayer + "]";
        prologue += "\n    " + input + " = fma(" + member.type + "(-" + offset + ".x), dfdx(" +
                    input + "), fma(" + member.type + "(-" + offset + ".y), dfdy(" + input +
                    "), " + input + "));";
    }
    std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) {
        return a.at != b.at ? a.at > b.at : a.closing > b.closing;
    });
    std::size_t limit = kNone;
    for (const Edit& edit : edits) {
        if (limit != kNone && edit.at + edit.length > limit) {
            return decline("nested-calls");
        }
        text.replace(edit.at, edit.length, edit.replacement);
        limit = edit.at;
    }
    text.insert(renamed.bodyOpen + 1, prologue);
    if (!added.empty()) {
        if (renamed.parameters.empty()) {
            added.erase(0, 2);
        }
        text.insert(renamed.closeParen, added);
    }

    // The program-scope tables: the position of each GL sample from the
    // pixel's top-left corner, x to the right and y down as Metal counts
    // them (the translator turns y over for gl_SamplePosition), and a
    // sample's offset from the pixel's corner in the slice's own raster.
    std::string declarations = formComment(form);
    if (form.layered) {
        declarations += offsetsDeclaration(form);
        declarations += "constant float2 " + std::string(kPositions) + "[" +
                        std::to_string(form.samples) + "] = {";
        for (std::uint32_t i = 0; i < form.samples; ++i) {
            std::uint32_t x = 0;
            std::uint32_t y = 0;
            samplePosition256(*form.pattern, i, &x, &y);
            declarations += std::string(i != 0 ? ", " : "") + "float2(" +
                            floatLiteral(static_cast<float>(x) / 256.0f) + ", " +
                            floatLiteral(static_cast<float>(y) / 256.0f) + ")";
        }
        declarations += "};\n";
        const std::string last = unsignedLiteral(form.samples - 1);
        declarations += "static inline float2 " + std::string(kPosition) +
                        "(uint i)\n{\n    return " + kPositions + "[min(i, " + last +
                        ")];\n}\n";
        declarations += "static inline float2 " + std::string(kSampleOffset) +
                        "(uint i, uint layer)\n{\n    return " + kPositions + "[min(i, " +
                        last + ")] - " + kOffsets + "[min(layer, " +
                        unsignedLiteral(form.layers - 1) + ")];\n}\n";
    }
    const std::size_t declarationAt = declarationPoint(text, renamed.openParen);
    if (declarationAt == kNone) {
        return decline("namespace-line");
    }
    text.insert(declarationAt, "\n" + declarations);
    return text;
}

namespace {

constexpr const char kMaskOutputType[] = "_ap_emu_mask_out";
constexpr const char kMaskOutput[] = "_ap_emu_mask";
constexpr const char kSampleGuardInput[] = "_ap_emu_sample_guard";

// `text` with every `return;` of main0's body made `return <value>;`, and the
// same statement added at the body's end: a function that returned nothing
// returns `value`.
bool returnValueFromVoid(std::string& text, const Entry& entry,
                         const std::string& value) {
    static constexpr const char kReturn[] = "return;";
    static constexpr std::size_t kLength = sizeof(kReturn) - 1;
    const std::string statement = "return " + value + ";";
    std::string body;
    std::size_t copied = entry.bodyOpen;
    for (std::size_t at = text.find(kReturn, entry.bodyOpen);
         at != kNone && at < entry.bodyClose; at = text.find(kReturn, at + kLength)) {
        if (at > 0 && identifierChar(text[at - 1])) {
            continue;
        }
        body.append(text, copied, at - copied);
        body += statement;
        copied = at + kLength;
    }
    body.append(text, copied, entry.bodyClose - copied);
    body += "    " + statement + "\n";
    text.replace(entry.bodyOpen, entry.bodyClose - entry.bodyOpen, body);
    // The return type, just before the entry function's name.
    std::size_t typeEnd = entry.openParen - std::strlen("main0");
    while (typeEnd > 0 && text[typeEnd - 1] == ' ') {
        --typeEnd;
    }
    std::size_t typeBegin = typeEnd;
    while (typeBegin > 0 && identifierChar(text[typeBegin - 1])) {
        --typeBegin;
    }
    if (text.compare(typeBegin, typeEnd - typeBegin, "void") != 0) {
        return false;
    }
    text.replace(typeBegin, typeEnd - typeBegin, kMaskOutputType);
    return true;
}

// The sample mask of a draw into images whose last slice holds fewer GL
// samples than the slice has samples (an image of 6 samples in two slices
// of 4): every fragment function writes the samples of its slice that hold
// GL samples and no others, a function without a sample mask output gets
// one, and one that returns nothing returns a structure that holds it. A
// function that runs once a sample does nothing for a sample that holds no
// GL sample: the invocation is discarded as soon as its slice is known, so
// that its side effects are not made (GL runs no invocation for a sample
// the image does not have).
std::string fragmentMslWithShortSliceMask(const std::string& fragmentMsl,
                                          const DrawForm& form,
                                          const char** declined) {
    auto decline = [&](const char* why) {
        if (declined != nullptr) {
            *declined = why;
        }
        return std::string();
    };
    const std::string sliceMask = sliceSampleMaskExpression(form);
    std::string text = fragmentMsl;
    Entry entry;
    if (!findEntry(text, "fragment", &entry)) {
        return decline("entry-function");
    }

    // The mask output.
    if (entry.returnType == "void") {
        if (!returnValueFromVoid(text, entry,
                                 std::string(kMaskOutputType) + "{" + sliceMask + "}")) {
            return decline("entry-function");
        }
    } else {
        std::size_t structOpen = kNone;
        std::size_t structClose = kNone;
        if (!findStruct(text, entry.returnType, &structOpen, &structClose)) {
            return decline("output-structure");
        }
        std::string mask = memberWith(text, structOpen, structClose, "[[sample_mask]]");
        std::string statement;
        if (mask.empty()) {
            // Written after every other output, before each return.
            mask = kMaskOutput;
            statement = "out." + mask + " = " + sliceMask + ";";
        } else {
            statement = "out." + mask + " = (out." + mask + " >> (" + kLayer + " * " +
                        unsignedLiteral(form.hostSamples) + ")) & " + sliceMask + ";";
        }
        if (!wrapReturns(text, entry.bodyOpen, entry.bodyClose, statement)) {
            return decline("returns");
        }
        if (mask == kMaskOutput) {
            text.insert(structClose, "    uint " + std::string(kMaskOutput) +
                                         " [[sample_mask]];\n");
        }
    }

    // The guard of a function that runs once a sample.
    if (!findEntry(text, "fragment", &entry)) {
        return decline("entry-function");
    }
    const Parameter* sampleId = parameterWith(entry, "[[sample_id]]");
    const bool perSample =
        sampleId != nullptr || text.find(", sample_perspective") != kNone ||
        text.find(", sample_no_perspective") != kNone ||
        hasParameterAttributePrefix(entry, "[[color(");
    if (form.multisampleRasterization && perSample) {
        const std::string sampleName = sampleId != nullptr ? sampleId->name
                                                           : std::string(kSampleGuardInput);
        const std::string layerLine = "const uint " + std::string(kLayer) + " = ";
        const std::size_t lineAt = text.find(layerLine, entry.bodyOpen);
        const std::size_t lineEnd = lineAt == kNone ? kNone : text.find(';', lineAt);
        if (lineAt == kNone || lineEnd == kNone || lineEnd > entry.bodyClose) {
            return decline("sample-inputs");
        }
        text.insert(lineEnd + 1, "\n    if (" + std::string(kLayer) + " == " +
                                     unsignedLiteral(form.layers - 1) + " && " +
                                     sampleName + " >= " +
                                     unsignedLiteral(formLastSliceSamples(form)) +
                                     ") { discard_fragment(); return {}; }");
        if (sampleId == nullptr) {
            std::string added = ", uint " + std::string(kSampleGuardInput) + " [[sample_id]]";
            if (entry.parameters.empty()) {
                added.erase(0, 2);
            }
            text.insert(entry.closeParen, added);
        }
    }

    // The structure a function that returned nothing returns, and the mark
    // of a rewritten text.
    if (!findEntry(text, "fragment", &entry)) {
        return decline("entry-function");
    }
    const std::size_t declarationAt = declarationPoint(text, entry.openParen);
    if (declarationAt == kNone) {
        return decline("namespace-line");
    }
    std::string declarations = std::string(kMaskMarker) + "\n";
    if (entry.returnType == kMaskOutputType) {
        declarations += "struct " + std::string(kMaskOutputType) + "\n{\n    uint " +
                        kMaskOutput + " [[sample_mask]];\n};\n";
    }
    text.insert(declarationAt, declarations);
    return text;
}

}  // namespace

std::string fragmentMslWithEmulatedSampleMask(const std::string& fragmentMsl,
                                              const DrawForm& form,
                                              const char** declined) {
    if (declined != nullptr) {
        *declined = nullptr;
    }
    if (!formIsKnown(form)) {
        if (declined != nullptr) {
            *declined = "form";
        }
        return std::string();
    }
    if (fragmentMsl.find(kMaskMarker) != kNone) {
        return fragmentMsl;
    }
    Entry entry;
    if (!findEntry(fragmentMsl, "fragment", &entry)) {
        if (declined != nullptr) {
            *declined = "entry-function";
        }
        return std::string();
    }
    if (fragmentMsl.find("const uint " + std::string(kLayer) + " = ") == kNone) {
        if (declined != nullptr) {
            *declined = "sample-inputs";
        }
        return std::string();
    }
    if (lastSliceShort(form)) {
        return fragmentMslWithShortSliceMask(fragmentMsl, form, declined);
    }
    if (entry.returnType == "void") {
        return fragmentMsl;
    }
    std::size_t structOpen = kNone;
    std::size_t structClose = kNone;
    if (!findStruct(fragmentMsl, entry.returnType, &structOpen, &structClose)) {
        return fragmentMsl;
    }
    const std::string mask =
        memberWith(fragmentMsl, structOpen, structClose, "[[sample_mask]]");
    if (mask.empty()) {
        return fragmentMsl;
    }
    const std::uint32_t hostMask = (1u << form.hostSamples) - 1u;
    std::string text = fragmentMsl;
    const std::string statement = "out." + mask + " = (out." + mask + " >> (" + kLayer +
                                  " * " + unsignedLiteral(form.hostSamples) + ")) & " +
                                  unsignedLiteral(hostMask) + ";";
    if (!wrapReturns(text, entry.bodyOpen, entry.bodyClose, statement)) {
        if (declined != nullptr) {
            *declined = "returns";
        }
        return std::string();
    }
    const std::size_t declarationAt = declarationPoint(text, entry.openParen);
    if (declarationAt == kNone) {
        if (declined != nullptr) {
            *declined = "namespace-line";
        }
        return std::string();
    }
    text.insert(declarationAt, std::string(kMaskMarker) + "\n");
    return text;
}

}  // namespace appgl::sample_emulation
