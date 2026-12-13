#include "BalanceAsio.hpp"
#include "Wasapi.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace balance;

struct Test {
    static constexpr int tones[2]{997, 1511};
    ASIOBufferInfo buffers[4]{{ASIOTrue, 0, {}}, {ASIOTrue, 1, {}},
        {ASIOFalse, 0, {}}, {ASIOFalse, 1, {}}};
    std::array<std::vector<double>, 2> sine, cosine;
    double real[2][2]{}, imaginary[2][2]{}, power[2][2]{};
    std::atomic<bool> resetRequested{false};
    long rate, block;
    uint64_t position = 0, previousTime = 0;
    unsigned windows = 0, timestampErrors = 0, previousIndex = 1, indexErrors = 0, overloads = 0;
    bool timeInfo;
    bool latency;
    bool silent;
    unsigned markers = 0;
    std::array<unsigned, 2> aboveThreshold{};
    std::array<bool, 2> markerDetected{};
    std::array<std::vector<uint64_t>, 2> delays;

    Test(long rate, long block, bool timeInfo, bool latency, bool silent)
        : rate(rate), block(block), timeInfo(timeInfo), latency(latency), silent(silent)
    {
        if (silent) return;
        for (int channel = 0; channel < 2; ++channel) {
            if (latency) delays[channel].reserve(120);
            sine[channel].resize(rate);
            cosine[channel].resize(rate);
            for (long index = 0; index < rate; ++index) {
                const double angle = 2 * std::numbers::pi * tones[channel] * index / rate;
                sine[channel][index] = std::sin(angle);
                cosine[channel][index] = std::cos(angle);
            }
        }
    }

    void transferLatency(const int32_t* left, const int32_t* right, int32_t* outLeft, int32_t* outRight)
    {
        constexpr double level = 135497058.0; // -24 dBFS.
        constexpr int64_t threshold = 6790939; // -50 dBFS.
        for (long n = 0; n < block; ++n, ++position) {
            const auto offset = static_cast<long>(position % rate) - rate / 4;
            const bool armed = position >= static_cast<uint64_t>(rate) && offset >= 0;
            if (armed && offset == 0) {
                ++markers;
                markerDetected = {};
                aboveThreshold = {};
            }
            const bool emit = armed && offset < rate / 20;
            outLeft[n] = emit ? static_cast<int32_t>(level * sine[0][offset]) : 0;
            outRight[n] = emit ? static_cast<int32_t>(level * sine[1][offset]) : 0;
            if (!armed || offset >= rate / 4) continue;

            const int32_t inputs[]{left[n], right[n]};
            for (size_t channel = 0; channel < 2; ++channel) {
                if (markerDetected[channel]) continue;
                const int64_t sample = inputs[channel];
                if (sample >= threshold || sample <= -threshold) {
                    if (++aboveThreshold[channel] == 4) {
                        markerDetected[channel] = true;
                        if (delays[channel].size() < delays[channel].capacity())
                            delays[channel].push_back(static_cast<uint64_t>(offset - 3));
                    }
                } else {
                    aboveThreshold[channel] = 0;
                }
            }
        }
    }

    void transfer(long index)
    {
        if (index < 0 || index > 1 || previousIndex == static_cast<unsigned>(index)) ++indexErrors;
        if (index < 0 || index > 1) return;
        previousIndex = static_cast<unsigned>(index);
        auto* left = static_cast<const int32_t*>(buffers[0].buffers[index]);
        auto* right = static_cast<const int32_t*>(buffers[1].buffers[index]);
        auto* outputLeft = static_cast<int32_t*>(buffers[2].buffers[index]);
        auto* outputRight = static_cast<int32_t*>(buffers[3].buffers[index]);
        if (silent) {
            std::fill_n(outputLeft, block, 0);
            std::fill_n(outputRight, block, 0);
            position += block;
            return;
        }
        if (latency) {
            transferLatency(left, right, outputLeft, outputRight);
            return;
        }
        for (long n = 0; n < block; ++n, ++position) {
            const auto phase = position % rate;
            const double level = position < static_cast<uint64_t>(rate / 4) ? 0.0 : 135497058.0;
            outputLeft[n] = static_cast<int32_t>(level * sine[0][phase]);
            outputRight[n] = static_cast<int32_t>(level * sine[1][phase]);
            if (position < static_cast<uint64_t>(rate)) continue;
            const double inputs[2]{left[n] / 2147483648.0, right[n] / 2147483648.0};
            for (int channel = 0; channel < 2; ++channel) {
                for (int tone = 0; tone < 2; ++tone) {
                    real[channel][tone] += inputs[channel] * cosine[tone][phase];
                    imaginary[channel][tone] += inputs[channel] * sine[tone][phase];
                }
            }
            if ((position + 1) % (rate / 10) != 0) continue;
            for (int channel = 0; channel < 2; ++channel) {
                for (int tone = 0; tone < 2; ++tone) {
                    const double scale = 2.0 / (rate / 10);
                    const double x = real[channel][tone] * scale, y = imaginary[channel][tone] * scale;
                    power[channel][tone] += x * x + y * y;
                    real[channel][tone] = imaginary[channel][tone] = 0;
                }
            }
            ++windows;
        }
    }

