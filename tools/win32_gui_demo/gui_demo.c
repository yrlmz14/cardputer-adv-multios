/* Freestanding 32-bit Win32 GUI PE32 Demo for Cardputer ADV (320x240 ILI9341) */
typedef unsigned int   DWORD;
typedef unsigned short WORD;
typedef int            BOOL;
typedef void*          HANDLE;
typedef struct { int left, top, right, bottom; } RECT;

__declspec(dllimport) void __stdcall ExitProcess(DWORD code);
__declspec(dllimport) HANDLE __stdcall CreateWindowExA(
    DWORD ex, const char *cls, const char *title, DWORD style,
    int x, int y, int w, int h, HANDLE parent, HANDLE menu, HANDLE inst, void *param);
__declspec(dllimport) HANDLE __stdcall GetDC(HANDLE hwnd);
__declspec(dllimport) int    __stdcall ReleaseDC(HANDLE hwnd, HANDLE hdc);
__declspec(dllimport) HANDLE __stdcall CreateSolidBrush(DWORD colorref);
__declspec(dllimport) int    __stdcall FillRect(HANDLE hdc, const RECT *rc, HANDLE hbr);
__declspec(dllimport) DWORD  __stdcall SetTextColor(HANDLE hdc, DWORD colorref);
__declspec(dllimport) DWORD  __stdcall SetBkColor(HANDLE hdc, DWORD colorref);
__declspec(dllimport) BOOL   __stdcall TextOutA(HANDLE hdc, int x, int y, const char *s, int len);
__declspec(dllimport) DWORD  __stdcall SetPixel(HANDLE hdc, int x, int y, DWORD colorref);
__declspec(dllimport) int    __stdcall MessageBoxA(HANDLE hwnd, const char *text, const char *cap, DWORD type);
__declspec(dllimport) BOOL   __stdcall DeleteObject(HANDLE obj);

#define RGB(r,g,b) ((DWORD)(((r)&0xFF)|(((g)&0xFF)<<8)|(((b)&0xFF)<<16)))

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

void __stdcall WinMainCRTStartup(void)
{
    HANDLE hwnd = CreateWindowExA(0, "ADVWin", "Cardputer ADV - Win32 GDI Demo",
                                  0, 10, 10, 300, 220, 0, 0, 0, 0);
    HANDLE hdc = GetDC(hwnd);

    /* Draw a small 3-bar status chart using GDI FillRect */
    HANDLE br1 = CreateSolidBrush(RGB(24, 32, 48));
    RECT panel = { 20, 36, 300, 198 };
    FillRect(hdc, &panel, br1);

    SetBkColor(hdc, RGB(24, 32, 48));
    SetTextColor(hdc, RGB(80, 240, 120));
    const char *t1 = "Real 32-bit PE32 GDI App on ESP32-S3!";
    TextOutA(hdc, 28, 44, t1, slen(t1));

    SetTextColor(hdc, RGB(255, 220, 80));
    const char *t2 = "0 PSRAM | 160 KB Segmented Arena";
    TextOutA(hdc, 28, 58, t2, slen(t2));

    /* Draw a gradient strip with SetPixel */
    for (int x = 0; x < 240; x++) {
        for (int y = 0; y < 8; y++) {
            SetPixel(hdc, 36 + x, 178 + y, RGB(x, 255 - x, 200));
        }
    }

    /* Pop up a classic Win32 MessageBoxA */
    MessageBoxA(hwnd, "Win32 GDI + User32 HLE works!", "Win32 HLE (0-PSRAM)", 0);

    DeleteObject(br1);
    ReleaseDC(hwnd, hdc);
    ExitProcess(0);
}
