/*
 * Interactive 32-bit Win32 GUI Calculator for Cardputer ADV Multi-OS (0-PSRAM)
 * Zero-CRT freestanding PE32 (~4 KB!) compiled with:
 *   i686-w64-mingw32-gcc -O2 -s -nostdlib -e _WinMain@16 -mwindows calc.c -lgdi32 -luser32 -lkernel32 -o win32_calc.exe
 */
#include <windows.h>

static int my_strlen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void fmt_num(char *dst, long v)
{
    char tmp[16];
    int n = 0, neg = 0;
    if (v < 0) { neg = 1; v = -v; }
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 14) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    int p = 0;
    if (neg) dst[p++] = '-';
    while (n > 0) dst[p++] = tmp[--n];
    dst[p] = '\0';
}

static void draw_calc(HDC hdc, long acc, long cur, char op, int has_cur, char last_key)
{
    HBRUSH br_lcd = CreateSolidBrush(RGB(220, 240, 210));
    HBRUSH br_btn = CreateSolidBrush(RGB(212, 208, 200));
    HBRUSH br_hi  = CreateSolidBrush(RGB(120, 200, 255));
    HBRUSH br_op  = CreateSolidBrush(RGB(240, 210, 140));

    RECT lcd = { 32, 36, 288, 68 };
    FillRect(hdc, &lcd, br_lcd);
    SetBkColor(hdc, RGB(220, 240, 210));
    SetTextColor(hdc, RGB(0, 40, 0));

    char disp[32], n1[16], n2[16];
    int p = 0;
    if (op) {
        fmt_num(n1, acc);
        fmt_num(n2, has_cur ? cur : 0);
        for (int i = 0; n1[i]; i++) disp[p++] = n1[i];
        disp[p++] = ' '; disp[p++] = op; disp[p++] = ' ';
        for (int i = 0; n2[i]; i++) disp[p++] = n2[i];
        disp[p] = '\0';
    } else {
        fmt_num(disp, has_cur ? cur : acc);
    }
    TextOutA(hdc, 40, 48, disp, my_strlen(disp));

    static const char keys[4][4] = {
        {'7','8','9','/'},
        {'4','5','6','*'},
        {'1','2','3','-'},
        {'C','0','=','+'}
    };
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int x = 32 + c * 64;
            int y = 78 + r * 34;
            RECT b = { x, y, x + 56, y + 28 };
            char k = keys[r][c];
            int is_hi = (k == last_key);
            int is_op = (c == 3 || k == '=' || k == 'C');
            FillRect(hdc, &b, is_hi ? br_hi : (is_op ? br_op : br_btn));
            SetBkColor(hdc, is_hi ? RGB(120, 200, 255) : (is_op ? RGB(240, 210, 140) : RGB(212, 208, 200)));
            SetTextColor(hdc, RGB(0, 0, 0));
            char lbl[2] = { k, 0 };
            TextOutA(hdc, x + 25, y + 10, lbl, 1);
        }
    }

    SetBkColor(hdc, RGB(192, 192, 192));
    SetTextColor(hdc, RGB(40, 40, 40));
    const char *hint = "Keys: 0-9 + - * / = C | q/Esc: Exit";
    TextOutA(hdc, 36, 214, hint, my_strlen(hint));

    DeleteObject(br_lcd);
    DeleteObject(br_btn);
    DeleteObject(br_hi);
    DeleteObject(br_op);
}

static long apply_op(long a, long b, char op)
{
    if (op == '+') return a + b;
    if (op == '-') return a - b;
    if (op == '*') return a * b;
    if (op == '/') return (b != 0) ? (a / b) : 0;
    return b;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    (void)hInst; (void)hPrev; (void)lpCmd; (void)nShow;
    HWND hwnd = CreateWindowExA(0, "STATIC", "Cardputer ADV - Win32 Calc",
                                WS_OVERLAPPEDWINDOW, 20, 10, 280, 220,
                                NULL, NULL, hInst, NULL);
    HDC hdc = GetDC(hwnd);

    long acc = 0, cur = 0;
    char op = 0;
    int has_cur = 0;
    draw_calc(hdc, acc, cur, op, has_cur, 0);

    MSG msg;
    while (GetMessageA(&msg, hwnd, 0, 0) > 0) {
        if (msg.message == WM_CHAR) {
            char ch = (char)msg.wParam;
            if (ch == 'q' || ch == 'Q') {
                break;
            } else if (ch >= '0' && ch <= '9') {
                cur = cur * 10 + (ch - '0');
                has_cur = 1;
            } else if (ch == '+' || ch == '-' || ch == '*' || ch == '/') {
                if (has_cur) {
                    acc = op ? apply_op(acc, cur, op) : cur;
                    cur = 0;
                    has_cur = 0;
                }
                op = ch;
            } else if (ch == '=' || ch == '\n' || ch == '\r') {
                if (op && has_cur) {
                    acc = apply_op(acc, cur, op);
                } else if (has_cur) {
                    acc = cur;
                }
                cur = 0;
                op = 0;
                has_cur = 0;
                ch = '=';
            } else if (ch == 'c' || ch == 'C') {
                acc = cur = 0;
                op = 0;
                has_cur = 0;
                ch = 'C';
            }
            draw_calc(hdc, acc, cur, op, has_cur, ch);
        }
    }

    ReleaseDC(hwnd, hdc);
    ExitProcess((UINT)acc);
    return (int)acc;
}
