// SPDX-License-Identifier: BSD-2-Clause-Patent
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfg.h>
#include <cfgmgr32.h>
#include <shellapi.h>
#include <wchar.h>

static const WCHAR consoleTitle[] = L"WoA Round 3 Command Prompt";
static const WCHAR desktopClass[] = L"Hg680kdDesktop";
static const WCHAR barClass[] = L"Hg680kdTaskbar";
static const struct {
    const WCHAR *label;
    const WCHAR *path;
    const WCHAR *directory;
    const WCHAR *arguments;
} apps[] = {
    {L"File Explorer", L"%SystemDrive%\\Program Files\\Explorer++\\Explorer++.exe",
     L"%SystemDrive%\\Program Files\\Explorer++", L"%SystemDrive%\\"},
    {L"Task Manager", L"%SystemRoot%\\System32\\Taskmgr.exe", L"%SystemRoot%\\System32", L""},
    {L"CPU-Z ARM64", L"%SystemDrive%\\Program Files\\CPU-Z-ARM64\\cpuz_arm64.exe",
     L"%SystemDrive%\\Program Files\\CPU-Z-ARM64", L""},
};

enum { APP_COUNT = ARRAYSIZE(apps), APP_FIRST = 100, CMD_BUTTON = APP_FIRST + APP_COUNT,
       BAR_HEIGHT = 44 };
static HWND desktop, bar, clockLabel;
static HICON appIcons[APP_COUNT];

static BOOL CALLBACK find_console_window(HWND window, LPARAM result)
{
    WCHAR type[64], title[128];
    GetClassNameW(window, type, ARRAYSIZE(type));
    GetWindowTextW(window, title, ARRAYSIZE(title));
    if (wcscmp(type, L"ConsoleWindowClass") == 0 && wcsstr(title, consoleTitle)) {
        *(HWND *)result = window;
        return FALSE;
    }
    return TRUE;
}

static HWND find_console(void)
{
    HWND console = NULL;
    EnumWindows(find_console_window, (LPARAM)&console);
    return console;
}

