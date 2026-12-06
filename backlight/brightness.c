/*
 * elish brightness: a touch-friendly window to set the panel backlight through
 * elishbl.sys (\\.\ElishBacklight).  Windows' own brightness slider needs a
 * display driver, which this port does not have yet.
 *
 *   brightness.exe            window with a slider and big -/+ buttons
 *   brightness.exe <0-100>    set the level and exit (for shortcuts/scripts)
 */
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commctrl.h>
#include <stdlib.h>
#include <wchar.h>

#define FILE_DEVICE_ELISHBL 0x8B11
#define IOCTL_ELISHBL_SET CTL_CODE(FILE_DEVICE_ELISHBL, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_ELISHBL_GET CTL_CODE(FILE_DEVICE_ELISHBL, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define ELISHBL_MAX 2047

typedef struct { ULONG Level, LastStatus, FwRevision, LastIrq; } ELISHBL_STATE;

static HWND gSlider, gText;

/* Percent <-> KTZ8866 level.  Quadratic, so the low end is usable; 1% is the
 * dimmest step that is still visibly lit (level 0 turns the light off). */
static ULONG ToLevel(int Pct) { return Pct <= 0 ? 0 : 8 + (ULONG)((ELISHBL_MAX - 8) * (double)Pct * Pct / 10000.0); }
static int ToPct(ULONG Level)
{
    int p;
    for (p = 0; p < 100 && ToLevel(p + 1) <= Level; p++) {}
    return p;
}

static BOOL Ioctl(DWORD Code, void *In, DWORD InLen, void *Out, DWORD OutLen, DWORD *Err)
{
    DWORD Got = 0;
    BOOL Ok;
    HANDLE h = CreateFileW(L"\\\\.\\ElishBacklight", GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { *Err = GetLastError(); return FALSE; }
    Ok = DeviceIoControl(h, Code, In, InLen, Out, OutLen, &Got, NULL);
    *Err = Ok ? 0 : GetLastError();
    CloseHandle(h);
    return Ok;
}

static void Apply(int Pct)
{
    WCHAR Msg[128];
    ULONG Level = ToLevel(Pct);
    DWORD Err;
    if (Ioctl(IOCTL_ELISHBL_SET, &Level, sizeof(Level), NULL, 0, &Err))
        swprintf(Msg, 128, L"亮度 %d%%", Pct);                       /* 亮度 n% */
    else
        swprintf(Msg, 128, L"设置失败，错误 %lu", Err);  /* 设置失败，错误 n */
    SetWindowTextW(gText, Msg);
}

static LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE: {
        HFONT f = CreateFontW(-40, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        ELISHBL_STATE s = { 0 };
        DWORD Err;
        HWND b1, b2;
        int Pct = 50;
        gText = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTER, 20, 20, 760, 60, w, NULL, NULL, NULL);
        gSlider = CreateWindowW(TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
            20, 100, 760, 90, w, (HMENU)10, NULL, NULL);
        b1 = CreateWindowW(L"BUTTON", L"−", WS_CHILD | WS_VISIBLE, 20, 210, 360, 110, w, (HMENU)11, NULL, NULL);
        b2 = CreateWindowW(L"BUTTON", L"+", WS_CHILD | WS_VISIBLE, 420, 210, 360, 110, w, (HMENU)12, NULL, NULL);
        SendMessageW(gText, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(b1, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(b2, WM_SETFONT, (WPARAM)f, TRUE);
        SendMessageW(gSlider, TBM_SETRANGE, TRUE, MAKELPARAM(1, 100));
        SendMessageW(gSlider, TBM_SETTHUMBLENGTH, 70, 0);
        if (Ioctl(IOCTL_ELISHBL_GET, NULL, 0, &s, sizeof(s), &Err)) {
            if (s.Level) Pct = ToPct(s.Level);
            if (s.LastStatus != 0) {
                WCHAR Msg[128];   /* 背光驱动没有就绪 */
                swprintf(Msg, 128, L"背光驱动没有就绪 (0x%08lX, fw 0x%lX)", s.LastStatus, s.FwRevision);
                SetWindowTextW(gText, Msg);
            }
        } else {
            WCHAR Msg[128];       /* 找不到背光驱动 */
            swprintf(Msg, 128, L"找不到背光驱动 (%lu)", Err);
            SetWindowTextW(gText, Msg);
        }
        SendMessageW(gSlider, TBM_SETPOS, TRUE, Pct);
        return 0;
    }
    case WM_HSCROLL:
        if ((HWND)lp == gSlider) Apply((int)SendMessageW(gSlider, TBM_GETPOS, 0, 0));
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == 11 || LOWORD(wp) == 12) {
            int p = (int)SendMessageW(gSlider, TBM_GETPOS, 0, 0) + (LOWORD(wp) == 12 ? 10 : -10);
            p = p < 1 ? 1 : p > 100 ? 100 : p;
            SendMessageW(gSlider, TBM_SETPOS, TRUE, p);
            Apply(p);
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    WNDCLASSW wc = { 0 };
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES };
    MSG msg;
    HWND w;
    RECT r = { 0, 0, 800, 340 };
    (void)prev;

    if (cmd && *cmd) {
        int p = _wtoi(cmd);
        ULONG Level = ToLevel(p < 0 ? 0 : p > 100 ? 100 : p);
        DWORD Err;
        return Ioctl(IOCTL_ELISHBL_SET, &Level, sizeof(Level), NULL, 0, &Err) ? 0 : (int)Err;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    InitCommonControlsEx(&icc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"ElishBrightness";
    RegisterClassW(&wc);
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    w = CreateWindowW(L"ElishBrightness", L"屏幕亮度", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    ShowWindow(w, show);
    while (GetMessageW(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
