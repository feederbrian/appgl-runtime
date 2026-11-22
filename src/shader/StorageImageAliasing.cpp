#include "StorageImageAliasing.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace appgl {
namespace {

constexpr std::size_t npos = std::string::npos;

bool isIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isSpace(char c) {
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

// The parenthesis that closes the one at `open`, or npos.
std::size_t matchingParen(const std::string& text, std::size_t open) {
    int depth = 0;
    for (std::size_t i = open; i < text.size(); ++i) {
        if (text[i] == '(') {
            ++depth;
        } else if (text[i] == ')') {
            if (--depth == 0) {
                return i;
            }
        }
    }
    return npos;
}

struct Span {
    std::size_t begin = 0;
    std::size_t end = 0;
};

Span trimmed(const std::string& text, Span span) {
    while (span.begin < span.end && isSpace(text[span.begin])) {
        ++span.begin;
    }
    while (span.end > span.begin && isSpace(text[span.end - 1])) {
        --span.end;
    }
    return span;
}

// The elements of the list between two parentheses, split at its top-level
// commas. Angle brackets nest in a parameter list (template arguments) but
// not in a call's arguments, where '<' may be a comparison.
std::vector<Span> splitList(const std::string& text, std::size_t begin,
                            std::size_t end, bool angles) {
    std::vector<Span> out;
    int depth = 0;
    std::size_t start = begin;
    for (std::size_t i = begin; i < end; ++i) {
        const char c = text[i];
        if (c == '(' || c == '[' || c == '{' || (angles && c == '<')) {
            ++depth;
        } else if (c == ')' || c == ']' || c == '}' || (angles && c == '>')) {
            --depth;
        } else if (c == ',' && depth == 0) {
            out.push_back(trimmed(text, Span{start, i}));
            start = i + 1;
        }
    }
    const Span last = trimmed(text, Span{start, end});
    if (!out.empty() || last.begin < last.end) {
        out.push_back(last);
    }
    return out;
}

// A parameter of the form `textureK<E, access::A> name` with an optional
// `[[texture(N)]]`: K and E as written, A, the name, and the slot (-1 when
// the parameter has no texture attribute). `array<...>` and every other
// form are not image parameters.
struct ImageParameter {
    bool valid = false;
    std::string kind;
    std::string element;
    std::string access;
    std::string name;
    long slot = -1;
    // The span of the access word in the parameter's text.
    Span accessSpan;
};

std::size_t skipSpaces(const std::string& text, std::size_t at, std::size_t end) {
    while (at < end && isSpace(text[at])) {
        ++at;
    }
    return at;
}

std::size_t identifierEnd(const std::string& text, std::size_t at, std::size_t end) {
    while (at < end && isIdentChar(text[at])) {
        ++at;
    }
    return at;
}

ImageParameter parseImageParameter(const std::string& text, Span span) {
    ImageParameter out;
    std::size_t at = span.begin;
    static constexpr std::string_view kTexture = "texture";
    if (span.end - span.begin < kTexture.size() ||
        text.compare(at, kTexture.size(), kTexture) != 0) {
        return out;
    }
    const std::size_t kindEnd = identifierEnd(text, at, span.end);
    out.kind = text.substr(at, kindEnd - at);
    at = skipSpaces(text, kindEnd, span.end);
    if (at >= span.end || text[at] != '<') {
        return out;
    }
    at = skipSpaces(text, at + 1, span.end);
    const std::size_t elementEnd = identifierEnd(text, at, span.end);
    if (elementEnd == at) {
        return out;
    }
    out.element = text.substr(at, elementEnd - at);
    at = skipSpaces(text, elementEnd, span.end);
    if (at >= span.end || text[at] != ',') {
        return out;
    }
    at = skipSpaces(text, at + 1, span.end);
    static constexpr std::string_view kAccess = "access::";
    if (text.compare(at, kAccess.size(), kAccess) != 0) {
        return out;
    }
    at += kAccess.size();
    const std::size_t accessEnd = identifierEnd(text, at, span.end);
    out.access = text.substr(at, accessEnd - at);
    out.accessSpan = Span{at, accessEnd};
    if (out.access != "read" && out.access != "write" &&
        out.access != "read_write") {
        return out;
    }
    at = skipSpaces(text, accessEnd, span.end);
    if (at >= span.end || text[at] != '>') {
        return out;
    }
    at = skipSpaces(text, at + 1, span.end);
    const std::size_t nameEnd = identifierEnd(text, at, span.end);
    if (nameEnd == at) {
        return out;
    }
    out.name = text.substr(at, nameEnd - at);
    at = skipSpaces(text, nameEnd, span.end);
    if (at < span.end) {
        static constexpr std::string_view kAttr = "[[texture(";
        if (text.compare(at, kAttr.size(), kAttr) != 0) {
            return out;
        }
        at += kAttr.size();
        const std::size_t digitsEnd = [&] {
            std::size_t d = at;
            while (d < span.end &&
                   std::isdigit(static_cast<unsigned char>(text[d])) != 0) {
                ++d;
            }
            return d;
        }();
        if (digitsEnd == at || digitsEnd + 3 > span.end ||
            text.compare(digitsEnd, 3, ")]]") != 0 ||
            skipSpaces(text, digitsEnd + 3, span.end) != span.end) {
            return out;
        }
        out.slot = std::stol(text.substr(at, digitsEnd - at));
    }
    out.valid = true;
    return out;
}

// Positions of `name` as a whole identifier, not a member (after '.' or
// "->"), from `from` to `to`.
std::vector<std::size_t> identifierUses(const std::string& text,
                                        const std::string& name,
                                        std::size_t from, std::size_t to) {
    std::vector<std::size_t> out;
    std::size_t pos = from;
    while ((pos = text.find(name, pos)) != npos && pos < to) {
        const std::size_t end = pos + name.size();
        const bool startOk = pos == 0 || !isIdentChar(text[pos - 1]);
        const bool endOk = end >= text.size() || !isIdentChar(text[end]);
        std::size_t before = pos;
        while (before > 0 && isSpace(text[before - 1])) {
            --before;
        }
        const bool member =
            (before > 0 && text[before - 1] == '.') ||
            (before > 1 && text[before - 1] == '>' && text[before - 2] == '-');
        if (startOk && endOk && !member) {
            out.push_back(pos);
        }
        pos = end;
    }
    return out;
}

// A function defined at the top level of the text: its name and the span of
// its parameter list (between its parentheses).
struct FunctionDefinition {
    std::string name;
    std::size_t open = 0;
    std::size_t close = 0;
};

std::vector<FunctionDefinition> topLevelFunctions(const std::string& text) {
    std::vector<FunctionDefinition> out;
    int depth = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            const std::size_t eol = text.find('\n', i);
            i = eol == npos ? text.size() : eol;
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            const std::size_t close = text.find("*/", i + 2);
            i = close == npos ? text.size() : close + 2;
            continue;
        }
        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            depth = std::max(0, depth - 1);
        } else if (c == '(' && depth == 0) {
            std::size_t nameEnd = i;
            while (nameEnd > 0 && isSpace(text[nameEnd - 1])) {
                --nameEnd;
            }
            std::size_t nameBegin = nameEnd;
            while (nameBegin > 0 && isIdentChar(text[nameBegin - 1])) {
                --nameBegin;
            }
            const std::size_t close = matchingParen(text, i);
            if (close == npos) {
                break;
            }
            if (nameBegin < nameEnd) {
                std::size_t after = skipSpaces(text, close + 1, text.size());
                if (after < text.size() && text[after] == '{') {
                    out.push_back(FunctionDefinition{
                        text.substr(nameBegin, nameEnd - nameBegin), i, close});
                }
            }
            i = close + 1;
            continue;
        }
        ++i;
    }
    return out;
}

