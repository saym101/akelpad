#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#include <oleauto.h>
#include <exdisp.h>
#include <mshtml.h>
#include "../../Coder/Source/AkelDLL.h"
#include "MdRender.h"

#define TIMER_ID_PREVIEW 1
#define DOCK_WIDTH 380
#define DOCK_HEIGHT 600
#define DOCK_RESIZE_EDGE 6
#define DLLA_MDPREVIEW_TOGGLE 1

#ifndef AEM_GETLINENUMBER
#define AEM_GETLINENUMBER (WM_USER + 2105)
#endif
#define AEGL_CARETLINE 3
#define AEGL_UNWRAPLINEFROMRICHOFFSET 21

typedef BOOL (WINAPI *PFN_AtlAxWinInit)(void);
typedef HRESULT (WINAPI *PFN_AtlAxGetControl)(HWND, IUnknown **);

static HINSTANCE hInstanceDLL = NULL;
static HWND hMainWnd = NULL;
static BOOL bInitCommon = FALSE;
static BOOL bInitMain = FALSE;

static HWND hWndDock = NULL;
static HWND hWndAx = NULL;
static DOCK *lpDock = NULL;
static IWebBrowser2 *lpBrowser = NULL;
static HMODULE hAtl = NULL;
static PFN_AtlAxGetControl pAtlAxGetControl = NULL;
static BOOL bNavigated = FALSE;
static BOOL bDockShown = FALSE;
static HWND hLastEdit = NULL;
static HWND hActiveEdit = NULL;
static DWORD dwLastHash = 0;
static BOOL bLastMd = FALSE;
static int nLastCaretLine = -1;
static BOOL bNeedScroll = FALSE;
static BOOL bPreviewEnabled = FALSE;
static BOOL bEmbedded = FALSE;

static void InitCommon(PLUGINDATA *pd);
static void InitMain(void);
static void UninitMain(void);
static BOOL CreateDock(void);
static BOOL EnsureBrowser(void);
static BOOL ShowHtml(const wchar_t *html);
static void UpdatePreview(void);

