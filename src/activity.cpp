#include "activity.hpp"
static nt::Activity activity;
static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if(msg==WM_INPUT) {
        // Request only the header, never the payload containing scan codes/keys.
        RAWINPUTHEADER header{};
        UINT size=sizeof(header);
        if(GetRawInputData(reinterpret_cast<HRAWINPUT>(lp),RID_HEADER,&header,&size,
                           sizeof(header))==sizeof(header) && header.dwType==RIM_TYPEKEYBOARD)
            activity.signal();
    } else if(msg==WM_TIMER) {
        activity.heartbeat();
    } else if(msg==WM_DESTROY) {
        KillTimer(hwnd,1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int show) {
    WNDCLASSW wc{};
    wc.lpfnWndProc=procedure;
    wc.hInstance=instance;
    wc.lpszClassName=L"NoisyTyping.Activity";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hbrBackground=GetSysColorBrush(COLOR_WINDOW);
    if(!RegisterClassW(&wc)) return 1;
    HWND w=CreateWindowW(wc.lpszClassName,L"NoisyTyping  |  키보드 활동 감지",
        WS_OVERLAPPED|WS_SYSMENU|WS_MINIMIZEBOX,CW_USEDEFAULT,CW_USEDEFAULT,
        510,182,nullptr,nullptr,instance,nullptr);
    RAWINPUTDEVICE kb{1,6,RIDEV_INPUTSINK,w};
    if (lstrcmpW(args,L"--self-test")==0) {
        // No message loop, no hardware events dispatched or generated.
        if(!w || !activity.expires || !RegisterRawInputDevices(&kb,1,sizeof(kb))) return 2;
        kb.dwFlags=RIDEV_REMOVE;
        kb.hwndTarget=nullptr;
        bool removed=RegisterRawInputDevices(&kb,1,sizeof(kb))!=FALSE;
        DestroyWindow(w);
        return removed ? 0 : 3;
    }
    if(!w || !activity.expires || !RegisterRawInputDevices(&kb,1,sizeof(kb))) {
        MessageBoxW(nullptr,L"키보드 활동 감지를 시작하지 못했습니다.",L"NoisyTyping",MB_OK);
        return 1;
    }
    CreateWindowW(L"STATIC",
        L"키보드 활동 감지 중  ·  창을 닫으면 종료됩니다.\n\n"
        L"다른 앱 사용 중에도 최근 활동 여부만 로컬 필터에 전달합니다.\n"
        L"키 값이나 입력 내용은 읽거나 기록하지 않습니다.\n"
        L"OBS 필터에서 ‘키보드 보조’를 켜세요.",
        WS_CHILD|WS_VISIBLE,18,14,466,116,w,nullptr,instance,nullptr);
    if(!SetTimer(w,1,150,nullptr)) return 1;
    activity.heartbeat();
    ShowWindow(w,show);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0) DispatchMessageW(&msg);
    return 0;
}
