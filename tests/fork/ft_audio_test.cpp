// SPDX-License-Identifier: GPL-3.0-or-later
#include "ft4.h"
#include "ft8.h"
#include "packing.h"
#include <QCoreApplication>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr int rate = 12000;
constexpr double pi = 3.14159265358979323846;
using Payload = std::array<int,77>;
using Word = std::array<int,174>;

void require(bool ok, const std::string& message)
{
    if (!ok) throw std::runtime_error(message);
}

// Test-side modulation: independent tone mapping, synchronization and FT4
// scrambling; production encoders supply the CRC and LDPC codeword.
std::vector<int> tones(Payload payload, bool ft4)
{
    Word word{};
    std::vector<int> result;
    int bit = 0;
    if (ft4) {
        constexpr int scramble[77] = {
            0,1,0,0,1,0,1,0,0,1,0,1,1,1,1,0,1,0,0,0,1,0,0,1,1,0,1,1,0,
            1,0,0,1,0,1,1,0,0,0,0,1,0,0,0,1,0,1,0,0,1,1,1,1,0,0,1,0,1,
            0,1,0,1,0,1,1,0,1,1,1,1,1,0,0,0,1,0,1
        };
        for (int i = 0; i < 77; ++i) payload[i] ^= scramble[i];
        FT8::FT4::encode(word.data(), payload.data());
        constexpr int sync[4][4] = {{0,1,3,2},{1,0,2,3},{2,3,1,0},{3,2,0,1}};
        constexpr int map[] = {0,1,3,2};
        for (int s = 0; s < 103; ++s) {
            if (s % 33 < 4) result.push_back(sync[s/33][s%33]);
            else {
                result.push_back(map[2*word[bit]+word[bit+1]]);
                bit += 2;
            }
        }
    } else {
        FT8::FT8::encode(word.data(), payload.data());
        constexpr int sync[] = {3,1,4,0,6,5,2};
        constexpr int map[] = {0,1,3,2,5,6,4,7};
        for (int s = 0; s < 79; ++s) {
            if (s % 36 < 7) result.push_back(sync[s%36]);
            else {
                result.push_back(map[4*word[bit]+2*word[bit+1]+word[bit+2]]);
                bit += 3;
            }
        }
    }
    require(bit == 174, "tone mapping did not consume codeword");
    return result;
}

std::vector<float> audio(const Payload& payload, bool ft4, double hz, int start)
{
    const auto syms = tones(payload, ft4);
    const int block = ft4 ? 576 : 1920;
    // Extra tail avoids decoder padding from randomly selected input samples.
    std::vector<float> samples(rate * (ft4 ? 9 : 16));
    std::mt19937 rng(0x465438);
    for (auto& sample : samples)
        sample = 0.002f * (float(rng() >> 8) / 8388608.0f - 1.0f);
    double phase = 0;
    int at = start;
    for (int tone : syms) {
        const double step = 2*pi*(hz + tone*double(rate)/block)/rate;
        for (int i = 0; i < block; ++i) {
            samples.at(at++) += 0.65f * float(std::sin(phase));
            phase += step;
            if (phase >= 2*pi) phase -= 2*pi;
        }
    }
    return samples;
}

class Receiver : public FT8::CallbackInterface {
public:
    explicit Receiver(Payload expected) : expected_(expected) {}
    int hcb(int* bits, float hz, float off, const char*, float, int, int) override
    {
        if (!std::equal(expected_.begin(), expected_.end(), bits)) return 0;
        if (!std::isfinite(hz) || !std::isfinite(off)) return 0;
        ++matches;
        frequency = hz;
        offset = off;
        return 1; // accept without requiring spectral subtraction
    }
    QString get_name() override { return QStringLiteral("fork-audio-test"); }
    int matches = 0;
    float frequency = 0;
    float offset = 0;
private:
    Payload expected_;
};

template<class Decoder>
void verify(bool ft4)
{
    const std::string mode = ft4 ? "FT4" : "FT8";
    Payload payload{};
    require(FT8::Packing::packfree(payload.data(), "CQ TEST"), "pack payload");
    constexpr double hz = 1000.0;
    constexpr int start = rate / 2;
    auto samples = audio(payload, ft4, hz, start);
    Receiver receiver(payload);
    Decoder decoder;
    auto& params = decoder.getParams();
    params.nthreads = 1;
    params.npasses_one = 1;
    params.use_osd = 0;
    params.use_hints = 0;
    // Diagnostic only: isolate FT4's optional input rate reduction.
    // Keep decoding assertions and the FT8 control unchanged.
    if (ft4) params.do_reduce = 0;
    const int hints[] = {0};
    decoder.entry(samples.data(), int(samples.size()), start, rate,
                  900, 1100, hints, hints, 10.0, 10.0, &receiver, 0, nullptr);
    decoder.wait(12.0);
    require(receiver.matches > 0, mode + ": expected audio payload not decoded");
    require(std::abs(receiver.frequency-hz) < 15.0, mode + ": frequency mismatch");
    require(std::abs(receiver.offset-double(start)/rate) < 0.2, mode + ": timing mismatch");
    std::cout << "PASS " << mode << " audio: payload, frequency=" << receiver.frequency
              << ", offset=" << receiver.offset << '\n';
}
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "FT4") verify<FT8::FT4Decoder>(true);
        else if (mode == "FT8") verify<FT8::FT8Decoder>(false);
        else throw std::runtime_error("expected FT4 or FT8 argument");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
