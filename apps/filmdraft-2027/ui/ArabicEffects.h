// The Arabic of the effects, kept beside the interface's own table (Arabic.cpp), which looks here last.
#pragma once
#include <span>
#include <string_view>

namespace fd {

struct ArabicPair {
    std::string_view en, ar;
};
std::span<const ArabicPair> arabicOfEffects();

}  // namespace fd
