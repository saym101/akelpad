#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#include <oleauto.h>
#include <exdisp.h>
#include <mshtml.h>
#include "../../Coder/Source/AkelDLL.h"

#define DLLA_DIFF_COMPARE 1
#define DIFF_MAX_LINES 20000
#define DIFF_CONTEXT 3

typedef BOOL (WINAPI *PFN_AtlAxWinInit)(void);
typedef HRESULT (WINAPI *PFN_AtlAxGetControl)(HWND, IUnknown **);

/* ---------- globals ---------- */

static HINSTANCE hInstanceDLL = NULL;
static HWND hMainWnd = NULL;
static BOOL bInitCommon = FALSE;

static HWND hWndDiff = NULL;
static HWND hWndAx = NULL;
static IWebBrowser2 *lpBrowser = NULL;
static HMODULE hAtl = NULL;
static PFN_AtlAxWinInit pAtlAxWinInit = NULL;
static PFN_AtlAxGetControl pAtlAxGetControl = NULL;
static BOOL bNavigated = FALSE;
static wchar_t *wpPendingHtml = NULL;

static void InitCommon(PLUGINDATA *pd);
static void DoCompare(void);

void __declspec(dllexport) DllAkelPadID(PLUGINVERSION *pv)
{
    pv->dwAkelDllVersion = AKELDLL;
    pv->dwExeMinVersion3x = MAKE_IDENTIFIER(-1, -1, -1, -1);
    pv->dwExeMinVersion4x = MAKE_IDENTIFIER(4, 9, 7, 0);
    pv->pPluginName = "Diff";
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

static void InitCommon(PLUGINDATA *pd)
{
    bInitCommon = TRUE;
    hInstanceDLL = pd->hInstanceDLL;
    hMainWnd = pd->hMainWnd;
}

/* ---------- dynamic wide buffer ---------- */

typedef struct {
    wchar_t *p;
    size_t len;
    size_t cap;
} Buf;

static int buf_reserve(Buf *b, size_t extra)
{
    if (b->len + extra + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 1024;
        wchar_t *np;
        while (nc < b->len + extra + 1) nc *= 2;
        np = (wchar_t *)realloc(b->p, nc * sizeof(wchar_t));
        if (!np) return 0;
        b->p = np;
        b->cap = nc;
    }
    return 1;
}

static void buf_putn(Buf *b, const wchar_t *s, size_t n)
{
    if (!n || !buf_reserve(b, n)) return;
    memcpy(b->p + b->len, s, n * sizeof(wchar_t));
    b->len += n;
    b->p[b->len] = 0;
}

static void buf_puts(Buf *b, const wchar_t *s)
{
    buf_putn(b, s, wcslen(s));
}

static void buf_putc(Buf *b, wchar_t c)
{
    buf_putn(b, &c, 1);
}

static void buf_put_int(Buf *b, int v)
{
    wchar_t tmp[24];
    int n = 0;
    unsigned int uv;
    if (v < 0) { buf_putc(b, L'-'); uv = (unsigned int)(-v); } else uv = (unsigned int)v;
    do {
        tmp[n++] = (wchar_t)(L'0' + (uv % 10));
        uv /= 10;
    } while (uv);
    while (n--) buf_putc(b, tmp[n]);
}

static void escape_range(Buf *b, const wchar_t *s, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        wchar_t c = s[i];
        if (c == L'&') buf_puts(b, L"&amp;");
        else if (c == L'<') buf_puts(b, L"&lt;");
        else if (c == L'>') buf_puts(b, L"&gt;");
        else if (c == L'"') buf_puts(b, L"&quot;");
        else if (c == L'\t') buf_puts(b, L"    ");
        else buf_putc(b, c);
    }
}

/* ---------- lines & diff ---------- */

typedef struct {
    const wchar_t *s;
    int len;
    DWORD hash;
} Line;

static DWORD hash_range(const wchar_t *s, int n)
{
    DWORD h = 2166136261u;
    int i;
    for (i = 0; i < n; i++) {
        h ^= (DWORD)s[i];
        h *= 16777619u;
    }
    return h;
}

