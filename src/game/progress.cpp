#include "progress.h"

#include <algorithm>
#include <cstdlib>

namespace tim {
namespace {

constexpr int score_digits = 5;
constexpr unsigned check_base = 34; // Digits, then letters up to X.

char digit(unsigned value) {
    return static_cast<char>(value < 10 ? '0' + value : 'A' + value - 10);
}

// Zeros and the letter O look alike.
char written(char c) {
    return c == '0' ? 'Z' : c == 'O' ? 'Y' : c;
}

char read_back(char c) {
    return c == 'Z' ? '0' : c == 'Y' ? 'O' : c;
}

// 1000:2A34. The original accepts any character; only results matter here.
std::uint32_t number(std::string_view text, unsigned base) {
    std::uint32_t result = 0;
    for (const char c : text) {
        const int value = c >= 'A' ? c - 'A' + 10 : c - '0';
        result = result * base + static_cast<std::uint32_t>(value);
    }
    return result;
}

std::uint32_t check_code(std::string_view password, std::uint32_t score) {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto c = i < password.size() ? static_cast<unsigned char>(password[i]) : 0u;
        result += c * score;
    }
    return result;
}

} // namespace

Passwords::Passwords(const Bytes& text) {
    std::string line;
    for (const auto byte : text) {
        if (byte == '\n') {
            if (line.empty()) {
                break;
            }
            lines_.push_back(ascii_upper(line));
            line.clear();
        } else if (byte > ' ') {
            line.push_back(static_cast<char>(byte));
        }
    }
    if (!line.empty()) {
        lines_.push_back(ascii_upper(line));
    }
}

std::string Passwords::after(int puzzle) const {
    const auto index = static_cast<std::size_t>(puzzle - 1);
    return puzzle >= 1 && index < lines_.size() ? lines_[index] : std::string{};
}

std::optional<int> Passwords::puzzle(std::string_view password) const {
    const auto word = ascii_upper(password.substr(0, password.find('-')));
    // The last one counts, as in the original.
    const auto found = std::find(lines_.rbegin(), lines_.rend(), word);
    if (word.empty() || found == lines_.rend()) {
        return std::nullopt;
    }
    return static_cast<int>(lines_.rend() - found) + 1;
}

std::string with_score(std::string_view password, std::uint32_t score) {
    std::string code(score_digits, '0');
    for (int i = score_digits - 1, rest = static_cast<int>(score & 0xfffff); i >= 0; --i, rest >>= 4) {
        code[static_cast<std::size_t>(i)] = digit(static_cast<unsigned>(rest & 15));
    }
    std::string check;
    auto rest = check_code(password, score);
    do {
        check.insert(check.begin(), digit(rest % check_base));
        rest /= check_base;
    } while (rest != 0);
    code += check;
    std::ranges::transform(code, code.begin(), written);
    return std::string(password) + "-" + code;
}

std::optional<std::uint32_t> score_of(std::string_view text) {
    const auto password = ascii_upper(text);
    const auto dash = password.find('-');
    if (dash == std::string::npos) {
        return 0;
    }
    auto code = password.substr(dash + 1);
    std::ranges::transform(code, code.begin(), read_back);
    if (code.size() <= static_cast<std::size_t>(score_digits)) {
        return std::nullopt;
    }
    const auto score = number(std::string_view(code).substr(0, score_digits), 16);
    if (number(std::string_view(code).substr(score_digits), check_base) !=
        check_code(password, score)) {
        return std::nullopt;
    }
    return score;
}

std::optional<Progress> Progress::parse(const Bytes& data, int puzzles) {
    if (data.size() < 4) {
        return std::nullopt;
    }
    Reader reader(data);
    Progress result;
    result.unlocked = reader.u16le();
    result.volume = reader.u16le();
    if (result.unlocked < 1 || result.volume > maximum_volume) {
        return std::nullopt;
    }
    result.unlocked = std::min(result.unlocked, puzzles);
    return result;
}

Bytes Progress::serialize() const {
    const auto low = [](int value) { return static_cast<std::uint8_t>(value & 0xff); };
    return {low(unlocked), low(unlocked >> 8), low(volume), low(volume >> 8)};
}

} // namespace tim
