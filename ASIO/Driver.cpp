#include "BalanceAsio.hpp"
#include "BufferSettings.hpp"
#include "Wasapi.hpp"

#include <avrt.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <thread>
#include <vector>

namespace {

using namespace balance;

std::atomic<long> objects{0};
std::atomic<long> locks{0};

struct ModuleObject {
    ModuleObject() { ++objects; }
    ~ModuleObject() { --objects; }
};

template<typename T> void split64(T& value, uint64_t number)
{
    value.hi = static_cast<unsigned long>(number >> 32);
    value.lo = static_cast<unsigned long>(number);
}

uint64_t clockNs()
{
    static const uint64_t frequency = [] {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return static_cast<uint64_t>(value.QuadPart);
    }();
    LARGE_INTEGER ticks{};
    QueryPerformanceCounter(&ticks);
    const auto value = static_cast<uint64_t>(ticks.QuadPart);
    return (value / frequency) * 1000000000 + (value % frequency) * 1000000000 / frequency;
}

class Driver final : public IASIO, private ModuleObject {
    using Block = std::array<std::vector<int32_t>, 2>;
    using Channel = std::array<std::vector<int32_t>, 2>;

    std::atomic<ULONG> references_{1};
    std::mutex errorMutex_;
    char error_[124]{};
    bool initialized_ = false;
    bool prepared_ = false;
    bool timeInfo_ = false;
    bool overloadMessage_ = false;
    DWORD rate_ = 48000;
    DWORD bufferPeriodMs_ = loadBufferPeriod();
    HWND hostWindow_ = nullptr;
    ASIOCallbacks callbacks_{};
    std::array<Channel, 2> inputs_, outputs_;
    Event quit_{true}, started_{true};
    std::thread thread_;
    std::atomic<bool> startOk_{false};
    std::atomic<unsigned> positionVersion_{0};
    std::atomic<uint64_t> samples_{0}, timeNs_{0};

    DWORD periodMs() const { return effectiveBufferPeriod(rate_, bufferPeriodMs_); }
    long frames() const { return static_cast<long>(bufferFrameCount(rate_, periodMs())); }
    size_t inputLead() const { return rate_ == 96000 ? 2 : 1; }

    static void copyText(char* output, const char* text, size_t size)
    {
        if (output) std::snprintf(output, size, "%s", text);
    }

    void logError(const char* operation, HRESULT result)
    {
        std::lock_guard lock(errorMutex_);
        std::snprintf(error_, sizeof(error_), "%s (0x%08lX)", operation,
            static_cast<unsigned long>(result));
    }

    void position(uint64_t samples, uint64_t time)
    {
        ++positionVersion_;
        samples_.store(samples);
        timeNs_.store(time);
        ++positionVersion_;
    }

    void pump()
    {
        Endpoint input, output;
        const auto count = static_cast<UINT32>(frames());
        // Opening render first can make the shared hardware clock reject capture.
        const auto captureFrames = input.open(eCapture, rate_, count, periodMs());
        const auto renderFrames = output.open(eRender, rate_, count, periodMs());
        if (captureFrames != count || renderFrames != count)
            throw AudioFailure{E_FAIL, "WASAPI changed buffer size; select a longer period in Balance Revival"};

        ComPtr<IAudioCaptureClient> capture;
        ComPtr<IAudioRenderClient> render;
        check(input.client()->GetService(__uuidof(IAudioCaptureClient), capture.out()), "Capture service");
        check(output.client()->GetService(__uuidof(IAudioRenderClient), render.out()), "Render service");
        std::array<Block, 4> queue;
        for (auto& block : queue)
            for (auto& channel : block) channel.resize(count);
        size_t read = 0, queued = 0;
        bool captureOverrun = false;
        DWORD taskIndex = 0;
        struct Priority {
            HANDLE handle;
            ~Priority() { if (handle) AvRevertMmThreadCharacteristics(handle); }
        } priority{AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex)};