static Line *split_lines(const wchar_t *text, int len, int *count)
{
    int cap = 64, n = 0, i = 0;
    Line *lines = (Line *)malloc((size_t)cap * sizeof(Line));
    if (!lines) { *count = 0; return NULL; }
    while (i < len) {
        int start = i;
        Line *ln;
        while (i < len && text[i] != L'\r' && text[i] != L'\n') i++;
        if (n == cap) {
            Line *nl;
            cap *= 2;
            nl = (Line *)realloc(lines, (size_t)cap * sizeof(Line));
            if (!nl) { free(lines); *count = 0; return NULL; }
            lines = nl;
        }
        ln = &lines[n++];
        ln->s = text + start;
        ln->len = i - start;
        ln->hash = hash_range(ln->s, ln->len);
        if (i < len) {
            if (text[i] == L'\r') {
                i++;
                if (i < len && text[i] == L'\n') i++;
            } else {
                i++;
            }
        }
    }
    *count = n;
    return lines;
}

static int line_eq(const Line *a, int ai, const Line *b, int bi)
{
    if (a[ai].len != b[bi].len || a[ai].hash != b[bi].hash) return 0;
    return memcmp(a[ai].s, b[bi].s, (size_t)a[ai].len * sizeof(wchar_t)) == 0;
}

typedef struct {
    wchar_t type; /* ' ' equal, '-' delete from A, '+' insert from B */
    int a;
    int b;
} Edit;

typedef struct {
    Edit *p;
    int n;
    int cap;
} EditBuf;

static void edit_push(EditBuf *eb, wchar_t type, int a, int b)
{
    if (eb->n == eb->cap) {
        int nc = eb->cap ? eb->cap * 2 : 256;
        Edit *np = (Edit *)realloc(eb->p, (size_t)nc * sizeof(Edit));
        if (!np) return;
        eb->p = np;
        eb->cap = nc;
    }
    eb->p[eb->n].type = type;
    eb->p[eb->n].a = a;
    eb->p[eb->n].b = b;
    eb->n++;
}

static void lcs_rec(const Line *A, int a0, int alen, const Line *B, int b0, int blen, EditBuf *out)
{
    int i, j;
    if (alen == 0) {
        for (j = 0; j < blen; j++) edit_push(out, L'+', -1, b0 + j);
        return;
    }
    if (blen == 0) {
        for (i = 0; i < alen; i++) edit_push(out, L'-', a0 + i, -1);
        return;
    }
    if (alen == 1) {
        int k = -1;
        for (j = 0; j < blen; j++) {
            if (line_eq(A, a0, B, b0 + j)) { k = j; break; }
        }
        if (k >= 0) {
            for (j = 0; j < k; j++) edit_push(out, L'+', -1, b0 + j);
            edit_push(out, L' ', a0, b0 + k);
            for (j = k + 1; j < blen; j++) edit_push(out, L'+', -1, b0 + j);
        } else {
            edit_push(out, L'-', a0, -1);
            for (j = 0; j < blen; j++) edit_push(out, L'+', -1, b0 + j);
        }
        return;
    }
    {
        int mid = alen / 2;
        int *L1 = (int *)malloc((size_t)(blen + 1) * sizeof(int));
        int *L2 = (int *)malloc((size_t)(blen + 1) * sizeof(int));
        int *prev = (int *)calloc((size_t)(blen + 1), sizeof(int));
        int *cur = (int *)malloc((size_t)(blen + 1) * sizeof(int));
        int k, best = -1, bestk = 0;
        if (!L1 || !L2 || !prev || !cur) {
            free(L1); free(L2); free(prev); free(cur);
            return;
        }
        for (i = 0; i < mid; i++) {
            cur[0] = 0;
            for (j = 1; j <= blen; j++) {
                if (line_eq(A, a0 + i, B, b0 + j - 1)) cur[j] = prev[j - 1] + 1;
                else cur[j] = prev[j] >= cur[j - 1] ? prev[j] : cur[j - 1];
            }
            { int *sw = prev; prev = cur; cur = sw; }
        }
        memcpy(L1, prev, (size_t)(blen + 1) * sizeof(int));
        memset(prev, 0, (size_t)(blen + 1) * sizeof(int));
        for (i = alen - 1; i >= mid; i--) {
            cur[blen] = 0;
            for (j = blen - 1; j >= 0; j--) {
                if (line_eq(A, a0 + i, B, b0 + j)) cur[j] = prev[j + 1] + 1;
                else cur[j] = prev[j] >= cur[j + 1] ? prev[j] : cur[j + 1];
            }
            { int *sw = prev; prev = cur; cur = sw; }
        }
        memcpy(L2, prev, (size_t)(blen + 1) * sizeof(int));
        for (k = 0; k <= blen; k++) {
            int v = L1[k] + L2[k];
            if (v > best) { best = v; bestk = k; }
        }
        free(L1); free(L2); free(prev); free(cur);
        lcs_rec(A, a0, mid, B, b0, bestk, out);
        lcs_rec(A, a0 + mid, alen - mid, B, b0 + bestk, blen - bestk, out);
    }
}