// The entry function: the last top-level definition whose line begins with
// the stage qualifier (after any attribute), as SPIRV-Cross writes it.
bool isEntryDefinition(const std::string& text, const FunctionDefinition& def) {
    std::size_t lineBegin = text.rfind('\n', def.open);
    lineBegin = lineBegin == npos ? 0 : lineBegin + 1;
    std::string_view line(text.data() + lineBegin, def.open - lineBegin);
    for (const char* qualifier : {"fragment ", "vertex ", "kernel "}) {
        const std::size_t at = line.find(qualifier);
        if (at == std::string_view::npos) {
            continue;
        }
        bool attributesOnly = true;
        std::size_t k = 0;
        while (k < at) {
            if (isSpace(line[k])) {
                ++k;
                continue;
            }
            if (line.compare(k, 2, "[[") == 0) {
                const std::size_t closeAttr = line.find("]]", k + 2);
                if (closeAttr == std::string_view::npos || closeAttr > at) {
                    attributesOnly = false;
                    break;
                }
                k = closeAttr + 2;
                continue;
            }
            attributesOnly = false;
            break;
        }
        if (attributesOnly) {
            return true;
        }
    }
    return false;
}

// Text edits applied from the last to the first, so that earlier offsets
// stay valid.
struct Edit {
    std::size_t at = 0;
    std::size_t length = 0;
    std::string replacement;
};