        auto captureBlock = [&] {
            BYTE* bytes = nullptr;
            UINT32 received = 0;
            DWORD flags = 0;
            check(capture->GetBuffer(&bytes, &received, &flags, nullptr, nullptr), "Read capture buffer");
            if (!received) return;
            if (received != count) {
                capture->ReleaseBuffer(received);
                throw AudioFailure{E_FAIL, "Unexpected WASAPI capture packet length"};
            }
            if (queued == queue.size()) {
                read = (read + 1) % queue.size();
                --queued;
                captureOverrun = true;
            }
            if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) captureOverrun = true;
            auto& target = queue[(read + queued) % queue.size()];
            auto* source = reinterpret_cast<const int32_t*>(bytes);
            for (unsigned channel = 0; channel < 2; ++channel) {
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    std::fill(target[channel].begin(), target[channel].end(), 0);
                } else {
                    for (UINT32 frame = 0; frame < count; ++frame)
                        target[channel][frame] = source[2 * frame + channel];
                }
            }
            check(capture->ReleaseBuffer(received), "Release capture buffer");
            ++queued;
        };

        BYTE* initial = nullptr;
        check(render->GetBuffer(count, &initial), "Get initial render buffer");
        check(render->ReleaseBuffer(count, AUDCLNT_BUFFERFLAGS_SILENT), "Prime render buffer");
        input.start();
        HANDLE events[]{quit_.get(), input.ready(), output.ready()};
        const auto prerollDeadline = GetTickCount64() + 1500;
        while (queued < inputLead()) {
            const auto now = GetTickCount64();
            if (now >= prerollDeadline) throw AudioFailure{E_FAIL, "Capture preroll timed out"};
            const DWORD ready = WaitForMultipleObjects(2, events, FALSE,
                static_cast<DWORD>(prerollDeadline - now));
            if (ready == WAIT_OBJECT_0) throw AudioFailure{E_ABORT, "Start cancelled"};
            if (ready != WAIT_OBJECT_0 + 1) throw AudioFailure{E_FAIL, "Capture preroll failed"};
            captureBlock();
        }
        captureOverrun = false;
        output.start();
        startOk_.store(true);
        SetEvent(started_.get());

        long index = 0;
        uint64_t sample = 0;
        while (true) {
            const DWORD ready = WaitForMultipleObjects(3, events, FALSE, 1000);
            if (ready == WAIT_OBJECT_0) return;
            if (ready < WAIT_OBJECT_0 + 1 || ready > WAIT_OBJECT_0 + 2)
                throw AudioFailure{ready == WAIT_TIMEOUT ? HRESULT_FROM_WIN32(ERROR_TIMEOUT) : E_FAIL,
                    "WASAPI audio event wait"};
            if (ready == WAIT_OBJECT_0 + 1 || WaitForSingleObject(input.ready(), 0) == WAIT_OBJECT_0)
                captureBlock();
            if (ready != WAIT_OBJECT_0 + 2 && WaitForSingleObject(output.ready(), 0) != WAIT_OBJECT_0)
                continue;

            const bool overload = std::exchange(captureOverrun, false) || queued == 0;
            for (unsigned channel = 0; channel < 2; ++channel) {
                auto& inputBuffer = inputs_[channel][index];
                if (inputBuffer.empty()) continue;
                if (queued) {
                    std::copy(queue[read][channel].begin(), queue[read][channel].end(), inputBuffer.begin());
                } else {
                    std::fill(inputBuffer.begin(), inputBuffer.end(), 0);
                }
            }
            if (queued) {
                read = (read + 1) % queue.size();
                --queued;
            }

            const auto time = clockNs();
            position(sample, time);
            if (timeInfo_) {
                ASIOTime timing{};
                timing.timeInfo.speed = 1.0;
                timing.timeInfo.sampleRate = rate_;
                timing.timeInfo.flags = kSystemTimeValid | kSamplePositionValid | kSampleRateValid;
                split64(timing.timeInfo.systemTime, time);
                split64(timing.timeInfo.samplePosition, sample);
                callbacks_.bufferSwitchTimeInfo(&timing, index, ASIOTrue);
            } else {
                callbacks_.bufferSwitch(index, ASIOTrue);
            }

            BYTE* bytes = nullptr;
            check(render->GetBuffer(count, &bytes), "Write render buffer");
            auto* destination = reinterpret_cast<uint32_t*>(bytes);
            for (unsigned channel = 0; channel < 2; ++channel) {
                const auto& outputBuffer = outputs_[channel][index];
                for (UINT32 frame = 0; frame < count; ++frame) {
                    destination[2 * frame + channel] = outputBuffer.empty() ? 0
                        : static_cast<uint32_t>(outputBuffer[frame]) & 0xFFFFFF00u;
                }
            }
            check(render->ReleaseBuffer(count, 0), "Release render buffer");
            if (overload && overloadMessage_)
                callbacks_.asioMessage(kAsioOverload, 0, nullptr, nullptr);
            sample += count;
            index ^= 1;
        }
    }

    void run()
    {
        try {
            ComScope com;
            pump();
        } catch (const AudioFailure& failure) {
            logError(failure.operation, failure.code);
        } catch (...) {
            logError("Audio worker failed", E_FAIL);
        }
        SetEvent(started_.get());
        if (startOk_.load() && WaitForSingleObject(quit_.get(), 0) != WAIT_OBJECT_0 &&
            callbacks_.asioMessage &&
            callbacks_.asioMessage(kAsioSelectorSupported, kAsioResetRequest, nullptr, nullptr)) {
            callbacks_.asioMessage(kAsioResetRequest, 0, nullptr, nullptr);
        }
    }