/* ---------- HTML rendering ---------- */

static const wchar_t *DIFF_CSS =
    L"<html><head><meta charset=\"utf-8\"><style>"
    L"body{font-family:'Segoe UI',Tahoma,sans-serif;font-size:13px;color:#1f2328;margin:0;padding:14px 18px;background:#ffffff;}"
    L"h2{font-size:18px;margin:0 0 4px 0;color:#1f3b57;}"
    L".files{font-family:Consolas,'Cascadia Mono',monospace;font-size:13px;color:#57606a;margin:4px 0 10px 0;word-break:break-all;}"
    L".stats{font-size:13px;margin:0 0 12px 0;}"
    L".addstat{color:#116329;font-weight:600;} .delstat{color:#82071e;font-weight:600;} .samestat{color:#57606a;}"
    L"table.diff{width:100%;border-collapse:collapse;table-layout:fixed;font-family:Consolas,'Cascadia Mono',monospace;font-size:13px;}"
    L"table.diff td{padding:0 8px;vertical-align:top;}"
    L"td.ln{width:52px;text-align:right;color:#8c959f;background:#f6f8fa;border-right:1px solid #d8dee4;white-space:nowrap;}"
    L"td.sign{width:18px;text-align:center;color:#57606a;}"
    L"td.code{white-space:pre-wrap;word-break:break-all;}"
    L"tr.ctx td.code{color:#1f2328;}"
    L"tr.add{background:#e6ffec;} tr.add td.code{color:#116329;} tr.add td.sign{color:#116329;font-weight:700;}"
    L"tr.del{background:#ffebe9;} tr.del td.code{color:#82071e;} tr.del td.sign{color:#82071e;font-weight:700;}"
    L"tr.hunk{background:#ddf4ff;} tr.hunk td{color:#0550ae;font-weight:600;padding-top:4px;padding-bottom:4px;}"
    L".same{padding:16px;background:#eef7ee;border:1px solid #b7dfb9;border-radius:6px;font-size:14px;}"
    L"</style></head><body>";

static void append_file_name(Buf *b, const FRAMEDATA *fr, const wchar_t *untitled, int idx)
{
    if (fr && fr->wszFile[0]) {
        escape_range(b, fr->wszFile, (int)wcslen(fr->wszFile));
    } else {
        buf_puts(b, untitled);
        buf_put_int(b, idx);
    }
}

