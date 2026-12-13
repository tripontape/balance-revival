#include "Wasapi.hpp"

#include <algorithm>
#include <cwchar>
#include <propsys.h>

namespace balance {

void findEndpoint(EDataFlow flow, ComPtr<IMMDevice>& endpoint)
{
    // PKEY_DeviceInterface_FriendlyName derives from the interface, not the renamed endpoint.
    constexpr PROPERTYKEY interfaceName{
        {0xB3F8FA53, 0x0004, 0x438E, {0x90, 0x03, 0x51, 0xA4, 0x6E, 0x13, 0x9B, 0xFC}}, 6
    };
    ComPtr<IMMDeviceEnumerator> enumerator;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(IMMDeviceEnumerator), enumerator.out()), "Balance device enumerator");
    ComPtr<IMMDeviceCollection> devices;
    check(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, devices.put()), "Enumerate endpoints");
    UINT count = 0;
    check(devices->GetCount(&count), "Count endpoints");
    for (UINT index = 0; index < count; ++index) {
        ComPtr<IMMDevice> candidate;
        ComPtr<IPropertyStore> properties;
        if (FAILED(devices->Item(index, candidate.put())) ||
            FAILED(candidate->OpenPropertyStore(STGM_READ, properties.put()))) continue;
        PROPVARIANT value{};
        const HRESULT result = properties->GetValue(interfaceName, &value);
        const bool match = SUCCEEDED(result) && value.vt == VT_LPWSTR && value.pwszVal &&
            std::wcscmp(value.pwszVal, L"Balance") == 0;
        PropVariantClear(&value);
        if (!match) continue;
        if (endpoint.operator->()) throw AudioFailure{E_FAIL, "Multiple active Balance endpoints"};
        *endpoint.put() = candidate.detach();
    }
    if (!endpoint.operator->())
        throw AudioFailure{HRESULT_FROM_WIN32(ERROR_NOT_FOUND),
            flow == eCapture ? "Balance input not found" : "Balance output not found"};
}

WAVEFORMATEXTENSIBLE stereoFormat(DWORD rate)
{
    WAVEFORMATEXTENSIBLE format{};
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = 2;
    format.Format.nSamplesPerSec = rate;
    format.Format.wBitsPerSample = 32;
    format.Format.nBlockAlign = 8;
    format.Format.nAvgBytesPerSec = rate * format.Format.nBlockAlign;
    format.Format.cbSize = 22;
    format.Samples.wValidBitsPerSample = 24;
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    constexpr GUID pcm{WAVE_FORMAT_PCM, 0x0000, 0x0010,
        {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
    format.SubFormat = pcm;
    return format;
}

UINT32 Endpoint::open(EDataFlow direction, DWORD rate, UINT32 requestedFrames, DWORD periodMs)
{
    if (!ready()) throw AudioFailure{HRESULT_FROM_WIN32(GetLastError()), "Create audio event"};
    ComPtr<IMMDevice> device;
    findEndpoint(direction, device);
    auto activate = [&] {
        check(device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, client_.out()),
            "Activate Balance endpoint");
    };
    auto format = stereoFormat(rate);
    const auto periodForFrames = [rate](UINT32 frames) {
        return static_cast<REFERENCE_TIME>((10000000ULL * frames + rate / 2) / rate);
    };
    auto initialize = [&](REFERENCE_TIME period) {
        return client_->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
            period, period, &format.Format, nullptr);
    };

    activate();
    // At 44.1 kHz, rounding 3 ms to 132 frames would request less than the 3 ms device minimum.
    const auto requestedPeriod = std::max(periodForFrames(requestedFrames),
        static_cast<REFERENCE_TIME>(periodMs) * 10000);
    HRESULT result = initialize(requestedPeriod);
    if (result == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
        UINT32 aligned = 0;
        check(client_->GetBufferSize(&aligned), "Aligned buffer size");
        activate();
        result = initialize(periodForFrames(aligned));
    }
    if (result == AUDCLNT_E_INVALID_DEVICE_PERIOD || result == AUDCLNT_E_BUFFER_SIZE_ERROR)
        throw AudioFailure{result, "Balance rejected buffer period; select a longer period in Balance Revival"};
    const bool capture = direction == eCapture;
    switch (result) {
    case AUDCLNT_E_DEVICE_IN_USE:
        throw AudioFailure{result, capture
            ? "Balance input is busy; stop other audio streams using it and retry"
            : "Balance output is busy; stop other audio streams using it and retry"};
    case AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED:
        throw AudioFailure{result, capture
            ? "Exclusive mode is disabled for Balance input in Windows sound settings"
            : "Exclusive mode is disabled for Balance output in Windows sound settings"};
    case AUDCLNT_E_UNSUPPORTED_FORMAT:
        throw AudioFailure{result, capture
            ? "Balance input rejected PCM 24/32; stop other Balance streams and check the sample rate"
            : "Balance output rejected PCM 24/32; stop other Balance streams and check the sample rate"};
    default:
        break;
    }
    check(result, capture ? "Initialize Balance input" : "Initialize Balance output");
    check(client_->SetEventHandle(ready()), "Set audio event");
    UINT32 frames = 0;
    check(client_->GetBufferSize(&frames), "Get audio buffer size");
    return frames;
}

void Endpoint::start()
{
    check(client_->Start(), "Start WASAPI stream");
    started_ = true;
}

} // namespace balance
