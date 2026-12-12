#pragma once

#include <windows.h>
#include "asiosys.h"
#include "asio.h"
#include "iasiodrv.h"

inline constexpr CLSID BalanceClass{
    0xD4EEA091, 0x6B46, 0x4408, {0x93, 0xA0, 0xFC, 0x03, 0x85, 0x15, 0xFA, 0x27}
};
inline constexpr char BalanceName[] = "Balance Revival";
inline constexpr wchar_t BalanceClassString[] = L"{D4EEA091-6B46-4408-93A0-FC038515FA27}";