static wchar_t *build_diff_html(const Line *A, int na, const Line *B, int nb, const EditBuf *eb,
                                const FRAMEDATA *f1, const FRAMEDATA *f2)
{
    Buf h = {0};
    int i, add = 0, del = 0;
    int *oldAt, *newAt;
    int *changes, nChanges = 0;
    int n = eb->n;

    buf_puts(&h, DIFF_CSS);
    buf_puts(&h, L"<h2>Сравнение файлов</h2><div class=\"files\">");
    append_file_name(&h, f1, L"Без имени ", 1);
    buf_puts(&h, L" &nbsp;↔&nbsp; ");
    append_file_name(&h, f2, L"Без имени ", 2);
    buf_puts(&h, L"</div><div class=\"stats\">");

    for (i = 0; i < n; i++) {
        if (eb->p[i].type == L'+') add++;
        else if (eb->p[i].type == L'-') del++;
    }
    if (add == 0 && del == 0) {
        buf_puts(&h, L"<span class=\"samestat\">Файлы идентичны");
        if (na == nb) {
            buf_puts(&h, L" — строк: ");
            buf_put_int(&h, na);
        }
        buf_puts(&h, L"</span></div>");
    } else {
        buf_puts(&h, L"<span class=\"addstat\">+");
        buf_put_int(&h, add);
        buf_puts(&h, L" добавлено</span> &nbsp; <span class=\"delstat\">−");
        buf_put_int(&h, del);
        buf_puts(&h, L" удалено</span> &nbsp; <span class=\"samestat\">строк в файлах: ");
        buf_put_int(&h, na);
        buf_puts(&h, L" / ");
        buf_put_int(&h, nb);
        buf_puts(&h, L"</span></div>");
    }

    if (add || del) {
        oldAt = (int *)malloc((size_t)(n ? n : 1) * sizeof(int));
        newAt = (int *)malloc((size_t)(n ? n : 1) * sizeof(int));
        changes = (int *)malloc((size_t)(n ? n : 1) * sizeof(int));
        if (oldAt && newAt && changes) {
            int o = 1, nw = 1;
            for (i = 0; i < n; i++) {
                oldAt[i] = o;
                newAt[i] = nw;
                if (eb->p[i].type == L' ') { o++; nw++; }
                else if (eb->p[i].type == L'-') { o++; changes[nChanges++] = i; }
                else { nw++; changes[nChanges++] = i; }
            }
            buf_puts(&h, L"<table class=\"diff\"><colgroup><col style=\"width:52px\"><col style=\"width:52px\"><col style=\"width:20px\"><col></colgroup>");
            {
                int c = 0;
                while (c < nChanges) {
                    int first = changes[c];
                    int last = first;
                    int hStart, hEnd, oldStart, newStart, oldCount = 0, newCount = 0;
                    while (c + 1 < nChanges && changes[c + 1] - last <= 2 * DIFF_CONTEXT + 1) {
                        c++;
                        last = changes[c];
                    }
                    c++;
                    hStart = first - DIFF_CONTEXT;
                    if (hStart < 0) hStart = 0;
                    hEnd = last + DIFF_CONTEXT + 1;
                    if (hEnd > n) hEnd = n;
                    oldStart = oldAt[hStart];
                    newStart = newAt[hStart];
                    for (i = hStart; i < hEnd; i++) {
                        if (eb->p[i].type != L'+') oldCount++;
                        if (eb->p[i].type != L'-') newCount++;
                    }
                    buf_puts(&h, L"<tr class=\"hunk\"><td colspan=\"4\">@@ -");
                    buf_put_int(&h, oldCount ? oldStart : oldStart - 1);
                    buf_putc(&h, L',');
                    buf_put_int(&h, oldCount);
                    buf_puts(&h, L" +");
                    buf_put_int(&h, newCount ? newStart : newStart - 1);
                    buf_putc(&h, L',');
                    buf_put_int(&h, newCount);
                    buf_puts(&h, L" @@</td></tr>");
                    for (i = hStart; i < hEnd; i++) {
                        wchar_t type = eb->p[i].type;
                        const wchar_t *cls = (type == L'+') ? L"add" : ((type == L'-') ? L"del" : L"ctx");
                        const wchar_t *lineText;
                        int lineLen;
                        if (type == L'+') { lineText = B[eb->p[i].b].s; lineLen = B[eb->p[i].b].len; }
                        else { lineText = A[eb->p[i].a].s; lineLen = A[eb->p[i].a].len; }
                        buf_puts(&h, L"<tr class=\"");
                        buf_puts(&h, cls);
                        buf_puts(&h, L"\"><td class=\"ln\">");
                        if (type != L'+') buf_put_int(&h, oldAt[i]);
                        buf_puts(&h, L"</td><td class=\"ln\">");
                        if (type != L'-') buf_put_int(&h, newAt[i]);
                        buf_puts(&h, L"</td><td class=\"sign\">");
                        buf_putc(&h, type == L' ' ? L' ' : type);
                        buf_puts(&h, L"</td><td class=\"code\">");
                        escape_range(&h, lineText, lineLen);
                        buf_puts(&h, L"</td></tr>");
                    }
                }
            }
            buf_puts(&h, L"</table>");
        }
        free(oldAt);
        free(newAt);
        free(changes);
    } else {
        /* identical: show nothing else */
    }
    buf_puts(&h, L"</body></html>");
    if (!h.p) {
        h.p = (wchar_t *)malloc(sizeof(wchar_t));
        if (h.p) h.p[0] = 0;
    }
    return h.p;
}

/* ---------- browser window ---------- */

static BOOL EnsureAtl(void)
{
    if (hAtl) return TRUE;
    hAtl = LoadLibraryW(L"atl.dll");
    if (!hAtl) return FALSE;
    pAtlAxWinInit = (PFN_AtlAxWinInit)GetProcAddress(hAtl, "AtlAxWinInit");
    pAtlAxGetControl = (PFN_AtlAxGetControl)GetProcAddress(hAtl, "AtlAxGetControl");
    if (!pAtlAxWinInit || !pAtlAxGetControl) return FALSE;
    pAtlAxWinInit();
    return TRUE;
}