    bool report(unsigned seconds) const
    {
        const double ratio = static_cast<double>(position) / (rate * seconds);
        std::printf("Callbacks %llu, frame ratio %.3f, timing errors %u, index errors %u, overloads %u, reset request %s\n",
            static_cast<unsigned long long>(position / block), ratio, timestampErrors, indexErrors, overloads,
            resetRequested ? "yes" : "no");
        bool passed = !timestampErrors && !indexErrors && !overloads && !resetRequested &&
            ratio > 0.97 && ratio < 1.03;
        if (silent) return passed;
        if (latency) {
            passed = passed && markers >= 2;
            for (size_t channel = 0; channel < 2; ++channel) {
                auto observed = delays[channel];
                const char name = channel == 0 ? 'L' : 'R';
                passed = passed && observed.size() == markers;
                if (observed.empty()) {
                    std::printf("Input %c: no returned markers (%u sent)\n", name, markers);
                    continue;
                }
                std::sort(observed.begin(), observed.end());
                const size_t middle = observed.size() / 2;
                const double median = observed.size() % 2 ? static_cast<double>(observed[middle])
                    : (observed[middle - 1] + observed[middle]) / 2.0;
                const double msPerFrame = 1000.0 / rate;
                std::printf("Input %c: %zu/%u markers, ASIO round trip min/median/max %.2f/%.2f/%.2f ms\n",
                    name, observed.size(), markers, observed.front() * msPerFrame, median * msPerFrame,
                    observed.back() * msPerFrame);
            }
            return passed;
        }
        if (!windows) return false;
        for (int channel = 0; channel < 2; ++channel) {
            const double wanted = 10 * std::log10(power[channel][channel] / windows);
            const double other = 10 * std::log10(power[channel][1 - channel] / windows);
            std::printf("Input %s: %d Hz %.2f dBFS, %d Hz %.2f dBFS\n", channel ? "R" : "L",
                tones[channel], wanted, tones[1 - channel], other);
            passed = passed && wanted > -60 && wanted - other > 20;
        }
        return passed;
    }
};

Test* active;

void bufferSwitch(long index, ASIOBool) { active->transfer(index); }
ASIOTime* bufferSwitchTimeInfo(ASIOTime* time, long index, ASIOBool)
{
    const auto& info = time->timeInfo;
    const uint64_t samples = (static_cast<uint64_t>(info.samplePosition.hi) << 32) | info.samplePosition.lo;
    const uint64_t stamp = (static_cast<uint64_t>(info.systemTime.hi) << 32) | info.systemTime.lo;
    if ((info.flags & (kSystemTimeValid | kSamplePositionValid)) != (kSystemTimeValid | kSamplePositionValid) ||
        stamp <= active->previousTime || samples != active->position || info.sampleRate != active->rate)
        ++active->timestampErrors;
    active->previousTime = stamp;
    active->transfer(index);
    return nullptr;
}

void rateChanged(ASIOSampleRate) {}
long message(long selector, long value, void*, double*)
{
    switch (selector) {
    case kAsioSelectorSupported:
        return value == kAsioResetRequest || value == kAsioSupportsTimeInfo || value == kAsioOverload;
    case kAsioEngineVersion: return 2;
    case kAsioSupportsTimeInfo: return active->timeInfo ? 1 : 0;
    case kAsioResetRequest: active->resetRequested = true; return 1;
    case kAsioOverload: ++active->overloads; return 1;
    default: return 0;
    }
}

