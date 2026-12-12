// The link-time estimate of a vertex stage's work (VertexStageCost.h).

#include "VertexStageCost.h"

#include "ShaderInterpreter.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdlib>
#include <unordered_set>
#include <utility>
#include <vector>

namespace appgl {
namespace {

using interp::SpirvModule;
using interp::TypeInfo;
using interp::Value;

// The SPIR-V numbers read here (SPIR-V specification, section 3).
enum : std::uint32_t {
    kOpFunctionCall = 57,
    kOpVariable = 59,
    kOpLoad = 61,
    kOpStore = 62,
    kOpCopyMemory = 63,
    kOpAccessChain = 65,
    kOpInBoundsAccessChain = 66,
    kOpCompositeExtract = 81,
    kOpCopyObject = 83,
    kOpUConvert = 113,
    kOpSConvert = 114,
    kOpBitcast = 124,
    kOpSNegate = 126,
    kOpIAdd = 128,
    kOpISub = 130,
    kOpIMul = 132,
    kOpUDiv = 134,
    kOpSDiv = 135,
    kOpINotEqual = 171,
    kOpUGreaterThan = 172,
    kOpSGreaterThan = 173,
    kOpUGreaterThanEqual = 174,
    kOpSGreaterThanEqual = 175,
    kOpULessThan = 176,
    kOpSLessThan = 177,
    kOpULessThanEqual = 178,
    kOpSLessThanEqual = 179,
    kOpShiftRightLogical = 194,
    kOpShiftRightArithmetic = 195,
    kOpShiftLeftLogical = 196,
    kOpBitwiseOr = 197,
    kOpBitwiseXor = 198,
    kOpBitwiseAnd = 199,
    kOpLoopMerge = 246,
    kOpSelectionMerge = 247,
    kOpLabel = 248,
    kOpBranch = 249,
    kOpBranchConditional = 250,
    kOpSwitch = 251,
    kOpKill = 252,
    kOpReturn = 253,
    kOpReturnValue = 254,
    kOpUnreachable = 255,
    kOpTerminateInvocation = 4416,
    kStorageClassPrivate = 6,
    kStorageClassFunction = 7,
};

constexpr std::uint64_t kSaturated = kVertexStageCostSaturated;
// A loop whose start and bound come from two independent selections is
// counted over every pair of them, up to this many pairs.
constexpr std::size_t kMostPairs = 4096;
// Nesting deeper than this (loops in loops, calls in calls) is not read.
constexpr int kDeepest = 64;

std::uint64_t saturatingAdd(std::uint64_t a, std::uint64_t b) {
    return (a >= kSaturated || b >= kSaturated - a) ? kSaturated : a + b;
}

std::uint64_t saturatingMultiply(std::uint64_t a, std::uint64_t b) {
    if (a == 0 || b == 0) return 0;
    return a > kSaturated / b ? kSaturated : a * b;
}

// The values a 32-bit integer scalar or vector can take, one entry per
// selection. Values derived from one selection keep its group, so that two
// of them pair entry by entry; group 0 is one value that pairs with any.
struct Choices {
    bool known = false;
    std::uint32_t group = 0;
    std::vector<std::array<std::uint32_t, 4>> values;
};

Choices unknownChoices() { return Choices{}; }

Choices singleChoice(const std::array<std::uint32_t, 4>& v) {
    Choices c;
    c.known = true;
    c.values.push_back(v);
    return c;
}

struct Store {
    std::uint32_t value = 0;
    std::uint32_t function = 0;
    std::uint32_t block = 0;   // the label of the block holding the store; 0 for an initializer
};

struct Block {
    std::uint32_t label = 0;
    std::uint64_t instructions = 0;
    std::vector<std::uint32_t> successors;
    std::uint32_t loopMerge = 0;
    std::uint32_t loopContinue = 0;
    std::uint32_t selectionMerge = 0;
    std::uint32_t terminator = 0;
    std::size_t terminatorWord = 0;
    std::vector<std::uint32_t> callees;
};

// A loop of a function, read for the work every invocation does in it.
struct Loop {
    std::unordered_set<std::uint32_t> body;   // the header and every block reached before the merge
    std::uint32_t test = 0;        // the block that leaves the loop when its test fails
    std::uint32_t bodyEntry = 0;   // where an iteration that passes the test goes
    bool counted = false;          // the iterations below are certain
    std::uint64_t iterations = 0;  // the fewest iterations of any selection
};

struct FunctionShape {
    std::vector<Block> blocks;
    std::unordered_map<std::uint32_t, std::size_t> byLabel;
    std::unordered_map<std::uint32_t, Loop> loops;   // by header label

    const Block* block(std::uint32_t label) const {
        auto b = byLabel.find(label);
        return b == byLabel.end() ? nullptr : &blocks[b->second];
    }
};

bool endsInvocation(std::uint32_t terminator) {
    return terminator == kOpReturn || terminator == kOpReturnValue || terminator == kOpKill ||
           terminator == kOpUnreachable || terminator == kOpTerminateInvocation;
}

class Estimator {
public:
    explicit Estimator(const SpirvModule& module) : m_(module) {}

