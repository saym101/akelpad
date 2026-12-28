#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <wchar.h>
#include "../../Coder/Source/AkelDLL.h"

#define DLLA_RUNFILE 1

static HINSTANCE hInstanceDLL = NULL;
static HWND hMainWnd = NULL;
static BOOL bInitCommon = FALSE;

static BOOL IsExtCallParamValid(LPARAM lParam, int nIndex)
{
    if (lParam && *((INT_PTR *)lParam) >= (INT_PTR)((nIndex + 1) * sizeof(INT_PTR)))
        return TRUE;
    return FALSE;
}

static INT_PTR GetExtCallParam(LPARAM lParam, int nIndex)
{
    if (lParam && *((INT_PTR *)lParam) >= (INT_PTR)((nIndex + 1) * sizeof(INT_PTR)))
        return *(((INT_PTR *)lParam) + nIndex);
    return 0;
}

static void DoRunFile(void)
{
    const wchar_t *file;
    wchar_t path[MAX_PATH];
    wchar_t dir[MAX_PATH];
    BOOL modified;
    int answer;
    HINSTANCE hinst;
    int i, lastSlash = -1;

    file = (const wchar_t *)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_FILEW, 0);
    if (!file || !*file) {
        MessageBoxW(hMainWnd, L"Сначала сохраните файл.", L"Запуск файла", MB_OK | MB_ICONINFORMATION);
        return;
    }
    lstrcpynW(path, file, MAX_PATH);

    modified = (BOOL)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_MODIFIED, 0);
    if (modified) {
        answer = MessageBoxW(hMainWnd, L"Файл изменён. Сохранить перед запуском?", L"Запуск файла",
                             MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDCANCEL) return;
        if (answer == IDYES) {
            SendMessageW(hMainWnd, WM_COMMAND, (WPARAM)4105 /* IDM_FILE_SAVE */, 0);
            modified = (BOOL)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_MODIFIED, 0);
            if (modified) return;
            file = (const wchar_t *)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_FILEW, 0);
            if (!file || !*file) return;
            lstrcpynW(path, file, MAX_PATH);
        }
    }

    for (i = 0; path[i]; i++) {
        if (path[i] == L'\\' || path[i] == L'/') lastSlash = i;
    }
    if (lastSlash >= 0) {
        memcpy(dir, path, (size_t)lastSlash * sizeof(wchar_t));
        dir[lastSlash] = 0;
    } else {
        dir[0] = 0;
    }

    hinst = ShellExecuteW(hMainWnd, L"open", path, NULL, dir[0] ? dir : NULL, SW_SHOWNORMAL);
    if ((INT_PTR)hinst <= 32) {
        wchar_t msg[MAX_PATH + 128];
        wsprintfW(msg, L"Не удалось открыть файл в связанной программе.\n\n%s", path);
        MessageBoxW(hMainWnd, msg, L"Запуск файла", MB_OK | MB_ICONWARNING);
    }
}

void __declspec(dllexport) DllAkelPadID(PLUGINVERSION *pv)
{
    pv->dwAkelDllVersion = AKELDLL;
    pv->dwExeMinVersion3x = MAKE_IDENTIFIER(-1, -1, -1, -1);
    pv->dwExeMinVersion4x = MAKE_IDENTIFIER(4, 9, 7, 0);
    pv->pPluginName = "RunFile";
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        hInstanceDLL = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    }
    return TRUE;
}

void __declspec(dllexport) Main(PLUGINDATA *pd)
{
    pd->dwSupport |= PDS_SUPPORTALL;
    if (pd->dwSupport & PDS_GETSUPPORT) return;

    if (!bInitCommon) {
        bInitCommon = TRUE;
        hInstanceDLL = pd->hInstanceDLL;
        hMainWnd = pd->hMainWnd;
    }

    if (pd->lParam) {
        INT_PTR nAction = IsExtCallParamValid(pd->lParam, 1) ? GetExtCallParam(pd->lParam, 1) : 0;
        if (nAction == DLLA_RUNFILE) DoRunFile();
        pd->nUnload = UD_NONUNLOAD_UNCHANGE;
        return;
    }
    pd->nUnload = UD_NONUNLOAD_ACTIVE;
}
