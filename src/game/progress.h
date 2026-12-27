#pragma once

#include "core/binary_reader.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tim {

// What the player keeps from one session to the next, and what the passwords of the
// original stand for.

// Lines of PASSWORD.TXT: the one of a puzzle is given when it is solved, and opens
// the next one.
class Passwords {
public:
    Passwords() = default;
    explicit Passwords(const Bytes& text);

    // Shown once `puzzle` is solved, empty when there is none.
    std::string after(int puzzle) const;
    // 1DFF:4AE0. The puzzle opened by a password, with or without a score code.
    std::optional<int> puzzle(std::string_view password) const;

private:
    std::vector<std::string> lines_;
};

// 1000:2809. The password followed by the score, so that it can be typed again.
std::string with_score(std::string_view password, std::uint32_t score);
// 1000:2900. Zero without a score code, nothing when the code is wrong.
std::optional<std::uint32_t> score_of(std::string_view password);

struct Progress {
    static constexpr int maximum_volume = 6;

    int unlocked = 1; // Highest puzzle that can be selected.
    int volume = maximum_volume;

    bool operator==(const Progress&) const = default;

    // TIM.CFG of the original (1DFF:4BB7, 1DFF:4BFD): two words. Nothing when it makes no sense.
    static std::optional<Progress> parse(const Bytes& data, int puzzles);
    Bytes serialize() const;
};

} // namespace tim