    VertexStageCost run() {
        VertexStageCost cost;
        index();
        cost.parsed = m_.functions.count(m_.entryPoint) != 0;
        if (!cost.parsed) return cost;
        cost.instructions = functionCost(m_.entryPoint, 0);
        cost.loops = loops_;
        cost.countedLoops = countedLoops_;
        cost.mostIterations = mostIterations_;
        return cost;
    }

private:
    const SpirvModule& m_;
    // The defining instruction (its word index) of the results read here.
    std::unordered_map<std::uint32_t, std::size_t> definition_;
    // The stores of a whole variable, and the variables written in part
    // (through an access chain or a copy) or handed to a call.
    std::unordered_map<std::uint32_t, std::vector<Store>> stores_;
    std::unordered_set<std::uint32_t> writtenInPart_;
    // The blocks inside a loop, per function.
    std::unordered_map<std::uint32_t, std::unordered_set<std::uint32_t>> loopBlocks_;
    std::unordered_map<std::uint32_t, Choices> memo_;
    std::unordered_set<std::uint32_t> evaluating_;
    std::unordered_map<std::uint32_t, std::uint64_t> functionCosts_;
    std::unordered_set<std::uint32_t> costing_;
    std::uint32_t nextGroup_ = 0x80000000u;
    std::uint32_t loops_ = 0;
    std::uint32_t countedLoops_ = 0;
    std::uint64_t mostIterations_ = 0;

    std::uint32_t opcodeAt(std::size_t at) const { return m_.words[at] & 0xFFFFu; }
    std::uint32_t wordCountAt(std::size_t at) const { return m_.words[at] >> 16; }
    const std::uint32_t* operandsAt(std::size_t at) const { return m_.words.data() + at + 1; }

    bool isIntegerType(std::uint32_t typeId) const {
        auto t = m_.types.find(typeId);
        if (t == m_.types.end()) return false;
        if (t->second.kind == TypeInfo::Kind::Int || t->second.kind == TypeInfo::Kind::UInt) {
            return t->second.elementScalarWidth == 4;
        }
        if (t->second.kind == TypeInfo::Kind::Vec2 || t->second.kind == TypeInfo::Kind::Vec3 ||
            t->second.kind == TypeInfo::Kind::Vec4) {
            return isIntegerType(t->second.componentType);
        }
        return false;
    }

    // The variable an access chain (or a chain of them) starts from.
    std::uint32_t rootVariable(std::uint32_t pointer) const {
        for (int depth = 0; depth < kDeepest; ++depth) {
            auto d = definition_.find(pointer);
            if (d == definition_.end()) return 0;
            const std::uint32_t op = opcodeAt(d->second);
            if (op == kOpVariable) return pointer;
            if (op != kOpAccessChain && op != kOpInBoundsAccessChain) return 0;
            pointer = operandsAt(d->second)[2];
        }
        return 0;
    }

    void index() {
        // Module-scope variables with an initializer.
        std::size_t at = 5;
        while (at < m_.words.size()) {
            const std::uint32_t wc = wordCountAt(at);
            if (wc == 0 || at + wc > m_.words.size()) break;
            if (opcodeAt(at) == kOpVariable && wc >= 4) {
                const std::uint32_t* w = operandsAt(at);
                definition_[w[1]] = at;
                if (wc >= 5) stores_[w[1]].push_back({w[3], 0, 0});
            }
            at += wc;
        }
        struct PendingStore {
            std::uint32_t pointer, value, function, block;
        };
        std::vector<PendingStore> pending;
        std::vector<std::uint32_t> writtenElsewhere;
        for (const auto& [functionId, info] : m_.functions) {
            std::uint32_t block = 0;
            std::size_t i = info.bodyStart;
            while (i < info.bodyEnd && i < m_.words.size()) {
                const std::uint32_t wc = wordCountAt(i);
                if (wc == 0 || i + wc > m_.words.size()) break;
                const std::uint32_t op = opcodeAt(i);
                const std::uint32_t* w = operandsAt(i);
                switch (op) {
                    case kOpLabel:
                        if (wc >= 2) block = w[0];
                        break;
                    case kOpVariable:
                        if (wc >= 4) {
                            definition_[w[1]] = i;
                            if (wc >= 5) pending.push_back({w[1], w[3], functionId, block});
                        }
                        break;
                    case kOpStore:
                        if (wc >= 3) pending.push_back({w[0], w[1], functionId, block});
                        break;
                    case kOpCopyMemory:
                        if (wc >= 3) writtenElsewhere.push_back(w[0]);
                        break;
                    case kOpFunctionCall:
                        for (std::uint32_t k = 3; k + 1 < wc; ++k) writtenElsewhere.push_back(w[k]);
                        break;
                    case kOpLoad:
                    case kOpAccessChain:
                    case kOpInBoundsAccessChain:
                    case kOpCompositeExtract:
                    case kOpCopyObject:
                    case kOpUConvert:
                    case kOpSConvert:
                    case kOpBitcast:
                    case kOpSNegate:
                    case kOpIAdd:
                    case kOpISub:
                    case kOpIMul:
                    case kOpUDiv:
                    case kOpSDiv:
                    case kOpShiftRightLogical:
                    case kOpShiftRightArithmetic:
                    case kOpShiftLeftLogical:
                    case kOpBitwiseOr:
                    case kOpBitwiseXor:
                    case kOpBitwiseAnd:
                    case kOpINotEqual:
                    case kOpUGreaterThan:
                    case kOpSGreaterThan:
                    case kOpUGreaterThanEqual:
                    case kOpSGreaterThanEqual:
                    case kOpULessThan:
                    case kOpSLessThan:
                    case kOpULessThanEqual:
                    case kOpSLessThanEqual:
                        if (wc >= 4) definition_[w[1]] = i;
                        break;
                    default:
                        break;
                }
                i += wc;
            }
        }
        for (const PendingStore& s : pending) {
            auto d = definition_.find(s.pointer);
            if (d != definition_.end() && opcodeAt(d->second) == kOpVariable) {
                stores_[s.pointer].push_back({s.value, s.function, s.block});
            } else if (const std::uint32_t root = rootVariable(s.pointer)) {
                writtenInPart_.insert(root);
            }
        }
        for (const std::uint32_t pointer : writtenElsewhere) {
            if (const std::uint32_t root = rootVariable(pointer)) writtenInPart_.insert(root);
        }
    }