static BOOL controller_started(WCHAR *instance)
{
    DEVINST node;
    ULONG status, problem;
    return CM_Locate_DevNodeW(&node, instance, CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS &&
           CM_Get_DevNode_Status(&status, &problem, node, 0) == CR_SUCCESS &&
           (status & DN_STARTED) && !(status & DN_HAS_PROBLEM);
}

static DWORD WINAPI wait_for_usb(void *unused)
{
    (void)unused;
    WCHAR dedicated[] = L"ACPI\\HISI0320\\0";
    WCHAR otg[] = L"ACPI\\HISI0320\\1";
    for (int attempt = 0; attempt < 45; ++attempt) {
        if (controller_started(dedicated) && controller_started(otg))
            return 0;
        Sleep(1000);
    }
    return 1;
}

static void expand(const WCHAR *value, WCHAR result[MAX_PATH])
{
    DWORD length = ExpandEnvironmentStringsW(value, result, MAX_PATH);
    if (!length || length > MAX_PATH)
        result[0] = L'\0';
}

static void launch(HWND owner, int item)
{
    if (item == CMD_BUTTON) {
        HWND console = find_console();
        if (console) {
            ShowWindow(console, SW_RESTORE);
            SetForegroundWindow(console);
        } else {
            ShellExecuteW(owner, L"open", L"cmd.exe", NULL, NULL, SW_SHOWNORMAL);
        }
        return;
    }
    int index = item - APP_FIRST;
    if (index < 0 || index >= APP_COUNT)
        return;

    WCHAR path[MAX_PATH], directory[MAX_PATH], args[MAX_PATH];
    expand(apps[index].path, path);
    expand(apps[index].directory, directory);
    expand(apps[index].arguments, args);
    STARTUPINFOW startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION process;
    WCHAR command[2 * MAX_PATH + 8];
    wsprintfW(command, L"\"%s\" %s", path, args);
    if (CreateProcessW(path, command, NULL, NULL, FALSE, 0, NULL, directory, &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return;
    }
    WCHAR error[128];
    wsprintfW(error, L"Could not launch %s (Win32 error %lu).", apps[index].label, GetLastError());
    MessageBoxW(owner, error, L"WoA Round 3", MB_OK | MB_ICONERROR);
}

static HWND button(HWND owner, int id, const WCHAR *label, int x, int y, int w, int h, DWORD style)
{
    HWND control = CreateWindowW(L"BUTTON", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
                                 x, y, w, h, owner, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(control, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    return control;
}

static void resize(void)
{
    int width = GetSystemMetrics(SM_CXSCREEN);
    int height = GetSystemMetrics(SM_CYSCREEN);
    SetWindowPos(desktop, HWND_BOTTOM, 0, 0, width, height, SWP_NOACTIVATE);
    SetWindowPos(bar, HWND_TOPMOST, 0, height - BAR_HEIGHT, width, BAR_HEIGHT, SWP_NOACTIVATE);
    SetWindowPos(clockLabel, NULL, width - 100, 13, 84, 20, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void wallpaper(HWND hwnd)
{
    PAINTSTRUCT paint;
    HDC dc = BeginPaint(hwnd, &paint);
    RECT area;
    GetClientRect(hwnd, &area);
    TRIVERTEX vertices[] = {
        {0, 0, 0x1200, 0x2800, 0x4100, 0},
        {area.right, area.bottom, 0x2000, 0x7000, 0x7700, 0},
    };
    GRADIENT_RECT gradient = {0, 1};
    GradientFill(dc, vertices, 2, &gradient, 1, GRADIENT_FILL_RECT_V);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(244, 249, 253));
    SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    for (int index = 0; index < APP_COUNT; ++index) {
        RECT label = {12, 96 + 100 * index, 132, 116 + 100 * index};
        DrawTextW(dc, apps[index].label, -1, &label, DT_CENTER | DT_SINGLELINE);
    }
    EndPaint(hwnd, &paint);
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_PAINT:
        if (hwnd == desktop) {
            wallpaper(hwnd);
            return 0;
        }
        break;
    case WM_DISPLAYCHANGE:
        if (hwnd == desktop)
            resize();
        return 0;
    case WM_COMMAND:
        if (HIWORD(wparam) == BN_CLICKED)
            launch(hwnd, LOWORD(wparam));
        return 0;
    case WM_TIMER:
        if (hwnd == bar) {
            WCHAR time[32];
            if (GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, NULL, NULL, time, ARRAYSIZE(time)))
                SetWindowTextW(clockLabel, time);
        }
        return 0;
    case WM_CLOSE:
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR args, int show)
{
    (void)previous;
    (void)show;
    BOOL usbReady = TRUE;
    if (wcscmp(args, L"--wait-usb") == 0) {
        HANDLE watcher = CreateThread(NULL, 0, wait_for_usb, NULL, 0, NULL);
        DWORD status = 1;
        usbReady = watcher && WaitForSingleObject(watcher, 45000) == WAIT_OBJECT_0 &&
                   GetExitCodeThread(watcher, &status) && status == 0;
        if (watcher)
            CloseHandle(watcher);
    }
    WNDCLASSW type = {
        .lpfnWndProc = window_proc,
        .hInstance = instance,
        .hCursor = LoadCursorW(NULL, IDC_ARROW),
        .lpszClassName = desktopClass,
    };
    if (!RegisterClassW(&type))
        return 1;
    type.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    type.lpszClassName = barClass;
    if (!RegisterClassW(&type))
        return 1;

    desktop = CreateWindowExW(WS_EX_TOOLWINDOW, desktopClass, L"WoA Desktop", WS_POPUP,
                              0, 0, 0, 0, NULL, NULL, instance, NULL);
    bar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, barClass, L"WoA Taskbar", WS_POPUP,
                          0, 0, 0, 0, NULL, NULL, instance, NULL);
    if (!desktop || !bar)
        return 1;

    for (int index = 0; index < APP_COUNT; ++index) {
        WCHAR path[MAX_PATH];
        expand(apps[index].path, path);
        ExtractIconExW(path, 0, &appIcons[index], NULL, 1);
        if (!appIcons[index])
            appIcons[index] = LoadIconW(NULL, IDI_APPLICATION);
        HWND item = button(desktop, APP_FIRST + index, apps[index].label,
                           45, 42 + 100 * index, 54, 50, BS_ICON);
        SendMessageW(item, BM_SETIMAGE, IMAGE_ICON, (LPARAM)appIcons[index]);
        button(bar, APP_FIRST + index, apps[index].label, 8 + 122 * index, 7, 116, 30, 0);
    }
    button(bar, CMD_BUTTON, L"Command Prompt", 8 + 122 * APP_COUNT, 7, 128, 30, 0);
    if (!usbReady) {
        HWND status = CreateWindowW(L"STATIC", L"Waiting for USB Plug and Play", WS_CHILD | WS_VISIBLE,
                                    525, 14, 220, 20, bar, NULL, instance, NULL);
        SendMessageW(status, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    }
    clockLabel = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT,
                               0, 0, 0, 0, bar, NULL, instance, NULL);
    SendMessageW(clockLabel, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    SetTimer(bar, 1, 1000, NULL);
    resize();
    ShowWindow(desktop, SW_SHOWNOACTIVATE);
    ShowWindow(bar, SW_SHOWNOACTIVATE);
    HWND console = find_console();
    if (console)
        ShowWindow(console, SW_MINIMIZE);

    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        if ((GetAncestor(message.hwnd, GA_ROOT) == desktop && IsDialogMessageW(desktop, &message)) ||
            (GetAncestor(message.hwnd, GA_ROOT) == bar && IsDialogMessageW(bar, &message)))
            continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