static BOOL InitBrowser(void)
{
    IUnknown *unk = NULL;
    if (lpBrowser) return TRUE;
    if (!hWndDiff || !EnsureAtl()) return FALSE;
    if (!hWndAx) {
        RECT rc;
        GetClientRect(hWndDiff, &rc);
        hWndAx = CreateWindowExW(0, L"AtlAxWin", L"Shell.Explorer.2", WS_CHILD | WS_VISIBLE,
                                 0, 0, rc.right - rc.left, rc.bottom - rc.top, hWndDiff, (HMENU)1, hInstanceDLL, NULL);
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

static BOOL TryWritePending(void)
{
    IDispatch *disp = NULL;
    IHTMLDocument2 *doc = NULL;
    SAFEARRAY *sa = NULL;
    VARIANT *v = NULL;
    HRESULT hr;

    if (!wpPendingHtml) return TRUE;
    if (!InitBrowser()) return FALSE;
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
            v->bstrVal = SysAllocString(wpPendingHtml);
            hr = IHTMLDocument2_write(doc, sa);
            IHTMLDocument2_close(doc);
            VariantClear(v);
            SafeArrayUnaccessData(sa);
        }
        SafeArrayDestroy(sa);
    }
    IHTMLDocument2_Release(doc);
    if (SUCCEEDED(hr)) {
        free(wpPendingHtml);
        wpPendingHtml = NULL;
        return TRUE;
    }
    return FALSE;
}

static void CleanupBrowser(void)
{
    KillTimer(hWndDiff, 1);
    if (lpBrowser) {
        IWebBrowser2_Release(lpBrowser);
        lpBrowser = NULL;
    }
    hWndAx = NULL;
    bNavigated = FALSE;
    if (wpPendingHtml) {
        free(wpPendingHtml);
        wpPendingHtml = NULL;
    }
}