public:
    ~Driver() { stop(); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** value) override
    {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (id != IID_IUnknown && id != BalanceClass) return E_NOINTERFACE;
        *value = static_cast<IASIO*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG remaining = --references_;
        if (!remaining) delete this;
        return remaining;
    }

    ASIOBool init(void* window) override
    {
        if (initialized_) return ASIOTrue;
        hostWindow_ = static_cast<HWND>(window);
        try {
            ComScope com(true);
            ComPtr<IMMDevice> input, output;
            findEndpoint(eCapture, input);
            findEndpoint(eRender, output);
            if (!quit_.get() || !started_.get()) throw AudioFailure{E_FAIL, "Create worker events"};
            initialized_ = true;
            return ASIOTrue;
        } catch (const AudioFailure& failure) {
            logError(failure.operation, failure.code);
            return ASIOFalse;
        }
    }

    void getDriverName(char* name) override { copyText(name, BalanceName, 32); }
    long getDriverVersion() override { return 3; }
    void getErrorMessage(char* message) override
    {
        std::lock_guard lock(errorMutex_);
        copyText(message, error_, 124);
    }

    ASIOError start() override
    {
        if (!prepared_ || thread_.joinable()) return ASE_InvalidMode;
        ResetEvent(quit_.get());
        ResetEvent(started_.get());
        startOk_.store(false);
        position(0, 0);
        try {
            thread_ = std::thread(&Driver::run, this);
        } catch (...) {
            logError("Start audio worker", E_FAIL);
            return ASE_HWMalfunction;
        }
        if (WaitForSingleObject(started_.get(), 10000) != WAIT_OBJECT_0 || !startOk_.load()) {
            stop();
            return ASE_HWMalfunction;
        }
        return ASE_OK;
    }

    ASIOError stop() override
    {
        if (!thread_.joinable()) return ASE_OK;
        if (thread_.get_id() == std::this_thread::get_id()) return ASE_InvalidMode;
        SetEvent(quit_.get());
        thread_.join();
        return ASE_OK;
    }

    ASIOError getChannels(long* in, long* out) override
    {
        if (!in || !out) return ASE_InvalidParameter;
        *in = *out = 2;
        return ASE_OK;
    }

    ASIOError getLatencies(long* in, long* out) override
    {
        if (!in || !out) return ASE_InvalidParameter;
        *in = frames() * static_cast<long>(inputLead() + 1);
        *out = frames();
        return ASE_OK;
    }

    ASIOError getBufferSize(long* minimum, long* maximum, long* preferred, long* granularity) override
    {
        if (!minimum || !maximum || !preferred || !granularity) return ASE_InvalidParameter;
        *minimum = *maximum = *preferred = frames();
        *granularity = 0;
        return ASE_OK;
    }

    ASIOError canSampleRate(ASIOSampleRate rate) override
    {
        return rate == 44100 || rate == 48000 || rate == 96000 ? ASE_OK : ASE_NoClock;
    }
    ASIOError getSampleRate(ASIOSampleRate* rate) override
    {
        if (!rate) return ASE_InvalidParameter;
        *rate = rate_;
        return ASE_OK;
    }
    ASIOError setSampleRate(ASIOSampleRate rate) override
    {
        if (canSampleRate(rate) != ASE_OK) return ASE_NoClock;
        if (prepared_ && rate != rate_) return ASE_InvalidMode;
        rate_ = static_cast<DWORD>(rate);
        return ASE_OK;
    }

    ASIOError getClockSources(ASIOClockSource* clock, long* count) override
    {
        if (!clock || !count || *count < 1) return ASE_InvalidParameter;
        *count = 1;
        *clock = {};
        clock->associatedChannel = clock->associatedGroup = -1;
        clock->isCurrentSource = ASIOTrue;
        copyText(clock->name, "Balance internal", sizeof(clock->name));
        return ASE_OK;
    }
    ASIOError setClockSource(long source) override { return source == 0 ? ASE_OK : ASE_NotPresent; }

    ASIOError getSamplePosition(ASIOSamples* sample, ASIOTimeStamp* timestamp) override
    {
        if (!sample || !timestamp) return ASE_InvalidParameter;
        unsigned version;
        uint64_t value, time;
        do {
            version = positionVersion_.load();
            value = samples_.load();
            time = timeNs_.load();
        } while ((version & 1u) || version != positionVersion_.load());
        split64(*sample, value);
        split64(*timestamp, time);
        return ASE_OK;
    }

    ASIOError getChannelInfo(ASIOChannelInfo* info) override
    {
        if (!info || info->channel < 0 || info->channel >= 2) return ASE_InvalidParameter;
        const auto& channels = info->isInput ? inputs_ : outputs_;
        info->isActive = channels[info->channel][0].empty() ? ASIOFalse : ASIOTrue;
        info->channelGroup = 0;
        info->type = ASIOSTInt32LSB;
        copyText(info->name, info->channel == 0 ? "Balance L" : "Balance R", sizeof(info->name));
        return ASE_OK;
    }

    ASIOError createBuffers(ASIOBufferInfo* info, long count, long size, ASIOCallbacks* callbacks) override
    {
        if (!initialized_ || prepared_) return ASE_InvalidMode;
        if (!info || count < 1 || count > 4 || size != frames() || !callbacks ||
            !callbacks->bufferSwitch) return ASE_InvalidParameter;
        bool seen[2][2]{};
        for (long channel = 0; channel < count; ++channel) {
            const auto index = info[channel].channelNum;
            const auto flow = info[channel].isInput != 0;
            if (index < 0 || index >= 2 || seen[flow][index]) return ASE_InvalidParameter;
            seen[flow][index] = true;
        }
        try {
            for (long channel = 0; channel < count; ++channel) {
                auto& slots = info[channel].isInput ? inputs_ : outputs_;
                auto& buffer = slots[info[channel].channelNum];
                for (auto& part : buffer) part.assign(size, 0);
            }
        } catch (...) {
            disposeBuffers();
            return ASE_NoMemory;
        }
        for (long channel = 0; channel < count; ++channel) {
            auto& slots = info[channel].isInput ? inputs_ : outputs_;
            auto& buffer = slots[info[channel].channelNum];
            for (long index = 0; index < 2; ++index)
                info[channel].buffers[index] = buffer[index].data();
        }
        callbacks_ = *callbacks;
        timeInfo_ = callbacks_.bufferSwitchTimeInfo && callbacks_.asioMessage &&
            callbacks_.asioMessage(kAsioSupportsTimeInfo, 0, nullptr, nullptr);
        overloadMessage_ = callbacks_.asioMessage &&
            callbacks_.asioMessage(kAsioSelectorSupported, kAsioOverload, nullptr, nullptr);
        prepared_ = true;
        return ASE_OK;
    }

    ASIOError disposeBuffers() override
    {
        const ASIOError result = stop();
        if (result != ASE_OK) return result;
        for (auto& channel : inputs_) channel = {};
        for (auto& channel : outputs_) channel = {};
        callbacks_ = {};
        prepared_ = false;
        bufferPeriodMs_ = loadBufferPeriod();
        return ASE_OK;
    }

    ASIOError controlPanel() override
    {
        DWORD selected = loadBufferPeriod();
        const auto result = showBufferPanel(hostWindow_, rate_, selected);
        if (result == -1) {
            logError("Open Balance Revival control panel", HRESULT_FROM_WIN32(GetLastError()));
            return ASE_HWMalfunction;
        }
        if (result != IDOK || selected == bufferPeriodMs_) return ASE_OK;
        if (!prepared_) {
            bufferPeriodMs_ = selected;
        } else if (callbacks_.asioMessage &&
            callbacks_.asioMessage(kAsioSelectorSupported, kAsioResetRequest, nullptr, nullptr)) {
            // Hosts must dispose and recreate their buffers when the ASIO block length changes.
            callbacks_.asioMessage(kAsioResetRequest, 0, nullptr, nullptr);
        }
        return ASE_OK;
    }
    ASIOError future(long selector, void*) override
    {
        return selector == kAsioCanTimeInfo ? ASE_SUCCESS : ASE_NotPresent;
    }
    ASIOError outputReady() override { return ASE_NotPresent; }
};

class Factory final : public IClassFactory, private ModuleObject {
    std::atomic<ULONG> references_{1};
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** value) override
    {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (id != IID_IUnknown && id != IID_IClassFactory) return E_NOINTERFACE;
        *value = static_cast<IClassFactory*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG count = --references_;
        if (!count) delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID id, void** value) override
    {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* driver = new (std::nothrow) Driver;
        if (!driver) return E_OUTOFMEMORY;
        const HRESULT result = driver->QueryInterface(id, value);
        driver->Release();
        return result;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override
    {
        if (lock) ++locks;
        else --locks;
        return S_OK;
    }
};

} // namespace

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID id, REFIID type, void** value)
{
    if (!value) return E_POINTER;
    *value = nullptr;
    if (id != BalanceClass) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) Factory;
    if (!factory) return E_OUTOFMEMORY;
    const HRESULT result = factory->QueryInterface(type, value);
    factory->Release();
    return result;
}

extern "C" HRESULT WINAPI DllCanUnloadNow()
{
    return objects.load() == 0 && locks.load() == 0 ? S_OK : S_FALSE;
}
