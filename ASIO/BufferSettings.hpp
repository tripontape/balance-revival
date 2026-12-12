#pragma once

#include <windows.h>

namespace balance {

inline constexpr DWORD MinimumBufferPeriodMs = 3;
inline constexpr DWORD MediumBufferPeriodMs = 5;
inline constexpr DWORD DefaultBufferPeriodMs = 10;

constexpr DWORD effectiveBufferPeriod(DWORD rate, DWORD periodMs)
{
    return periodMs < MediumBufferPeriodMs && rate != 48000 ? MediumBufferPeriodMs : periodMs;
}

constexpr UINT32 bufferFrameCount(DWORD rate, DWORD periodMs)
{
    return (rate * periodMs + 500u) / 1000u;
}

DWORD loadBufferPeriod();
INT_PTR showBufferPanel(HWND owner, DWORD rate, DWORD& period);

} // namespace balance