static LRESULT CALLBACK DiffWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_SIZE) {
        if (hWndAx) MoveWindow(hWndAx, 0, 0, LOWORD(lParam), HIWORD(lParam), TRUE);
        return 0;
    }
    if (msg == WM_TIMER) {
        if (wParam == 1 && TryWritePending()) KillTimer(hwnd, 1);
        return 0;
    }
    if (msg == WM_CLOSE) {
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_DESTROY) {
        CleanupBrowser();
        hWndDiff = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static BOOL CreateDiffWindow(const wchar_t *title)
{
    WNDCLASSEXW wc;
    RECT work, rcMain;
    int w = 1100, h = 720, x, y;

    if (hWndDiff) {
        DestroyWindow(hWndDiff);
        hWndDiff = NULL;
    }
    OleInitialize(NULL);
    if (!EnsureAtl()) {
        MessageBoxW(hMainWnd, L"Не удалось загрузить atl.dll (нужен для встроенного просмотра).", L"Сравнение файлов", MB_OK | MB_ICONERROR);
        return FALSE;
    }
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DiffWndProc;
    wc.hInstance = hInstanceDLL;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AkelPadDiffWindow";
    RegisterClassExW(&wc);

    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (w > (work.right - work.left) - 40) w = (work.right - work.left) - 40;
    if (h > (work.bottom - work.top) - 40) h = (work.bottom - work.top) - 40;
    if (hMainWnd && GetWindowRect(hMainWnd, &rcMain)) {
        x = (rcMain.left + rcMain.right - w) / 2;
        y = (rcMain.top + rcMain.bottom - h) / 2;
    } else {
        x = (work.left + work.right - w) / 2;
        y = (work.top + work.bottom - h) / 2;
    }
    if (x < work.left) x = work.left;
    if (y < work.top) y = work.top;
    if (x + w > work.right) x = work.right - w;
    if (y + h > work.bottom) y = work.bottom - h;

    hWndDiff = CreateWindowExW(0, wc.lpszClassName, title, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                               x, y, w, h, hMainWnd, NULL, hInstanceDLL, NULL);
    if (!hWndDiff) return FALSE;
    ShowWindow(hWndDiff, SW_SHOW);
    UpdateWindow(hWndDiff);
    if (!InitBrowser()) {
        DestroyWindow(hWndDiff);
        return FALSE;
    }
    return TRUE;
}

/* ---------- compare ---------- */

static wchar_t *GetFrameText(FRAMEDATA *fr)
{
    HWND hEdit;
    GETTEXTRANGE gtr;
    if (!fr) return NULL;
    hEdit = (HWND)SendMessage(hMainWnd, AKD_GETFRAMEINFO, FI_WNDEDIT, (LPARAM)fr);
    if (!hEdit) return NULL;
    gtr.cpMin = 0;
    gtr.cpMax = -1;
    gtr.pText = NULL;
    if (SendMessage(hMainWnd, AKD_GETTEXTRANGEW, (WPARAM)hEdit, (LPARAM)&gtr) && gtr.pText)
        return (wchar_t *)gtr.pText;
    return NULL;
}

static void DoCompare(void)
{
    int count = (int)SendMessage(hMainWnd, AKD_FRAMESTATS, FWS_COUNTALL, 0);
    FRAMEDATA *f1 = NULL, *f2 = NULL, *cur;
    wchar_t *t1 = NULL, *t2 = NULL;
    Line *A = NULL, *B = NULL;
    int na = 0, nb = 0;
    EditBuf eb = {0};
    wchar_t *html = NULL;
    wchar_t title[MAX_PATH];

    if (count < 2) {
        MessageBoxW(hMainWnd, L"Откройте два файла (две вкладки), затем нажмите «Сравнить» ещё раз.", L"Сравнение файлов", MB_OK | MB_ICONINFORMATION);
        return;
    }
    cur = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_CURRENT, 0);
    if (count == 2) {
        f1 = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_BYINDEX, 1);
        f2 = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_BYINDEX, 2);
    } else {
        f2 = cur;
        f1 = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_TABPREV, (LPARAM)cur);
        if (!f1) f1 = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_BYINDEX, 1);
        if (f1 == f2) {
            f1 = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_BYINDEX, 1);
            if (f1 == f2) f1 = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_BYINDEX, 2);
        }
    }
    if (!f1 || !f2 || f1 == f2) {
        MessageBoxW(hMainWnd, L"Не удалось выбрать два документа для сравнения.", L"Сравнение файлов", MB_OK | MB_ICONWARNING);
        return;
    }
    t1 = GetFrameText(f1);
    t2 = GetFrameText(f2);
    if (!t1 || !t2) {
        if (t1) SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t1);
        if (t2) SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t2);
        MessageBoxW(hMainWnd, L"Не удалось прочитать текст одного из документов.", L"Сравнение файлов", MB_OK | MB_ICONERROR);
        return;
    }
    A = split_lines(t1, (int)wcslen(t1), &na);
    B = split_lines(t2, (int)wcslen(t2), &nb);
    if (!A || !B || na > DIFF_MAX_LINES || nb > DIFF_MAX_LINES) {
        free(A);
        free(B);
        SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t1);
        SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t2);
        MessageBoxW(hMainWnd, L"Файл слишком большой для построчного сравнения (более 20000 строк).", L"Сравнение файлов", MB_OK | MB_ICONWARNING);
        return;
    }
    lcs_rec(A, 0, na, B, 0, nb, &eb);
    html = build_diff_html(A, na, B, nb, &eb, f1, f2);
    wsprintfW(title, L"Сравнение файлов: %s ↔ %s", f1->wszFile[0] ? f1->wszFile : L"(без имени)", f2->wszFile[0] ? f2->wszFile : L"(без имени)");
    if (html && CreateDiffWindow(title)) {
        if (wpPendingHtml) free(wpPendingHtml);
        wpPendingHtml = html;
        html = NULL;
        if (!TryWritePending()) SetTimer(hWndDiff, 1, 80, NULL);
    }
    if (html) free(html);
    free(eb.p);
    free(A);
    free(B);
    SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t1);
    SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t2);
}

void __declspec(dllexport) Main(PLUGINDATA *pd)
{
    pd->dwSupport |= PDS_SUPPORTALL;
    if (pd->dwSupport & PDS_GETSUPPORT) return;
    if (!bInitCommon) InitCommon(pd);

    if (pd->lParam) {
        INT_PTR nAction = IsExtCallParamValid(pd->lParam, 1) ? GetExtCallParam(pd->lParam, 1) : 0;
        if (nAction == DLLA_DIFF_COMPARE) DoCompare();
        pd->nUnload = UD_NONUNLOAD_UNCHANGE;
        return;
    }
    /* auto-load at startup: stay in memory, do nothing yet */
    pd->nUnload = UD_NONUNLOAD_ACTIVE;
}