void __declspec(dllexport) DllAkelPadID(PLUGINVERSION *pv)
{
    pv->dwAkelDllVersion = AKELDLL;
    pv->dwExeMinVersion3x = MAKE_IDENTIFIER(-1, -1, -1, -1);
    pv->dwExeMinVersion4x = MAKE_IDENTIFIER(4, 9, 7, 0);
    pv->pPluginName = "MdPreview";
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

static void InitCommon(PLUGINDATA *pd)
{
    bInitCommon = TRUE;
    hInstanceDLL = pd->hInstanceDLL;
    hMainWnd = pd->hMainWnd;
}

static BOOL TailEqualsCI(const wchar_t *path, const wchar_t *suffix)
{
    size_t pl = wcslen(path), sl = wcslen(suffix);
    size_t i;
    if (pl < sl) return FALSE;
    path += pl - sl;
    for (i = 0; i < sl; i++) {
        wchar_t a = path[i], b = suffix[i];
        if (a >= L'A' && a <= L'Z') a = (wchar_t)(a - L'A' + L'a');
        if (b >= L'A' && b <= L'Z') b = (wchar_t)(b - L'A' + L'a');
        if (a != b) return FALSE;
    }
    return TRUE;
}

static BOOL IsMarkdownFile(const wchar_t *path)
{
    /* New/untitled documents are treated as Markdown by default. */
    if (!path || !*path) return TRUE;
    return TailEqualsCI(path, L".md") || TailEqualsCI(path, L".markdown") ||
           TailEqualsCI(path, L".mdown") || TailEqualsCI(path, L".mkdn");
}

static LRESULT CALLBACK DockProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_SIZE) {
        int w = LOWORD(lParam) - DOCK_RESIZE_EDGE;
        if (w < 0) w = 0;
        if (hWndAx) MoveWindow(hWndAx, 0, 0, w, HIWORD(lParam), TRUE);
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        if (rc.right - rc.left > DOCK_RESIZE_EDGE) {
            RECT strip, dot;
            int cx, cy, k;
            HBRUSH br, dotBr;
            HPEN pen;
            HGDIOBJ oldPen;
            strip.left = rc.right - DOCK_RESIZE_EDGE;
            strip.top = rc.top;
            strip.right = rc.right;
            strip.bottom = rc.bottom;
            br = CreateSolidBrush(RGB(238, 241, 245));
            FillRect(hdc, &strip, br);
            DeleteObject(br);
            pen = CreatePen(PS_SOLID, 1, RGB(203, 209, 217));
            oldPen = SelectObject(hdc, pen);
            MoveToEx(hdc, strip.left, rc.top, NULL);
            LineTo(hdc, strip.left, rc.bottom);
            SelectObject(hdc, oldPen);
            DeleteObject(pen);
            dotBr = CreateSolidBrush(RGB(140, 150, 165));
            cx = strip.left + DOCK_RESIZE_EDGE / 2 - 1;
            cy = (rc.top + rc.bottom) / 2;
            for (k = -1; k <= 1; k++) {
                dot.left = cx;
                dot.top = cy + k * 9 - 1;
                dot.right = cx + 3;
                dot.bottom = cy + k * 9 + 2;
                FillRect(hdc, &dot, dotBr);
            }
            DeleteObject(dotBr);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_TIMER) {
        if (wParam == TIMER_ID_PREVIEW) UpdatePreview();
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_SETFOCUS) {
        HWND hEdit = (HWND)SendMessage(hMainWnd, AKD_GETFRAMEINFO, FI_WNDEDIT, 0);
        if (hEdit) SetFocus(hEdit);
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(hwnd, TIMER_ID_PREVIEW);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static BOOL CreateDock(void)
{
    WNDCLASSEXW wc;
    DOCK dk;

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DockProc;
    wc.hInstance = hInstanceDLL;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AkelPadMdPreviewDock";
    RegisterClassExW(&wc);

    {
        HWND hHost = (HWND)GetPropW(hMainWnd, L"AkelPadSidePanelHost");
        if (hHost) {
            bEmbedded = TRUE;
            bPreviewEnabled = TRUE;
            hWndDock = CreateWindowExW(0, wc.lpszClassName, L"Markdown",
                                       WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                       0, 0, DOCK_WIDTH, DOCK_HEIGHT, hHost, NULL, hInstanceDLL, NULL);
            if (!hWndDock) { bEmbedded = FALSE; return FALSE; }
            bDockShown = TRUE;
            SetTimer(hWndDock, TIMER_ID_PREVIEW, 250, NULL);
            return TRUE;
        }
    }

    ZeroMemory(&dk, sizeof(dk));
    dk.dwFlags = 0;
    dk.nSide = DKS_LEFT;
    dk.rcSize.left = 0;
    dk.rcSize.top = 0;
    dk.rcSize.right = DOCK_WIDTH;
    dk.rcSize.bottom = DOCK_HEIGHT;

    lpDock = (DOCK *)SendMessage(hMainWnd, AKD_DOCK, DK_ADD, (LPARAM)&dk);
    if (!lpDock) return FALSE;

    hWndDock = CreateWindowExW(0, wc.lpszClassName, L"Markdown", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                               0, 0, DOCK_WIDTH, DOCK_HEIGHT, hMainWnd, NULL, hInstanceDLL, NULL);
    if (!hWndDock) {
        SendMessage(hMainWnd, AKD_DOCK, DK_DELETE, (LPARAM)lpDock);
        lpDock = NULL;
        return FALSE;
    }
    if (!lpDock->rcSize.right || !lpDock->rcSize.bottom) {
        lpDock->rcSize.left = 0;
        lpDock->rcSize.top = 0;
        lpDock->rcSize.right = DOCK_WIDTH;
        lpDock->rcSize.bottom = DOCK_HEIGHT;
    }
    lpDock->hWnd = hWndDock;
    SendMessage(hMainWnd, AKD_DOCK, DK_SUBCLASS, (LPARAM)lpDock);
    lpDock->dwFlags |= DKF_HIDDEN;
    bDockShown = FALSE;
    SetTimer(hWndDock, TIMER_ID_PREVIEW, 250, NULL);
    return TRUE;
}

static BOOL EnsureBrowser(void)
{
    IUnknown *unk = NULL;

    if (lpBrowser) return TRUE;
    if (!hWndDock) return FALSE;

    if (!hAtl) {
        PFN_AtlAxWinInit pInit;
        hAtl = LoadLibraryW(L"atl.dll");
        if (!hAtl) return FALSE;
        pInit = (PFN_AtlAxWinInit)GetProcAddress(hAtl, "AtlAxWinInit");
        pAtlAxGetControl = (PFN_AtlAxGetControl)GetProcAddress(hAtl, "AtlAxGetControl");
        if (!pInit || !pAtlAxGetControl) return FALSE;
        pInit();
    }
    if (!hWndAx) {
        RECT rc;
        int w;
        GetClientRect(hWndDock, &rc);
        w = rc.right - rc.left - DOCK_RESIZE_EDGE;
        if (w < 0) w = 0;
        hWndAx = CreateWindowExW(0, L"AtlAxWin", L"Shell.Explorer.2", WS_CHILD | WS_VISIBLE,
                                 0, 0, w, rc.bottom - rc.top, hWndDock, (HMENU)1, hInstanceDLL, NULL);
        if (!hWndAx) return FALSE;
    }
    if (FAILED(pAtlAxGetControl(hWndAx, &unk)) || !unk) return FALSE;
    if (FAILED(IUnknown_QueryInterface(unk, &IID_IWebBrowser2, (void **)&lpBrowser)) || !lpBrowser) {
        IUnknown_Release(unk);
        return FALSE;
    }
    IUnknown_Release(unk);

    if (!bNavigated) {
        VARIANT vurl;
        VariantInit(&vurl);
        vurl.vt = VT_BSTR;
        vurl.bstrVal = SysAllocString(L"about:blank");
        IWebBrowser2_Navigate2(lpBrowser, &vurl, NULL, NULL, NULL, NULL);
        VariantClear(&vurl);
        bNavigated = TRUE;
    }
    return TRUE;
}

static BOOL ShowHtml(const wchar_t *html)
{
    IDispatch *disp = NULL;
    IHTMLDocument2 *doc = NULL;
    SAFEARRAY *sa = NULL;
    VARIANT *v = NULL;
    HRESULT hr;

    if (!EnsureBrowser()) return FALSE;
    if (FAILED(IWebBrowser2_get_Document(lpBrowser, &disp)) || !disp) return FALSE;

    hr = IDispatch_QueryInterface(disp, &IID_IHTMLDocument2, (void **)&doc);
    IDispatch_Release(disp);
    if (FAILED(hr) || !doc) return FALSE;

    hr = E_OUTOFMEMORY;
    sa = SafeArrayCreateVector(VT_VARIANT, 0, 1);
    if (sa) {
        if (SUCCEEDED(SafeArrayAccessData(sa, (void **)&v))) {
            VariantInit(v);
            v->vt = VT_BSTR;
            v->bstrVal = SysAllocString(html);
            hr = IHTMLDocument2_write(doc, sa);
            IHTMLDocument2_close(doc);
            VariantClear(v);
            SafeArrayUnaccessData(sa);
        }
        SafeArrayDestroy(sa);
    }
    IHTMLDocument2_Release(doc);
    return SUCCEEDED(hr);
}

static BOOL ScrollPreviewToLine(int line)
{
    IDispatch *disp = NULL;
    IHTMLDocument2 *doc = NULL;
    IHTMLDocument3 *doc3 = NULL;
    IHTMLElement *el = NULL;
    IHTMLElement *bodyEl = NULL;
    IHTMLElement2 *body2 = NULL;
    BOOL ok = FALSE;

    if (!lpBrowser || line < 0) return FALSE;
    if (FAILED(IWebBrowser2_get_Document(lpBrowser, &disp)) || !disp) return FALSE;
    if (SUCCEEDED(IDispatch_QueryInterface(disp, &IID_IHTMLDocument2, (void **)&doc)) && doc) {
        if (SUCCEEDED(IDispatch_QueryInterface(disp, &IID_IHTMLDocument3, (void **)&doc3)) && doc3) {
            int l;
            for (l = line; l >= 0; l--) {
                wchar_t id[32];
                BSTR bid;
                wsprintfW(id, L"mdl_%d", l);
                bid = SysAllocString(id);
                el = NULL;
                if (bid && SUCCEEDED(IHTMLDocument3_getElementById(doc3, bid, &el)) && el) {
                    SysFreeString(bid);
                    break;
                }
                if (bid) SysFreeString(bid);
                el = NULL;
            }
            if (el) {
                long cur = 0, height = 0, clientH = 0, target = 0;
                VARIANT vTop;
                VariantInit(&vTop);
                vTop.vt = VT_BOOL;
                vTop.boolVal = VARIANT_TRUE;
                IHTMLElement_scrollIntoView(el, vTop);
                if (SUCCEEDED(IHTMLDocument2_get_body(doc, &bodyEl)) && bodyEl) {
                    if (SUCCEEDED(IHTMLElement_QueryInterface(bodyEl, &IID_IHTMLElement2, (void **)&body2)) && body2) {
                        IHTMLElement_get_offsetHeight(el, &height);
                        IHTMLElement2_get_scrollTop(body2, &cur);
                        IHTMLElement2_get_clientHeight(body2, &clientH);
                        target = cur - clientH / 2 + height / 2;
                        if (target < 0) target = 0;
                        IHTMLElement2_put_scrollTop(body2, target);
                        IHTMLElement2_Release(body2);
                        ok = TRUE;
                    }
                    IHTMLElement_Release(bodyEl);
                }
                IHTMLElement_Release(el);
            }
            IHTMLDocument3_Release(doc3);
        }
        IHTMLDocument2_Release(doc);
    }
    IDispatch_Release(disp);
    return ok;
}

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

static void UpdatePreview(void)
{
    HWND hEdit;
    const wchar_t *file;
    BOOL isMd;
    int nCaretLine = 0;

    if ((!lpDock && !bEmbedded) || !hMainWnd) return;

    hEdit = (HWND)SendMessage(hMainWnd, AKD_GETFRAMEINFO, FI_WNDEDIT, 0);
    if (hEdit != hActiveEdit) {
        BOOL bHadActive = (hActiveEdit != NULL);
        hActiveEdit = hEdit;
        if (bHadActive || !hEdit) {
            /* Opening/switching to another document always keeps preview closed. */
            if (!bEmbedded) {
                bPreviewEnabled = FALSE;
                if (bDockShown) {
                    SendMessage(hMainWnd, AKD_DOCK, DK_HIDE, (LPARAM)lpDock);
                    bDockShown = FALSE;
                    SendMessage(hMainWnd, AKD_RESIZE, 0, 0);
                }
            }
            hLastEdit = NULL;
            dwLastHash = 0;
            bLastMd = FALSE;
            nLastCaretLine = -1;
            bNeedScroll = FALSE;
        }
    }

    if (!bPreviewEnabled) {
        if (bDockShown) {
            SendMessage(hMainWnd, AKD_DOCK, DK_HIDE, (LPARAM)lpDock);
            bDockShown = FALSE;
            SendMessage(hMainWnd, AKD_RESIZE, 0, 0);
        }
        hLastEdit = NULL;
        dwLastHash = 0;
        bLastMd = FALSE;
        nLastCaretLine = -1;
        bNeedScroll = FALSE;
        return;
    }

    file = (const wchar_t *)SendMessage(hMainWnd, AKD_GETFRAMEINFO, FI_FILEW, 0);
    isMd = (hEdit && IsMarkdownFile(file)) ? TRUE : FALSE;

    if (!isMd) {
        if (!bEmbedded && bDockShown) {
            SendMessage(hMainWnd, AKD_DOCK, DK_HIDE, (LPARAM)lpDock);
            bDockShown = FALSE;
            SendMessage(hMainWnd, AKD_RESIZE, 0, 0);
        }
        hLastEdit = NULL;
        dwLastHash = 0;
        bLastMd = FALSE;
        nLastCaretLine = -1;
        bNeedScroll = FALSE;
        return;
    }

    nCaretLine = (int)SendMessage(hEdit, AEM_GETLINENUMBER, (WPARAM)AEGL_UNWRAPLINEFROMRICHOFFSET, (LPARAM)-1);

    if (!bDockShown) {
        if (!bEmbedded) {
            SendMessage(hMainWnd, AKD_DOCK, DK_SHOW, (LPARAM)lpDock);
            SendMessage(hMainWnd, AKD_RESIZE, 0, 0);
        }
        bDockShown = TRUE;
        bNeedScroll = TRUE;
    }

    if (hWndDock) {
        GETTEXTRANGE gtr;
        gtr.cpMin = 0;
        gtr.cpMax = -1;
        gtr.pText = NULL;
        if (SendMessage(hMainWnd, AKD_GETTEXTRANGEW, (WPARAM)hEdit, (LPARAM)&gtr) && gtr.pText) {
            const wchar_t *text = (const wchar_t *)gtr.pText;
            int len = (int)wcslen(text);
            DWORD hash = 2166136261u;
            int i;
            for (i = 0; i < len; i++) {
                hash ^= (DWORD)text[i];
                hash *= 16777619u;
            }
            hash ^= (DWORD)(UINT_PTR)hEdit;
            if (hash != dwLastHash || hLastEdit != hEdit || !bLastMd) {
                wchar_t *html = md_render_document(text, len);
                if (html) {
                    HWND hFocusBefore = GetFocus();
                    if (ShowHtml(html)) {
                        dwLastHash = hash;
                        hLastEdit = hEdit;
                        bLastMd = TRUE;
                        bNeedScroll = TRUE;
                        // document.write may activate WebBrowser; keep keyboard focus in the editor
                        if (hFocusBefore == hEdit && GetFocus() != hEdit) SetFocus(hEdit);
                    }
                    md_free(html);
                }
            }
            SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)gtr.pText);
        }
        if (bNeedScroll || nCaretLine != nLastCaretLine) {
            if (ScrollPreviewToLine(nCaretLine)) {
                nLastCaretLine = nCaretLine;
                bNeedScroll = FALSE;
            } else {
                bNeedScroll = TRUE;
            }
        }
    }
}