    bool storeInsideLoop(const Store& s) const {
        if (s.block == 0) return false;
        auto f = loopBlocks_.find(s.function);
        return f != loopBlocks_.end() && f->second.count(s.block) != 0;
    }

    Choices constantChoices(std::uint32_t id) const {
        auto c = m_.constants.find(id);
        if (c == m_.constants.end()) return unknownChoices();
        const Value& v = c->second;
        if (v.has64 || !v.isIntKind()) return unknownChoices();
        std::array<std::uint32_t, 4> components{0, 0, 0, 0};
        for (int k = 0; k < v.componentCount() && k < 4; ++k) {
            components[static_cast<std::size_t>(k)] = static_cast<std::uint32_t>(v.i[static_cast<std::size_t>(k)]);
        }
        return singleChoice(components);
    }

    Choices unionOf(const std::vector<Choices>& parts) {
        if (parts.empty()) return unknownChoices();
        if (parts.size() == 1) return parts.front();
        Choices out;
        out.known = true;
        out.group = nextGroup_++;
        for (const Choices& p : parts) {
            if (!p.known) return unknownChoices();
            out.values.insert(out.values.end(), p.values.begin(), p.values.end());
        }
        if (out.values.size() > kMostPairs) return unknownChoices();
        return out;
    }

    // A variable of module scope (not of one function).
    bool moduleScope(std::uint32_t var) const {
        auto d = definition_.find(var);
        return d == definition_.end() || operandsAt(d->second)[2] != kStorageClassFunction;
    }

    // The value of a whole variable: every store to it, none of them made
    // inside a loop. A variable of module scope counts by its initializer
    // alone, and not at all when code writes it.
    Choices variableValue(std::uint32_t var, int depth) {
        if (writtenInPart_.count(var) != 0) return unknownChoices();
        auto s = stores_.find(var);
        if (s == stores_.end() || s->second.empty()) return unknownChoices();
        const bool global = moduleScope(var);
        std::vector<Choices> parts;
        for (const Store& store : s->second) {
            if ((global && store.function != 0) || storeInsideLoop(store)) return unknownChoices();
            parts.push_back(valueOf(store.value, depth + 1));
        }
        return unionOf(parts);
    }

    // The constant elements of an array variable written whole, from one
    // piece of constant data, outside every loop.
    bool constantArrayElements(std::uint32_t var, std::vector<std::uint32_t>& elements) {
        if (writtenInPart_.count(var) != 0) return false;
        auto s = stores_.find(var);
        if (s == stores_.end() || s->second.empty()) return false;
        const bool global = moduleScope(var);
        std::uint32_t source = 0;
        for (const Store& store : s->second) {
            if ((global && store.function != 0) || storeInsideLoop(store)) return false;
            if (source != 0 && store.value != source) return false;
            source = store.value;
        }
        auto composite = m_.constantComposites.find(source);
        if (composite == m_.constantComposites.end()) return false;
        auto type = m_.types.find(composite->second.typeId);
        if (type == m_.types.end() || type->second.kind != TypeInfo::Kind::Array) return false;
        elements = composite->second.constituents;
        return !elements.empty();
    }

    static Choices projectComponent(const Choices& in, std::uint32_t component) {
        if (!in.known || component >= 4) return unknownChoices();
        Choices out;
        out.known = true;
        out.group = in.group;
        out.values.reserve(in.values.size());
        for (const auto& v : in.values) out.values.push_back({v[component], 0, 0, 0});
        return out;
    }

