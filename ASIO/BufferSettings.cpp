#include "BufferSettings.hpp"
#include "BufferPanelIds.h"

#include <algorithm>
#include <array>
#include <cwchar>

namespace balance {
namespace {

constexpr wchar_t SettingsKey[] = L"Software\\Balance Revival";
constexpr wchar_t PeriodValue[] = L"BufferPeriodMs";
constexpr std::array<DWORD, 4> Periods{MinimumBufferPeriodMs, 4, MediumBufferPeriodMs, DefaultBufferPeriodMs};

struct DialogState {
    HMODULE module;
    DWORD rate;
    DWORD period;
};

INT_PTR CALLBACK bufferDialog(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INITDIALOG) {
        auto* state = reinterpret_cast<DialogState*>(lParam);
        SetWindowLongPtrW(window, DWLP_USER, lParam);
        const HWND choices = GetDlgItem(window, IDC_BUFFER_PERIOD);
        LRESULT selected = 0;
        const auto current = effectiveBufferPeriod(state->rate, state->period);
        for (const auto period : Periods) {
            if (effectiveBufferPeriod(state->rate, period) != period) continue;
            wchar_t label[64]{}, suffix[24]{};
            if (period < MediumBufferPeriodMs)
                LoadStringW(state->module, IDS_EXPERIMENTAL, suffix, static_cast<int>(std::size(suffix)));
            std::swprintf(label, std::size(label), L"%lu ms / %u%ls", period,
                bufferFrameCount(state->rate, period), suffix);
            const LRESULT item = SendMessageW(choices, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
            if (item < 0 || SendMessageW(choices, CB_SETITEMDATA, item, period) == CB_ERR) {
                EndDialog(window, -1);
                return TRUE;
            }
            if (period == current) selected = item;
        }
        SendMessageW(choices, CB_SETCURSEL, selected, 0);
        return TRUE;
    }

    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wParam) == IDCANCEL) {
        EndDialog(window, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wParam) != IDOK) return FALSE;

    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(window, DWLP_USER));
    const HWND choices = GetDlgItem(window, IDC_BUFFER_PERIOD);
    const LRESULT selected = SendMessageW(choices, CB_GETCURSEL, 0, 0);
    if (!state || selected == CB_ERR) return TRUE;
    const LRESULT data = SendMessageW(choices, CB_GETITEMDATA, selected, 0);
    if (data == CB_ERR) return TRUE;
    const auto period = static_cast<DWORD>(data);
    if (period != effectiveBufferPeriod(state->rate, state->period)) {
        const LSTATUS status = RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, PeriodValue,
            REG_DWORD, &period, sizeof(period));
        if (status != ERROR_SUCCESS) {
            wchar_t error[160]{};
            LoadStringW(state->module, IDS_SAVE_FAILED, error, static_cast<int>(std::size(error)));
            MessageBoxW(window, error, L"Balance Revival", MB_OK | MB_ICONERROR);
            return TRUE;
        }
        state->period = period;
    }
    EndDialog(window, IDOK);
    return TRUE;
}

} // namespace

DWORD loadBufferPeriod()
{
    DWORD period = 0, size = sizeof(period);
    const auto status = RegGetValueW(HKEY_CURRENT_USER, SettingsKey, PeriodValue,
        RRF_RT_REG_DWORD, nullptr, &period, &size);
    if (status == ERROR_SUCCESS && std::find(Periods.begin(), Periods.end(), period) != Periods.end()) {
        return period;
    }
    return DefaultBufferPeriodMs;
}

INT_PTR showBufferPanel(HWND owner, DWORD rate, DWORD& period)
{
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, SettingsKey, &module)) return -1;
    DialogState state{module, rate, period};
    if (!IsWindow(owner)) owner = GetActiveWindow();
    const INT_PTR result = DialogBoxParamW(module, MAKEINTRESOURCEW(IDD_BUFFER_PANEL), owner,
        bufferDialog, reinterpret_cast<LPARAM>(&state));
    if (result == IDOK) period = state.period;
    return result;
}

} // namespace balance
