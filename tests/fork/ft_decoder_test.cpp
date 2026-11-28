// SPDX-License-Identifier: GPL-3.0-or-later
#include "ft4.h"
#include "ft8.h"
#include "osd.h"
#include "packing.h"
#include <QCoreApplication>
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string>

using Word = std::array<int, 174>;
using Payload = std::array<int, 77>;
using Likelihood = std::array<float, 174>;

static void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

static Likelihood likelihood(const Word& word)
{
    Likelihood ll{};
    for (size_t i = 0; i < word.size(); ++i)
        ll[i] = word[i] ? -6.0f : 6.0f;
    return ll;
}

template<class Decoder>
static void verify(const Payload& payload, const std::string& label)
{
    Word encoded{}, decoded{};
    FT8::FT8Params params;
    params.ldpc_iters = 50;
    Decoder::encode(encoded.data(), payload.data());
    require(std::equal(payload.begin(), payload.end(), encoded.begin()), label + ": systematic payload");
    require(FT8::OSD::check_crc(encoded.data()) != 0, label + ": encoded CRC");

    auto ll = likelihood(encoded);
    std::string comment;
    for (int useOsd : {0, 1}) {
        decoded.fill(-1);
        require(Decoder::decode(ll.data(), decoded.data(), params, useOsd, comment) == 1,
                label + ": clean decode " + comment);
        require(decoded == encoded, label + ": clean codeword mismatch");
    }

    // A single weak wrong-sign soft bit must be corrected by LDPC.
    for (size_t bit : {size_t(3), size_t(80), size_t(150)}) {
        auto damaged = ll;
        damaged[bit] *= -0.125f;
        decoded.fill(-1);
        comment.clear();
        require(Decoder::decode(damaged.data(), decoded.data(), params, 0, comment) == 1,
                label + ": correction at bit " + std::to_string(bit));
        require(decoded == encoded, label + ": corrected codeword mismatch");
    }

    // Construct a parity-valid codeword with a deliberately invalid CRC.
    std::array<int, 91> bad{};
    std::copy_n(encoded.begin(), bad.size(), bad.begin());
    bad[77] ^= 1;
    Word corrupt{};
    FT8::OSD::ldpc_encode(bad.data(), corrupt.data());
    require(FT8::OSD::check_crc(corrupt.data()) == 0, label + ": bad CRC fixture");
    auto badll = likelihood(corrupt);
    comment.clear();
    require(Decoder::decode(badll.data(), decoded.data(), params, 0, comment) == 0,
            label + ": invalid CRC accepted");
    require(comment == "CRC fail", label + ": expected CRC rejection, got " + comment);
    std::cout << "PASS " << label << ": clean, correction, CRC rejection\n";
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    try {
        for (const std::string message : {"CQ TEST", "HELLO WORLD", "73 TEST"}) {
            Payload payload{};
            require(FT8::Packing::packfree(payload.data(), message), "pack free text");
            verify<FT8::FT4>(payload, "FT4 " + message);
            verify<FT8::FT8>(payload, "FT8 " + message);
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