    Choices loadValue(std::uint32_t pointer, int depth) {
        auto d = definition_.find(pointer);
        if (d == definition_.end()) return unknownChoices();
        const std::size_t at = d->second;
        const std::uint32_t* w = operandsAt(at);
        const std::uint32_t op = opcodeAt(at);
        if (op == kOpVariable) {
            if (w[2] != kStorageClassFunction && w[2] != kStorageClassPrivate) return unknownChoices();
            return variableValue(pointer, depth + 1);
        }
        if (op != kOpAccessChain && op != kOpInBoundsAccessChain) return unknownChoices();
        const std::uint32_t wc = wordCountAt(at);
        if (wc < 5 || wc > 6) return unknownChoices();
        const std::uint32_t base = w[2];
        const std::uint32_t indexCount = wc - 4;
        auto baseDefinition = definition_.find(base);
        if (baseDefinition == definition_.end() || opcodeAt(baseDefinition->second) != kOpVariable) {
            return unknownChoices();
        }
        const std::uint32_t storage = operandsAt(baseDefinition->second)[2];
        if (storage != kStorageClassFunction && storage != kStorageClassPrivate) return unknownChoices();
        std::vector<std::uint32_t> elements;
        if (constantArrayElements(base, elements)) {
            // An element by a constant or a dynamic index, then at most a
            // constant component of it.
            Choices index = valueOf(w[3], depth + 1);
            std::vector<std::uint32_t> selected;
            if (index.known && index.group == 0 && index.values.size() == 1) {
                const std::uint32_t k = index.values[0][0];
                if (k >= elements.size()) return unknownChoices();
                selected.push_back(elements[k]);
            } else {
                selected = elements;
            }
            if (selected.size() > kMostPairs) return unknownChoices();
            Choices out;
            out.known = true;
            out.group = selected.size() == 1 ? 0u : nextGroup_++;
            for (const std::uint32_t element : selected) {
                Choices e = constantChoices(element);
                if (!e.known) return unknownChoices();
                out.values.push_back(e.values[0]);
            }
            if (indexCount == 2) {
                Choices component = valueOf(w[4], depth + 1);
                if (!component.known || component.group != 0 || component.values.size() != 1) return unknownChoices();
                return projectComponent(out, component.values[0][0]);
            }
            return out;
        }
        if (indexCount != 1) return unknownChoices();
        Choices component = valueOf(w[3], depth + 1);
        if (!component.known || component.group != 0 || component.values.size() != 1) return unknownChoices();
        return projectComponent(variableValue(base, depth + 1), component.values[0][0]);
    }

    Choices combine(std::uint32_t op, const Choices& a, const Choices& b) {
        if (!a.known || !b.known) return unknownChoices();
        std::uint32_t group = 0;
        std::size_t count = 0;
        if (a.group != 0 && b.group != 0) {
            if (a.group != b.group || a.values.size() != b.values.size()) return unknownChoices();
            group = a.group;
            count = a.values.size();
        } else if (a.group != 0) {
            if (b.values.size() != 1) return unknownChoices();
            group = a.group;
            count = a.values.size();
        } else if (b.group != 0) {
            if (a.values.size() != 1) return unknownChoices();
            group = b.group;
            count = b.values.size();
        } else {
            if (a.values.size() != 1 || b.values.size() != 1) return unknownChoices();
            count = 1;
        }
        Choices out;
        out.known = true;
        out.group = group;
        out.values.resize(count);
        for (std::size_t n = 0; n < count; ++n) {
            const auto& x = a.values[a.values.size() == 1 ? 0 : n];
            const auto& y = b.values[b.values.size() == 1 ? 0 : n];
            for (std::size_t k = 0; k < 4; ++k) {
                const std::uint32_t p = x[k], q = y[k];
                std::uint32_t r = 0;
                switch (op) {
                    case kOpIAdd: r = p + q; break;
                    case kOpISub: r = p - q; break;
                    case kOpIMul: r = p * q; break;
                    case kOpUDiv:
                        if (q == 0) return unknownChoices();
                        r = p / q;
                        break;
                    case kOpSDiv: {
                        const std::int32_t sp = static_cast<std::int32_t>(p);
                        const std::int32_t sq = static_cast<std::int32_t>(q);
                        if (sq == 0 || (sp == INT32_MIN && sq == -1)) return unknownChoices();
                        r = static_cast<std::uint32_t>(sp / sq);
                        break;
                    }
                    case kOpShiftLeftLogical:
                        if (q >= 32) return unknownChoices();
                        r = p << q;
                        break;
                    case kOpShiftRightLogical:
                        if (q >= 32) return unknownChoices();
                        r = p >> q;
                        break;
                    case kOpShiftRightArithmetic:
                        if (q >= 32) return unknownChoices();
                        r = static_cast<std::uint32_t>(static_cast<std::int32_t>(p) >> q);
                        break;
                    case kOpBitwiseOr: r = p | q; break;
                    case kOpBitwiseXor: r = p ^ q; break;
                    case kOpBitwiseAnd: r = p & q; break;
                    default: return unknownChoices();
                }
                out.values[n][k] = r;
            }
        }
        return out;
    }