void verify(bool ok, const char* text, IASIO* driver = nullptr)
{
    if (ok) return;
    char details[124]{};
    if (driver) driver->getErrorMessage(details);
    throw std::runtime_error(std::string(text) + (details[0] ? ": " : "") + details);
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2 || argc > 5) {
        std::fputs("SmokeHost.exe DLL|--registered [44100|48000|96000] [seconds] [--legacy|--latency|--silent]\n"
            "SmokeHost.exe DLL|--registered [44100|48000|96000] --settings|--buffer-size\n", stderr);
        return 2;
    }
    const long rate = argc >= 3 ? std::wcstol(argv[2], nullptr, 10) : 48000;
    const bool settings = argc == 4 && std::wcscmp(argv[3], L"--settings") == 0;
    const bool bufferSize = argc == 4 && std::wcscmp(argv[3], L"--buffer-size") == 0;
    const unsigned seconds = argc >= 4 && !settings && !bufferSize ? std::wcstoul(argv[3], nullptr, 10) : 8;
    const bool latency = argc == 5 && std::wcscmp(argv[4], L"--latency") == 0;
    const bool legacy = argc == 5 && std::wcscmp(argv[4], L"--legacy") == 0;
    const bool silent = argc == 5 && std::wcscmp(argv[4], L"--silent") == 0;
    const bool timeInfo = !legacy;
    if (argc == 5 && !latency && !legacy && !silent) return 2;
    if (seconds < 3 || seconds > 120 || (rate != 44100 && rate != 48000 && rate != 96000)) return 2;
    HMODULE library = nullptr;
    try {
        ComScope scope;
        ComPtr<IASIO> driver;
        if (std::wcscmp(argv[1], L"--registered") == 0) {
            check(CoCreateInstance(BalanceClass, nullptr, CLSCTX_INPROC_SERVER, BalanceClass, driver.out()),
                "CoCreateInstance Balance");
        } else {
            library = LoadLibraryW(argv[1]);
            verify(library != nullptr, "LoadLibraryW");
            using ClassFactoryProc = HRESULT (WINAPI*)(REFCLSID, REFIID, void**);
            const auto factoryProc = std::bit_cast<ClassFactoryProc>(GetProcAddress(library, "DllGetClassObject"));
            verify(factoryProc != nullptr, "GetProcAddress DllGetClassObject");
            ComPtr<IClassFactory> factory;
            check(factoryProc(BalanceClass, IID_IClassFactory, factory.out()), "DllGetClassObject");
            check(factory->CreateInstance(nullptr, BalanceClass, driver.out()), "CreateInstance Balance");
        }
        if (!settings && !bufferSize) verify(driver->init(nullptr), "ASIO init", driver.operator->());
        verify(driver->setSampleRate(rate) == ASE_OK, "ASIO setSampleRate");
        if (settings) verify(driver->controlPanel() == ASE_OK, "ASIO controlPanel", driver.operator->());
        long min, max, block, granularity, in, out;
        verify(driver->getChannels(&in, &out) == ASE_OK && in == 2 && out == 2, "ASIO getChannels");
        verify(driver->getBufferSize(&min, &max, &block, &granularity) == ASE_OK &&
            min == block && max == block && block > 0 && granularity == 0, "ASIO getBufferSize");
        if (settings || bufferSize) {
            std::printf("%ld Hz, %ld frames\n", rate, block);
            driver.reset();
            if (library) FreeLibrary(library);
            return 0;
        }
        ASIOChannelInfo info{};
        info.isInput = ASIOTrue;
        verify(driver->getChannelInfo(&info) == ASE_OK && info.type == ASIOSTInt32LSB, "ASIO getChannelInfo");
        verify(driver->canSampleRate(192000) == ASE_NoClock, "ASIO rejected unsupported sample rate");
        char name[32]{};
        driver->getDriverName(name);
        std::printf("%s v%ld: %ld Hz, %ld frames, %s callback\n", name, driver->getDriverVersion(),
            rate, block, timeInfo ? "time info" : "legacy");
        const ASIOCallbacks callbacks{bufferSwitch, rateChanged, message, bufferSwitchTimeInfo};
        Test test(rate, block, timeInfo, latency, silent);
        active = &test;
        auto writableCallbacks = callbacks;
        verify(driver->createBuffers(test.buffers, 4, block, &writableCallbacks) == ASE_OK, "ASIO createBuffers");
        verify(driver->start() == ASE_OK, "ASIO start", driver.operator->());
        Sleep(seconds * 1000);
        verify(driver->stop() == ASE_OK, "ASIO stop");
        verify(driver->disposeBuffers() == ASE_OK, "ASIO disposeBuffers");
        const bool passed = test.report(seconds);
        driver.reset();
        if (library) {
            using CanUnload = HRESULT (WINAPI*)();
            const auto canUnload = std::bit_cast<CanUnload>(GetProcAddress(library, "DllCanUnloadNow"));
            verify(canUnload && canUnload() == S_OK, "DllCanUnloadNow");
            FreeLibrary(library);
        }
        return passed ? 0 : 1;
    } catch (const AudioFailure& failure) {
        std::fprintf(stderr, "%s (0x%08lX)\n", failure.operation, static_cast<unsigned long>(failure.code));
    } catch (const std::exception& failure) {
        std::fprintf(stderr, "%s\n", failure.what());
    }
    if (library) FreeLibrary(library);
    return 1;
}
