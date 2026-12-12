#include "BalanceAsio.hpp"
#include "Wasapi.hpp"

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

    Test(long rate, long block, bool timeInfo) : rate(rate), block(block), timeInfo(timeInfo)
    {
        for (int channel = 0; channel < 2; ++channel) {
            sine[channel].resize(rate);
            cosine[channel].resize(rate);
            for (long index = 0; index < rate; ++index) {
                const double angle = 2 * std::numbers::pi * tones[channel] * index / rate;
                sine[channel][index] = std::sin(angle);
                cosine[channel][index] = std::cos(angle);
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
        bool passed = windows > 0 && !timestampErrors && !indexErrors && !overloads && !resetRequested &&
            ratio > 0.97 && ratio < 1.03;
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
        std::fputs("SmokeHost.exe DLL|--registered [44100|48000|96000] [seconds] [--legacy]\n", stderr);
        return 2;
    }
    const long rate = argc >= 3 ? std::wcstol(argv[2], nullptr, 10) : 48000;
    const unsigned seconds = argc >= 4 ? std::wcstoul(argv[3], nullptr, 10) : 8;
    const bool timeInfo = argc < 5 || std::wcscmp(argv[4], L"--legacy") != 0;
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
        verify(driver->init(nullptr), "ASIO init", driver.operator->());
        verify(driver->setSampleRate(rate) == ASE_OK, "ASIO setSampleRate");
        long min, max, block, granularity, in, out;
        verify(driver->getChannels(&in, &out) == ASE_OK && in == 2 && out == 2, "ASIO getChannels");
        verify(driver->getBufferSize(&min, &max, &block, &granularity) == ASE_OK &&
            min == block && max == block && block == rate / 100 && granularity == 0, "ASIO getBufferSize");
        ASIOChannelInfo info{};
        info.isInput = ASIOTrue;
        verify(driver->getChannelInfo(&info) == ASE_OK && info.type == ASIOSTInt32LSB, "ASIO getChannelInfo");
        verify(driver->canSampleRate(192000) == ASE_NoClock, "ASIO rejected unsupported sample rate");
        char name[32]{};
        driver->getDriverName(name);
        std::printf("%s v%ld: %ld Hz, %ld frames, %s callback\n", name, driver->getDriverVersion(),
            rate, block, timeInfo ? "time info" : "legacy");
        const ASIOCallbacks callbacks{bufferSwitch, rateChanged, message, bufferSwitchTimeInfo};
        Test test(rate, block, timeInfo);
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
