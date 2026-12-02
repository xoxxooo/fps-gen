#pragma once
#include "veyra/gfx/PushAmdAdl.h"
#include <windows.h>
#include <algorithm>
#include <cwchar>

namespace veyra::gfx {
// Read-only variable-refresh state for the monitor showing the app window.
// The display driver's FreeSync query can say whether the current mode is
// eligible and whether FreeSync is enabled; it cannot report active scanning.
struct VrrState {
    bool known=false;
    bool supportsVrr=false;
    bool currentlyCapable=false;
    bool requested=false;
    bool enabled=false;
    bool simulated=false;
    bool amd=false;
    bool operator==(const VrrState&)const=default;
};

constexpr bool vrrPresentationAvailable(const VrrState& state){
    return state.enabled||state.requested;
}

// 0 unknown, 1 unsupported, 2 supported but unavailable in this mode,
// 3 FreeSync may be requested, 4 a test override reports it active.
constexpr unsigned vrrLevel(const VrrState& state){
    if(!state.known)return 0;
    if(state.enabled)return 4;
    if(vrrPresentationAvailable(state))return 3;
    if(state.supportsVrr||state.currentlyCapable)return 2;
    return 1;
}

constexpr VrrState vrrFromFreeSync(const PushFreeSync& answer){
    VrrState state;
    if(!answer.answered)return state;
    state.known=true;
    state.amd=true;
    state.supportsVrr=answer.supported;
    state.currentlyCapable=answer.usableInMode;
    state.requested=answer.switchedOn;
    return state;
}

inline VrrState queryVrr(HWND window){
    // Test hook (VEYRA_TEST_VRR_LEVEL=0..4) for presentation-rule coverage.
    static const int testLevel=[]{wchar_t value[4]{};return GetEnvironmentVariableW(L"VEYRA_TEST_VRR_LEVEL",value,4)?std::clamp(_wtoi(value),0,4):-1;}();
    if(testLevel>=0){
        VrrState state;
        state.simulated=true;
        state.known=testLevel>0;
        state.supportsVrr=testLevel>=2;
        state.currentlyCapable=testLevel>=3;
        state.requested=testLevel>=3;
        state.enabled=testLevel>=4;
        return state;
    }
    if(!window)return {};
    MONITORINFOEXW monitor{};
    monitor.cbSize=sizeof(monitor);
    if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor))return {};
    const auto answer=queryAmdFreeSync(monitor.szDevice);
    return answer?vrrFromFreeSync(*answer):VrrState{};
}
}