    Choices valueOf(std::uint32_t id, int depth) {
        if (m_.constants.count(id) != 0) return constantChoices(id);
        auto memo = memo_.find(id);
        if (memo != memo_.end()) return memo->second;
        // Too deep a chain is not read (and not remembered as unknown).
        if (depth > kDeepest) return unknownChoices();
        if (evaluating_.count(id) != 0) return unknownChoices();
        auto d = definition_.find(id);
        if (d == definition_.end()) return unknownChoices();
        evaluating_.insert(id);
        const std::size_t at = d->second;
        const std::uint32_t* w = operandsAt(at);
        const std::uint32_t wc = wordCountAt(at);
        Choices out;
        switch (opcodeAt(at)) {
            case kOpLoad:
                if (isIntegerType(w[0])) out = loadValue(w[2], depth + 1);
                break;
            case kOpCompositeExtract:
                if (wc == 5 && isIntegerType(w[0])) out = projectComponent(valueOf(w[2], depth + 1), w[3]);
                break;
            case kOpCopyObject:
            case kOpBitcast:
            case kOpUConvert:
            case kOpSConvert:
                // Between two 32-bit integer types the bits are kept.
                if (isIntegerType(w[0])) out = valueOf(w[2], depth + 1);
                break;
            case kOpSNegate:
                if (isIntegerType(w[0])) out = combine(kOpISub, singleChoice({0, 0, 0, 0}), valueOf(w[2], depth + 1));
                break;
            case kOpIAdd:
            case kOpISub:
            case kOpIMul:
            case kOpUDiv:
            case kOpSDiv:
            case kOpShiftRightLogical:
            case kOpShiftRightArithmetic:
            case kOpShiftLeftLogical:
            case kOpBitwiseOr:
            case kOpBitwiseXor:
            case kOpBitwiseAnd:
                if (wc == 5 && isIntegerType(w[0])) out = combine(opcodeAt(at), valueOf(w[2], depth + 1), valueOf(w[3], depth + 1));
                break;
            default:
                break;
        }
        evaluating_.erase(id);
        memo_[id] = out;
        return out;
    }

    // The loop variable's step: the variable's one store inside the loop
    // writes its own value plus or minus a constant. The stores outside the
    // loop give its starts.
    bool inductionStep(std::uint32_t var, const std::unordered_set<std::uint32_t>& body,
                       std::uint32_t function, std::int64_t& step, std::vector<Choices>& starts) {
        if (writtenInPart_.count(var) != 0) return false;
        auto s = stores_.find(var);
        if (s == stores_.end()) return false;
        int inside = 0;
        for (const Store& store : s->second) {
            const bool inBody = store.function == function && store.block != 0 && body.count(store.block) != 0;
            if (!inBody) {
                starts.push_back(valueOf(store.value, 0));
                continue;
            }
            if (++inside > 1) return false;
            auto d = definition_.find(store.value);
            if (d == definition_.end() || wordCountAt(d->second) != 5) return false;
            const std::uint32_t op = opcodeAt(d->second);
            if (op != kOpIAdd && op != kOpISub) return false;
            const std::uint32_t* w = operandsAt(d->second);
            auto isLoadOfVar = [&](std::uint32_t id) {
                auto l = definition_.find(id);
                return l != definition_.end() && opcodeAt(l->second) == kOpLoad &&
                       operandsAt(l->second)[2] == var;
            };
            std::uint32_t constantId = 0;
            if (isLoadOfVar(w[2])) {
                constantId = w[3];
            } else if (op == kOpIAdd && isLoadOfVar(w[3])) {
                constantId = w[2];
            } else {
                return false;
            }
            Choices c = constantChoices(constantId);
            if (!c.known) return false;
            const std::int64_t magnitude = static_cast<std::int32_t>(c.values[0][0]);
            step = op == kOpIAdd ? magnitude : -magnitude;
        }
        return inside == 1 && !starts.empty();
    }

    // Iterations of a loop that runs while (i <relation> bound), i starting
    // at `start` and stepping by `step`; false when the loop may not end.
    static bool iterationsFor(std::uint32_t relation, bool isSigned, std::uint32_t start,
                              std::uint32_t bound, std::int64_t step, std::uint64_t& iterations) {
        const std::int64_t s = isSigned ? static_cast<std::int32_t>(start)
                                        : static_cast<std::int64_t>(start);
        const std::int64_t b = isSigned ? static_cast<std::int32_t>(bound)
                                        : static_cast<std::int64_t>(bound);
        const std::int64_t most = isSigned ? INT32_MAX : static_cast<std::int64_t>(UINT32_MAX);
        const std::int64_t least = isSigned ? INT32_MIN : 0;
        switch (relation) {
            case kOpULessThan:
                if (step <= 0) return false;
                iterations = b > s ? static_cast<std::uint64_t>((b - s + step - 1) / step) : 0;
                return true;
            case kOpULessThanEqual:
                if (step <= 0 || b >= most) return false;
                iterations = b >= s ? static_cast<std::uint64_t>((b - s) / step + 1) : 0;
                return true;
            case kOpUGreaterThan:
                if (step >= 0) return false;
                iterations = s > b ? static_cast<std::uint64_t>((s - b - step - 1) / -step) : 0;
                return true;
            case kOpUGreaterThanEqual:
                if (step >= 0 || b <= least) return false;
                iterations = s >= b ? static_cast<std::uint64_t>((s - b) / -step + 1) : 0;
                return true;
            case kOpINotEqual: {
                if (step == 0) return false;
                const std::uint64_t distance = step > 0
                    ? static_cast<std::uint32_t>(bound - start)
                    : static_cast<std::uint32_t>(start - bound);
                const std::uint64_t stride = static_cast<std::uint64_t>(step > 0 ? step : -step);
                if (distance % stride != 0) return false;
                iterations = distance / stride;
                return true;
            }
            default:
                return false;
        }
    }

