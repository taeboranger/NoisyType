#pragma once
#include <windows.h>
namespace nt {
// Local to this logon session. Coarse activity and liveness expiry only.
struct Activity {
    HANDLE handle = CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,16,
                                        L"Local\\NoisyTyping.Activity.v2");
    volatile LONG64* expires = handle ? static_cast<volatile LONG64*>(
        MapViewOfFile(handle,FILE_MAP_WRITE,0,0,16)) : nullptr;
    Activity() = default;
    Activity(const Activity&) = delete;
    ~Activity() {
        if (expires) UnmapViewOfFile(const_cast<LONG64*>(expires));
        if (handle) CloseHandle(handle);
    }
    LONG64 slot() const {return LONG64(GetTickCount64()/100);}
    void signal() {if (expires) InterlockedExchange64(expires,slot()+3);}
    void heartbeat() {if (expires) InterlockedExchange64(expires+1,slot()+6);}
    bool connected() const {
        if (!expires) return false;
        auto left=InterlockedCompareExchange64(expires+1,0,0)-slot();
        return left>0 && left<=6;
    }
    bool recent() const {
        if (!expires) return false;
        auto left=InterlockedCompareExchange64(expires,0,0)-slot();
        return left>0 && left<=3;
    }
};
}