static void InitMain(void)
{
    OleInitialize(NULL);
    CreateDock();
    bInitMain = TRUE;
    UpdatePreview();
}

static void UninitMain(void)
{
    if (hWndDock) KillTimer(hWndDock, TIMER_ID_PREVIEW);
    if (lpBrowser) {
        IWebBrowser2_Release(lpBrowser);
        lpBrowser = NULL;
    }
    if (lpDock) {
        SendMessage(hMainWnd, AKD_DOCK, DK_DELETE, (LPARAM)lpDock);
        lpDock = NULL;
    }
    if (hWndDock) {
        DestroyWindow(hWndDock);
        hWndDock = NULL;
    }
    hWndAx = NULL;
    bNavigated = FALSE;
    bDockShown = FALSE;
    hLastEdit = NULL;
    hActiveEdit = NULL;
    dwLastHash = 0;
    bLastMd = FALSE;
    nLastCaretLine = -1;
    bNeedScroll = FALSE;
    if (hMainWnd) SendMessage(hMainWnd, AKD_RESIZE, 0, 0);
    bInitMain = FALSE;
}

void __declspec(dllexport) Main(PLUGINDATA *pd)
{
    pd->dwSupport |= PDS_SUPPORTALL;
    if (pd->dwSupport & PDS_GETSUPPORT) return;

    if (!bInitCommon) InitCommon(pd);

    if (pd->lParam)
    {
        INT_PTR nAction = IsExtCallParamValid(pd->lParam, 1) ? GetExtCallParam(pd->lParam, 1) : 0;
        if (nAction == DLLA_MDPREVIEW_TOGGLE)
        {
            bPreviewEnabled = !bPreviewEnabled;
            if (bInitMain) UpdatePreview();
            pd->nUnload = UD_NONUNLOAD_UNCHANGE;
            return;
        }
    }

    if (bInitMain) {
        UninitMain();
    } else {
        InitMain();
        pd->nUnload = UD_NONUNLOAD_ACTIVE;
    }
}