    // The iterations every invocation makes of a loop whose test block's
    // condition compares the loop variable with its bound: the fewest over
    // the selections of the start and the bound. False when they cannot be
    // read.
    bool loopIterations(const Block& test, std::uint32_t merge, const std::unordered_set<std::uint32_t>& body,
                        std::uint32_t function, std::uint64_t& iterations) {
        const std::uint32_t* t = operandsAt(test.terminatorWord);
        const bool continueWhenTrue = test.successors[1] == merge;
        auto condition = definition_.find(t[0]);
        if (condition == definition_.end() || wordCountAt(condition->second) != 5) return false;
        std::uint32_t relation = opcodeAt(condition->second);
        const std::uint32_t* c = operandsAt(condition->second);
        const std::uint32_t left = c[2], right = c[3];
        bool isSigned = false;
        switch (relation) {
            case kOpSLessThan: relation = kOpULessThan; isSigned = true; break;
            case kOpSLessThanEqual: relation = kOpULessThanEqual; isSigned = true; break;
            case kOpSGreaterThan: relation = kOpUGreaterThan; isSigned = true; break;
            case kOpSGreaterThanEqual: relation = kOpUGreaterThanEqual; isSigned = true; break;
            case kOpULessThan: case kOpULessThanEqual: case kOpUGreaterThan:
            case kOpUGreaterThanEqual: case kOpINotEqual:
                break;
            default:
                return false;
        }
        if (!continueWhenTrue) {
            switch (relation) {
                case kOpULessThan: relation = kOpUGreaterThanEqual; break;
                case kOpULessThanEqual: relation = kOpUGreaterThan; break;
                case kOpUGreaterThan: relation = kOpULessThanEqual; break;
                case kOpUGreaterThanEqual: relation = kOpULessThan; break;
                default: return false;   // it loops while two values are equal
            }
        }
        auto loadedVariable = [&](std::uint32_t id) -> std::uint32_t {
            auto l = definition_.find(id);
            if (l == definition_.end() || opcodeAt(l->second) != kOpLoad) return 0;
            const std::uint32_t var = operandsAt(l->second)[2];
            auto v = definition_.find(var);
            if (v == definition_.end() || opcodeAt(v->second) != kOpVariable) return 0;
            return operandsAt(v->second)[2] == kStorageClassFunction ? var : 0;
        };
        std::uint32_t var = loadedVariable(left);
        std::uint32_t boundId = right;
        if (var == 0) {
            var = loadedVariable(right);
            boundId = left;
            switch (relation) {   // bound R i, read as i R' bound
                case kOpULessThan: relation = kOpUGreaterThan; break;
                case kOpULessThanEqual: relation = kOpUGreaterThanEqual; break;
                case kOpUGreaterThan: relation = kOpULessThan; break;
                case kOpUGreaterThanEqual: relation = kOpULessThanEqual; break;
                default: break;
            }
        }
        if (var == 0) return false;
        std::int64_t step = 0;
        std::vector<Choices> startParts;
        if (!inductionStep(var, body, function, step, startParts)) return false;
        const Choices start = unionOf(startParts);
        const Choices bound = valueOf(boundId, 0);
        if (!start.known || !bound.known) return false;
        // Pair the starts and the bounds: entry by entry when one selection
        // made both, every pair otherwise.
        std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
        if (start.group != 0 && start.group == bound.group) {
            if (start.values.size() != bound.values.size()) return false;
            for (std::size_t n = 0; n < start.values.size(); ++n) {
                pairs.emplace_back(start.values[n][0], bound.values[n][0]);
            }
        } else {
            if (start.values.size() * bound.values.size() > kMostPairs) return false;
            for (const auto& s : start.values) {
                for (const auto& b : bound.values) pairs.emplace_back(s[0], b[0]);
            }
        }
        if (pairs.empty()) return false;
        std::uint64_t fewest = UINT64_MAX;
        for (const auto& [s, b] : pairs) {
            std::uint64_t n = 0;
            if (!iterationsFor(relation, isSigned, s, b, step, n)) return false;
            fewest = std::min(fewest, n);
        }
        iterations = fewest;
        return true;
    }

