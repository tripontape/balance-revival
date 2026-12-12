#pragma once

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <ks.h>
#include <ksmedia.h>
#include <cstdint>
#include <utility>

namespace balance {

template<typename T> class ComPtr {
    T* value_ = nullptr;
public:
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ~ComPtr() { reset(); }
    void reset() { if (auto* old = std::exchange(value_, nullptr)) old->Release(); }
    T* operator->() const { return value_; }
    T** put() { reset(); return &value_; }
    void** out() { return reinterpret_cast<void**>(put()); }
    T* detach() { return std::exchange(value_, nullptr); }
};

class Event {
    HANDLE value_;
public:
    explicit Event(bool manual = false) : value_(CreateEventW(nullptr, manual, FALSE, nullptr)) {}
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
    ~Event() { if (value_) CloseHandle(value_); }
    HANDLE get() const { return value_; }
};

struct AudioFailure {
    HRESULT code;
    const char* operation;
};

inline void check(HRESULT hr, const char* operation)
{
    if (FAILED(hr)) throw AudioFailure{hr, operation};
}

class ComScope {
    HRESULT result_ = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
public:
    explicit ComScope(bool allowSta = false)
    {
        if (!(allowSta && result_ == RPC_E_CHANGED_MODE)) check(result_, "CoInitializeEx");
    }
    ~ComScope() { if (SUCCEEDED(result_)) CoUninitialize(); }
};

void findEndpoint(EDataFlow flow, ComPtr<IMMDevice>& endpoint);
WAVEFORMATEXTENSIBLE stereoFormat(DWORD rate);

class Endpoint {
    Event event_;
    ComPtr<IAudioClient> client_;
    bool started_ = false;
public:
    ~Endpoint() { if (started_) client_->Stop(); }
    UINT32 open(EDataFlow direction, DWORD rate, UINT32 requestedFrames, DWORD periodMs);
    void start();
    IAudioClient* client() const { return client_.operator->(); }
    HANDLE ready() const { return event_.get(); }
};

} // namespace balance
