#include "core/binary_reader.h"
#include "core/sha256.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "ÉCHEC: " << message << '\n';
        std::exit(1);
    }
}

template <typename Function>
void expect_format_error(Function&& function, const char* message) {
    try {
        function();
    } catch (const tim::FormatError&) {
        return;
    }
    std::cerr << "ÉCHEC: " << message << '\n';
    std::exit(1);
}

} // namespace

int main() {
    using namespace tim;

    const Bytes data{0x78, 0x56, 0x34, 0x12, 'A', 0, 'B', 0xFF};
    Reader reader(data);
    expect(reader.u16le() == 0x5678, "lecture uint16 little-endian");
    expect(reader.u16le() == 0x1234, "seconde lecture uint16");
    expect(reader.fixed_string(2) == "A", "chaîne fixe avec NUL");
    expect(reader.u8() == 'B', "position après chaîne fixe");
    expect(reader.u8() == 0xFF, "octet non ASCII préservé");
    expect(reader.empty(), "fin de flux");
    expect_format_error([&] { reader.u8(); }, "lecture au-delà de la fin");

    const Bytes string_data{'a', 'b', 0, 'x'};
    Reader strings(string_data);
    expect(strings.string_z() == "ab", "chaîne terminée par NUL");
    expect(strings.u8() == 'x', "position après string_z");
    expect_format_error([] {
        const Bytes unterminated{'a', 'b'};
        Reader invalid(unterminated);
        invalid.string_z(2);
    }, "chaîne sans NUL refusée");

    expect(ascii_upper("Resource.map") == "RESOURCE.MAP", "casse ASCII");
    expect(ascii_iequals("ReSoUrCe.001", "resource.001"), "comparaison insensible");
    expect(dos_basename("C:\\GAMES\\TIM\\RESOURCE.MAP") == "RESOURCE.MAP",
           "suppression du chemin DOS");
    expect(dos_basename("C:RESOURCE.MAP") == "RESOURCE.MAP",
           "suppression du préfixe de lecteur");

    const Bytes empty;
    expect(sha256_hex(empty) ==
               "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
           "SHA-256 du flux vide");
    const Bytes abc{'a', 'b', 'c'};
    expect(sha256_hex(abc) ==
               "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
           "SHA-256 de abc");
    const std::string long_input =
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    const Bytes long_bytes(long_input.begin(), long_input.end());
    expect(sha256_hex(long_bytes) ==
               "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
           "SHA-256 multi-blocs");

    std::cout << "core_tests: OK\n";
    return 0;
}