    // Reads a function's blocks and its loops.
    FunctionShape shapeOf(std::uint32_t functionId) {
        FunctionShape shape;
        auto fn = m_.functions.find(functionId);
        if (fn == m_.functions.end()) return shape;
        std::size_t i = fn->second.bodyStart;
        while (i < fn->second.bodyEnd && i < m_.words.size()) {
            const std::uint32_t wc = wordCountAt(i);
            if (wc == 0 || i + wc > m_.words.size()) break;
            const std::uint32_t op = opcodeAt(i);
            const std::uint32_t* w = operandsAt(i);
            if (op == kOpLabel && wc >= 2) {
                shape.byLabel[w[0]] = shape.blocks.size();
                shape.blocks.push_back(Block{});
                shape.blocks.back().label = w[0];
            }
            if (!shape.blocks.empty()) {
                Block& b = shape.blocks.back();
                ++b.instructions;
                switch (op) {
                    case kOpLoopMerge:
                        if (wc >= 3) {
                            b.loopMerge = w[0];
                            b.loopContinue = w[1];
                        }
                        break;
                    case kOpSelectionMerge:
                        if (wc >= 2) b.selectionMerge = w[0];
                        break;
                    case kOpFunctionCall:
                        if (wc >= 4) b.callees.push_back(w[2]);
                        break;
                    case kOpBranch:
                        b.terminator = op;
                        b.terminatorWord = i;
                        if (wc >= 2) b.successors = {w[0]};
                        break;
                    case kOpBranchConditional:
                        b.terminator = op;
                        b.terminatorWord = i;
                        if (wc >= 4) b.successors = {w[1], w[2]};
                        break;
                    case kOpSwitch:
                        b.terminator = op;
                        b.terminatorWord = i;
                        if (wc >= 3) b.successors.push_back(w[1]);
                        for (std::uint32_t k = 3; k + 1 < wc; k += 2) b.successors.push_back(w[k + 1]);
                        break;
                    case kOpKill:
                    case kOpReturn:
                    case kOpReturnValue:
                    case kOpUnreachable:
                    case kOpTerminateInvocation:
                        b.terminator = op;
                        b.terminatorWord = i;
                        break;
                    default:
                        break;
                }
            }
            i += wc;
        }
        // A loop's blocks: its header and those reached from it without
        // passing its merge block or coming back to it.
        auto& inLoop = loopBlocks_[functionId];
        for (const Block& header : shape.blocks) {
            if (header.loopMerge == 0) continue;
            Loop loop;
            loop.body.insert(header.label);
            std::vector<std::uint32_t> work(header.successors.begin(), header.successors.end());
            while (!work.empty()) {
                const std::uint32_t label = work.back();
                work.pop_back();
                if (label == header.loopMerge || label == header.label) continue;
                if (!loop.body.insert(label).second) continue;
                if (const Block* b = shape.block(label)) {
                    work.insert(work.end(), b->successors.begin(), b->successors.end());
                }
            }
            inLoop.insert(loop.body.begin(), loop.body.end());
            shape.loops.emplace(header.label, std::move(loop));
        }
        for (auto& [headerLabel, loop] : shape.loops) {
            ++loops_;
            const Block& header = *shape.block(headerLabel);
            // The test: in the header, or in the one block the header
            // branches to; the iteration goes on to the test's other target.
            const Block* test = &header;
            if (header.terminator == kOpBranch && header.successors.size() == 1) {
                test = shape.block(header.successors[0]);
            }
            if (test == nullptr || test->terminator != kOpBranchConditional || test->successors.size() != 2 ||
                (test->successors[0] == header.loopMerge) == (test->successors[1] == header.loopMerge)) {
                continue;
            }
            loop.test = test->label;
            loop.bodyEntry = test->successors[0] == header.loopMerge ? test->successors[1] : test->successors[0];
            // A loop that another block leaves early (a break or a return)
            // has no certain count.
            bool leavesEarly = false;
            for (const std::uint32_t label : loop.body) {
                const Block* b = shape.block(label);
                if (b == nullptr || endsInvocation(b->terminator)) { leavesEarly = true; break; }
                if (label == loop.test) continue;
                for (const std::uint32_t next : b->successors) {
                    if (next == header.loopMerge) leavesEarly = true;
                }
            }
            if (leavesEarly) continue;
            std::uint64_t iterations = 0;
            if (loopIterations(*test, header.loopMerge, loop.body, functionId, iterations)) {
                loop.counted = true;
                loop.iterations = iterations;
                ++countedLoops_;
                mostIterations_ = std::max(mostIterations_, iterations);
            }
        }
        return shape;
    }

    // True when the construct a selection header opens can leave it other
    // than through its merge block: a block that ends the invocation, or a
    // branch to `stop` or to one of `exits`.
    bool constructLeaves(const FunctionShape& shape, const Block& header, std::uint32_t stop,
                         const std::vector<std::uint32_t>& exits) const {
        std::unordered_set<std::uint32_t> seen;
        std::vector<std::uint32_t> work(header.successors.begin(), header.successors.end());
        while (!work.empty()) {
            const std::uint32_t label = work.back();
            work.pop_back();
            if (label == header.selectionMerge) continue;
            if (label == stop || std::find(exits.begin(), exits.end(), label) != exits.end()) return true;
            if (!seen.insert(label).second) continue;
            const Block* b = shape.block(label);
            if (b == nullptr || endsInvocation(b->terminator)) return true;
            work.insert(work.end(), b->successors.begin(), b->successors.end());
        }
        return false;
    }