// False, and the text unchanged, when two edits overlap.
bool applyEdits(std::string& text, std::vector<Edit> edits) {
    std::sort(edits.begin(), edits.end(),
              [](const Edit& a, const Edit& b) { return a.at > b.at; });
    for (std::size_t k = 1; k < edits.size(); ++k) {
        if (edits[k].at + edits[k].length > edits[k - 1].at) {
            return false;
        }
    }
    for (const Edit& edit : edits) {
        text.replace(edit.at, edit.length, edit.replacement);
    }
    return true;
}

// Removes the elements `drop` (indices into `pieces`) of a list, keeping the
// separators between the elements that stay.
std::string listWithout(const std::string& text, const std::vector<Span>& pieces,
                        const std::vector<std::size_t>& drop) {
    std::string out;
    bool first = true;
    for (std::size_t k = 0; k < pieces.size(); ++k) {
        if (std::find(drop.begin(), drop.end(), k) != drop.end()) {
            continue;
        }
        if (!first) {
            out += ", ";
        }
        out.append(text, pieces[k].begin, pieces[k].end - pieces[k].begin);
        first = false;
    }
    return out;
}

constexpr std::uint32_t kMetalReadWriteTexturesPerFunction = 8;

}  // namespace

StorageImageAliasRewrite mslWithAliasedStorageImagesMerged(
    const std::string& msl,
    const std::vector<std::vector<std::uint32_t>>& slotGroups) {
    StorageImageAliasRewrite result;
    std::vector<std::vector<std::uint32_t>> groups;
    for (const auto& group : slotGroups) {
        if (group.size() >= 2) {
            groups.push_back(group);
        }
    }
    if (groups.empty()) {
        result.declined = "no group of two image arguments";
        return result;
    }
    // Image arguments that live in an argument buffer, or that the runtime
    // backs with companion textures (multisample and sparse images), are
    // not plain arguments of the entry function.
    if (msl.find("spvDescriptorSet") != npos) {
        result.declined = "the function takes its images from an argument buffer";
        return result;
    }
    if (msl.find("appgl_ms_storage") != npos || msl.find("appgl_sparse") != npos) {
        result.declined = "an image of the function has companion textures";
        return result;
    }

    const std::vector<FunctionDefinition> functions = topLevelFunctions(msl);
    const FunctionDefinition* entry = nullptr;
    for (const auto& def : functions) {
        if (isEntryDefinition(msl, def)) {
            entry = &def;
        }
    }
    if (entry == nullptr) {
        result.declined = "no entry function";
        return result;
    }
    const std::vector<Span> entryParams =
        splitList(msl, entry->open + 1, entry->close, true);

    // Every image argument of the entry function, by slot.
    std::unordered_map<long, std::size_t> paramBySlot;
    std::vector<ImageParameter> parsed(entryParams.size());
    std::vector<std::string> imageArgumentNames;
    for (std::size_t k = 0; k < entryParams.size(); ++k) {
        parsed[k] = parseImageParameter(msl, entryParams[k]);
        if (parsed[k].valid && parsed[k].slot >= 0) {
            paramBySlot[parsed[k].slot] = k;
            imageArgumentNames.push_back(parsed[k].name);
        }
    }

    // Every image a function of the text declares must be one of the entry
    // function's image arguments passed down by name (SPIRV-Cross passes the
    // resources a function uses as parameters of the same name). An image
    // the shader hands to a function as an argument of its own, or a local
    // image value, is a form this rewrite does not follow.
    std::vector<Span> parameterLists;
    for (const auto& def : functions) {
        parameterLists.push_back(Span{def.open, def.close});
        if (&def == entry) {
            continue;
        }
        for (const Span& piece : splitList(msl, def.open + 1, def.close, true)) {
            const std::size_t access = msl.find("access::", piece.begin);
            if (access == npos || access >= piece.end) {
                continue;  // not an image (a sampled texture has no access)
            }
            const ImageParameter param = parseImageParameter(msl, piece);
            if (!param.valid) {
                result.declined = "a function takes an image in a form this rewrite does not read";
                return result;
            }
            if (std::find(imageArgumentNames.begin(), imageArgumentNames.end(),
                          param.name) == imageArgumentNames.end()) {
                result.declined = "a function takes an image under a name of its own";
                return result;
            }
        }
    }
    // An image value declared anywhere but in a parameter list (a local copy
    // of an image) would take stores this rewrite does not see.
    for (std::size_t pos = msl.find("access::"); pos != npos;
         pos = msl.find("access::", pos + 1)) {
        const bool inList = std::any_of(
            parameterLists.begin(), parameterLists.end(),
            [&](const Span& list) { return pos > list.begin && pos < list.end; });
        if (!inList) {
            result.declined = "an image value is declared outside a parameter list";
            return result;
        }
    }

    struct Group {
        std::size_t keep = 0;                 // index into entryParams
        std::vector<std::size_t> merged;      // indices into entryParams
    };
    std::vector<Group> plan;
    std::vector<std::size_t> claimed;
    for (const auto& group : groups) {
        Group g;
        bool first = true;
        for (const std::uint32_t slot : group) {
            const auto it = paramBySlot.find(static_cast<long>(slot));
            if (it == paramBySlot.end()) {
                result.declined = "a slot of the group is not an image argument";
                return result;
            }
            if (std::find(claimed.begin(), claimed.end(), it->second) !=
                claimed.end()) {
                result.declined = "a slot is in two groups";
                return result;
            }
            claimed.push_back(it->second);
            if (first) {
                g.keep = it->second;
                first = false;
            } else {
                g.merged.push_back(it->second);
            }
        }
        const ImageParameter& keep = parsed[g.keep];
        bool written = false;
        for (std::size_t index : g.merged) {
            const ImageParameter& other = parsed[index];
            if (other.kind != keep.kind || other.element != keep.element) {
                result.declined = "the images of a group have different types";
                return result;
            }
        }
        std::vector<std::size_t> members = g.merged;
        members.push_back(g.keep);
        for (std::size_t index : members) {
            const std::string& name = parsed[index].name;
            // Image atomic operations reach the texture through a buffer of
            // their own, which this rewrite does not merge.
            if (msl.find(name + "_atomic") != npos) {
                result.declined = "an image of a group takes atomic operations";
                return result;
            }
            for (std::size_t use : identifierUses(msl, name, 0, msl.size())) {
                std::size_t at = skipSpaces(msl, use + name.size(), msl.size());
                if (at < msl.size() && msl[at] == '.' &&
                    msl.compare(at + 1, 6, "write(") == 0) {
                    written = true;
                }
            }
        }
        if (!written) {
            result.declined = "no store through the images of a group";
            return result;
        }
        plan.push_back(std::move(g));
    }

    // 1. The entry function's parameter list: the merged arguments leave it,
    //    the kept one is declared read_write.
    std::string text = msl;
    std::vector<std::size_t> dropped;
    std::vector<std::pair<std::string, std::string>> renames;  // from, to
    std::vector<std::string> keptNames;
    for (const Group& g : plan) {
        for (std::size_t index : g.merged) {
            dropped.push_back(index);
            renames.emplace_back(parsed[index].name, parsed[g.keep].name);
        }
        keptNames.push_back(parsed[g.keep].name);
    }
    std::vector<Span> keptParams;
    std::string entryList;
    {
        bool first = true;
        for (std::size_t k = 0; k < entryParams.size(); ++k) {
            if (std::find(dropped.begin(), dropped.end(), k) != dropped.end()) {
                continue;
            }
            std::string piece = msl.substr(entryParams[k].begin,
                                           entryParams[k].end - entryParams[k].begin);
            const bool kept = std::any_of(plan.begin(), plan.end(),
                                          [&](const Group& g) { return g.keep == k; });
            if (kept && parsed[k].access != "read_write") {
                const std::size_t offset = parsed[k].accessSpan.begin - entryParams[k].begin;
                piece.replace(offset, parsed[k].accessSpan.end - parsed[k].accessSpan.begin,
                              "read_write");
            }
            if (!first) {
                entryList += ", ";
            }
            entryList += piece;
            first = false;
        }
    }
    std::uint32_t readWriteArguments = 0;
    for (std::size_t pos = entryList.find("access::read_write"); pos != npos;
         pos = entryList.find("access::read_write", pos + 1)) {
        ++readWriteArguments;
    }
    if (readWriteArguments > kMetalReadWriteTexturesPerFunction) {
        result.declined = "the function would declare more than eight read_write textures";
        return result;
    }
    const std::size_t entryOpen = entry->open;
    const std::size_t entryClose = entry->close;
    text.replace(entryOpen + 1, entryClose - entryOpen - 1, entryList);
    const std::size_t entryListEnd = entryOpen + 1 + entryList.size();

    // 2. Every other use of a merged image names the kept one.
    for (const auto& rename : renames) {
        std::vector<Edit> edits;
        for (std::size_t use : identifierUses(text, rename.first, 0, text.size())) {
            if (use > entryOpen && use < entryListEnd) {
                continue;
            }
            edits.push_back(Edit{use, rename.first.size(), rename.second});
        }
        if (!applyEdits(text, std::move(edits))) {
            result.declined = "two edits of the text overlap";
            return result;
        }
    }

    // 3. A function that took several images of a group takes the kept one
    //    once, read_write; its calls pass it once.
    std::unordered_map<std::string, std::vector<std::size_t>> droppedParams;
    {
        std::vector<Edit> edits;
        for (const auto& def : topLevelFunctions(text)) {
            if (isEntryDefinition(text, def)) {
                continue;
            }
            const std::vector<Span> params = splitList(text, def.open + 1, def.close, true);
            std::vector<std::size_t> drop;
            std::vector<std::string> seen;
            bool changed = false;
            std::vector<std::string> pieces;
            for (std::size_t k = 0; k < params.size(); ++k) {
                std::string piece = text.substr(params[k].begin, params[k].end - params[k].begin);
                const ImageParameter param = parseImageParameter(text, params[k]);
                if (param.valid &&
                    std::find(keptNames.begin(), keptNames.end(), param.name) != keptNames.end()) {
                    if (std::find(seen.begin(), seen.end(), param.name) != seen.end()) {
                        drop.push_back(k);
                        changed = true;
                        continue;
                    }
                    seen.push_back(param.name);
                    if (param.access != "read_write") {
                        const std::size_t offset = param.accessSpan.begin - params[k].begin;
                        piece.replace(offset, param.accessSpan.end - param.accessSpan.begin,
                                      "read_write");
                        changed = true;
                    }
                }
                pieces.push_back(std::move(piece));
            }
            if (!changed) {
                continue;
            }
            std::string list;
            for (std::size_t k = 0; k < pieces.size(); ++k) {
                list += (k == 0 ? "" : ", ") + pieces[k];
            }
            edits.push_back(Edit{def.open + 1, def.close - def.open - 1, list});
            if (!drop.empty()) {
                if (droppedParams.count(def.name) != 0) {
                    result.declined = "two functions of one name take a merged image";
                    return result;
                }
                droppedParams[def.name] = drop;
            }
        }
        if (!applyEdits(text, std::move(edits))) {
            result.declined = "two edits of the text overlap";
            return result;
        }
    }
    for (const auto& entryOfMap : droppedParams) {
        const std::string& name = entryOfMap.first;
        const std::vector<std::size_t>& drop = entryOfMap.second;
        std::vector<Edit> edits;
        for (std::size_t use : identifierUses(text, name, 0, text.size())) {
            const std::size_t open = skipSpaces(text, use + name.size(), text.size());
            if (open >= text.size() || text[open] != '(') {
                continue;
            }
            const std::size_t close = matchingParen(text, open);
            if (close == npos) {
                result.declined = "an unbalanced call";
                return result;
            }
            const std::size_t after = skipSpaces(text, close + 1, text.size());
            if (after < text.size() && text[after] == '{') {
                continue;  // the definition itself
            }
            const std::vector<Span> args = splitList(text, open + 1, close, false);
            for (std::size_t index : drop) {
                if (index >= args.size()) {
                    result.declined = "a call passes fewer arguments than its function takes";
                    return result;
                }
                const std::string arg =
                    text.substr(args[index].begin, args[index].end - args[index].begin);
                if (std::find(keptNames.begin(), keptNames.end(), arg) == keptNames.end()) {
                    result.declined = "a call passes another value for a merged image";
                    return result;
                }
            }
            edits.push_back(Edit{open + 1, close - open - 1, listWithout(text, args, drop)});
        }
        if (!applyEdits(text, std::move(edits))) {
            result.declined = "two edits of the text overlap";
            return result;
        }
    }

    // 4. A store through the kept image is followed by its fence, so that a
    //    later load through it sees the store (Metal orders the two only by
    //    the texture's fence: a read_write texture's fence makes the thread's
    //    earlier writes visible to its later reads of that texture).
    for (const std::string& kept : keptNames) {
        std::vector<Edit> edits;
        for (std::size_t use : identifierUses(text, kept, 0, text.size())) {
            std::size_t at = skipSpaces(text, use + kept.size(), text.size());
            if (at >= text.size() || text[at] != '.' ||
                text.compare(at + 1, 6, "write(") != 0) {
                continue;
            }
            const std::size_t open = at + 6;
            const std::size_t close = matchingParen(text, open);
            if (close == npos) {
                result.declined = "an unbalanced store";
                return result;
            }
            const std::size_t semicolon = skipSpaces(text, close + 1, text.size());
            if (semicolon >= text.size() || text[semicolon] != ';') {
                result.declined = "a store that is not a statement of its own";
                return result;
            }
            edits.push_back(Edit{semicolon + 1, 0, " " + kept + ".fence();"});
        }
        if (!applyEdits(text, std::move(edits))) {
            result.declined = "two edits of the text overlap";
            return result;
        }
    }

    result.mergedArguments = static_cast<std::uint32_t>(dropped.size());
    result.msl = std::move(text);
    return result;
}

}  // namespace appgl
