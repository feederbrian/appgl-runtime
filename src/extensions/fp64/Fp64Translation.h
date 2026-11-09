#pragma once

#include <cstddef>
#include <cstdint>

namespace appgl::extensions::fp64 {

enum class HelperSubstrate {
    HandPortedInlineDoubleDouble,
};

struct TranslationHelperInfo {
    HelperSubstrate substrate = HelperSubstrate::HandPortedInlineDoubleDouble;
    bool vendorsThirdPartyCode = false;
    bool emitsMslDouble = false;
};

TranslationHelperInfo translationHelperInfo();
const char* mslHelperSource();
const char* mslProbeSource();

struct Df64TransportWords {
    // The two 32-bit words of an emulated double: its IEEE binary64 bit
    // pattern, as the shader's appgl_df64 holds it (uint2.x = low, uint2.y =
    // high) and as a double lies in memory on this little-endian target.
    std::uint32_t low = 0;   // bits 0..31
    std::uint32_t high = 0;  // bits 32..63: sign, exponent, top 20 fraction bits
};

Df64TransportWords encodeDoubleToDf64Transport(double value);
double decodeDf64TransportToDouble(Df64TransportWords words);
bool df64TransportRoundTripMatches(double value);
void encodeDoublesToDf64Transport(const double* values,
                                  std::size_t count,
                                  Df64TransportWords* outWords);

}  // namespace appgl::extensions::fp64