    std::uint64_t blockCost(const Block& b, int depth) {
        std::uint64_t total = b.instructions;
        for (const std::uint32_t callee : b.callees) total = saturatingAdd(total, functionCost(callee, depth + 1));
        return total;
    }

    // The instructions every invocation executes from block `from` up to
    // block `stop` (0: the end of the function): the blocks on the one path
    // that a structured function takes whatever its branches decide,
    // selection constructs passed through to their merge blocks, each loop
    // counted for its certain iterations. The walk stops where the rest is
    // not certain: a construct that can leave early, or a branch that is not
    // structured.
    std::uint64_t walk(const FunctionShape& shape, std::uint32_t from, std::uint32_t stop,
                       const std::vector<std::uint32_t>& exits, int depth) {
        if (depth > kDeepest) return 0;
        std::uint64_t total = 0;
        std::uint32_t label = from;
        std::size_t steps = 0;
        while (label != stop) {
            if (++steps > shape.blocks.size() + 1) break;
            if (std::find(exits.begin(), exits.end(), label) != exits.end()) break;
            const Block* b = shape.block(label);
            if (b == nullptr) break;
            if (b->loopMerge != 0) {
                total = saturatingAdd(total, loopCost(shape, *b, depth + 1));
                label = b->loopMerge;
                continue;
            }
            total = saturatingAdd(total, blockCost(*b, depth));
            if (b->selectionMerge != 0) {
                if (constructLeaves(shape, *b, stop, exits)) break;
                label = b->selectionMerge;
                continue;
            }
            if (b->terminator == kOpBranch && b->successors.size() == 1) {
                label = b->successors[0];
                continue;
            }
            break;   // the end of the function, or a branch the walk does not follow
        }
        return total;
    }

    // A loop on the walk: its header and test once more than its certain
    // iterations, and each iteration's certain blocks up to the continue
    // target and from there back to the header.
    std::uint64_t loopCost(const FunctionShape& shape, const Block& header, int depth) {
        auto l = shape.loops.find(header.label);
        std::uint64_t head = blockCost(header, depth);
        if (l == shape.loops.end()) return head;
        const Loop& loop = l->second;
        if (loop.test != 0 && loop.test != header.label) {
            if (const Block* test = shape.block(loop.test)) head = saturatingAdd(head, blockCost(*test, depth));
        }
        if (!loop.counted || loop.iterations == 0) return head;
        const std::vector<std::uint32_t> bodyExits{header.loopMerge, header.label};
        std::uint64_t perIteration = walk(shape, loop.bodyEntry, header.loopContinue, bodyExits, depth + 1);
        const std::vector<std::uint32_t> continueExits{header.loopMerge};
        perIteration = saturatingAdd(perIteration,
                                     walk(shape, header.loopContinue, header.label, continueExits, depth + 1));
        return saturatingAdd(saturatingMultiply(head, saturatingAdd(loop.iterations, 1)),
                             saturatingMultiply(perIteration, loop.iterations));
    }

    std::uint64_t functionCost(std::uint32_t functionId, int depth) {
        auto known = functionCosts_.find(functionId);
        if (known != functionCosts_.end()) return known->second;
        if (depth > kDeepest || costing_.count(functionId) != 0) return 0;
        auto fn = m_.functions.find(functionId);
        if (fn == m_.functions.end()) return 0;
        costing_.insert(functionId);
        const FunctionShape shape = shapeOf(functionId);
        const std::uint64_t total = shape.blocks.empty()
            ? 0 : walk(shape, shape.blocks.front().label, 0, {}, depth);
        costing_.erase(functionId);
        functionCosts_[functionId] = total;
        return total;
    }
};

}  // namespace

VertexStageCost estimateVertexStageCost(
    const std::uint32_t* words, std::size_t wordCount,
    const std::string* entryPointName,
    const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants) {
    VertexStageCost cost;
    if (words == nullptr || wordCount < 5) return cost;
    SpirvModule module;
    if (!module.parse(words, wordCount, entryPointName, specializationConstants)) return cost;
    return Estimator(module).run();
}

std::uint64_t vertexStageCpuThreshold() {
    static const std::uint64_t threshold = [] {
        const char* raw = std::getenv("APPGL_VERTEX_STAGE_CPU_THRESHOLD");
        if (raw == nullptr || *raw == '\0') return kVertexStageCpuThreshold;
        char* end = nullptr;
        const unsigned long long parsed = std::strtoull(raw, &end, 10);
        if (end == raw || *end != '\0') return kVertexStageCpuThreshold;
        return static_cast<std::uint64_t>(parsed);
    }();
    return threshold;
}

}  // namespace appgl
