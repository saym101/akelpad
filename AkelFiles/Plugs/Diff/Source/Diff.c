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
#define WM_APP_RESIZE_OVERLAY (WM_APP + 1)
#define WM_APP_CLOSE_OVERLAY  (WM_APP + 2)

typedef BOOL (WINAPI *PFN_AtlAxWinInit)(void);
typedef HRESULT (WINAPI *PFN_AtlAxGetControl)(HWND, IUnknown **);

/* ---------- globals ---------- */

static HINSTANCE hInstanceDLL = NULL;
static HWND hMainWnd = NULL;
static HWND hMdiClient = NULL;
static BOOL bInitCommon = FALSE;

static HWND hOverlay = NULL;
static HWND hOverlayAx = NULL;
static IWebBrowser2 *lpBrowser = NULL;
static HMODULE hAtl = NULL;
static PFN_AtlAxWinInit pAtlAxWinInit = NULL;
static PFN_AtlAxGetControl pAtlAxGetControl = NULL;
static BOOL bNavigated = FALSE;
static wchar_t *wpPendingHtml = NULL;
static INT_PTR nComparedFrameID = 0;
static BOOL bHookInstalled = FALSE;
static WNDPROCDATA *NewMainProcData = NULL;

static void InitCommon(PLUGINDATA *pd);
static void DoCompare(void);
static void CloseOverlay(void);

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
    hMdiClient = pd->hMdiClient;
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
    const wchar_t *cs; /* line without leading spaces/tabs, used for comparison */
    int clen;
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
        int start = i, cs;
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
        /* Compare lines ignoring leading indentation (spaces/tabs), but keep original line for display. */
        cs = start;
        while (cs < i && (text[cs] == L' ' || text[cs] == L'\t')) cs++;
        ln->cs = text + cs;
        ln->clen = i - cs;
        ln->hash = hash_range(ln->cs, ln->clen);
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
    if (a[ai].clen != b[bi].clen || a[ai].hash != b[bi].hash) return 0;
    return memcmp(a[ai].cs, b[bi].cs, (size_t)a[ai].clen * sizeof(wchar_t)) == 0;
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

/* ---------- HTML rendering (side-by-side) ---------- */

static const wchar_t *DIFF_CSS =
    L"<html><head><meta charset=\"utf-8\"><style>"
    L"html,body{margin:0;padding:0;background:#ffffff;}"
    L"body{font-family:'Segoe UI',Tahoma,sans-serif;font-size:13px;color:#1f2328;}"
    L".hdr{padding:8px 14px 6px 14px;background:#f6f8fa;border-bottom:1px solid #d8dee4;}"
    L".title{font-size:15px;font-weight:600;color:#1f3b57;}"
    L".files{font-family:Consolas,'Cascadia Mono',monospace;font-size:12px;color:#57606a;margin-top:2px;word-break:break-all;}"
    L".files .l{color:#82071e;} .files .r{color:#116329;}"
    L".stats{font-size:12px;margin-top:3px;color:#57606a;}"
    L".addstat{color:#116329;font-weight:600;} .delstat{color:#82071e;font-weight:600;}"
    L".hint{float:right;color:#8c959f;font-weight:400;}"
    L"table.diff{width:100%;border-collapse:collapse;table-layout:fixed;font-family:Consolas,'Cascadia Mono',monospace;font-size:13px;}"
    L"table.diff td{padding:1px 8px;vertical-align:top;}"
    L"td.ln{width:46px;text-align:right;color:#8c959f;background:#f6f8fa;border-right:1px solid #d8dee4;white-space:nowrap;user-select:none;}"
    L"td.code{white-space:pre-wrap;word-break:break-all;border-right:1px solid #d8dee4;}"
    L"td.code.ctx{color:#1f2328;background:#ffffff;}"
    L"td.code.del{color:#82071e;background:#ffebe9;}"
    L"td.code.add{color:#116329;background:#e6ffec;}"
    L"td.code.empty{background:#f6f8fa;}"
    L"td.ln.del{background:#ffe1de;color:#82071e;} td.ln.add{background:#dafbe1;color:#116329;} td.ln.empty{background:#f6f8fa;}"
    L"tr.gap td{background:#eef2f6;color:#8c959f;text-align:center;padding:3px 0;font-size:12px;}"
    L"tr.gap td.ln{background:#eef2f6;}"
    L".same{margin:20px;padding:16px;background:#eef7ee;border:1px solid #b7dfb9;border-radius:6px;font-size:14px;}"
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

typedef struct {
    Buf *out;
    const Line *A;
    const Line *B;
    const EditBuf *eb;
    const int *oldAt;
    const int *newAt;
} DiffDraw;

static void emit_side(DiffDraw *d, int editIdx, int isLeft)
{
    Buf *h = d->out;
    if (editIdx < 0) {
        buf_puts(h, L"<td class=\"ln empty\"></td><td class=\"code empty\"></td>");
        return;
    }
    {
        wchar_t type = d->eb->p[editIdx].type;
        const wchar_t *cls;
        const Line *ln;
        int lineNo;
        if (isLeft) {
            cls = (type == L'-') ? L"del" : L"ctx";
            ln = &d->A[d->eb->p[editIdx].a];
            lineNo = d->oldAt[editIdx];
        } else {
            cls = (type == L'+') ? L"add" : L"ctx";
            ln = &d->B[d->eb->p[editIdx].b];
            lineNo = d->newAt[editIdx];
        }
        buf_puts(h, L"<td class=\"ln ");
        buf_puts(h, cls);
        buf_puts(h, L"\">");
        buf_put_int(h, lineNo);
        buf_puts(h, L"</td><td class=\"code ");
        buf_puts(h, cls);
        buf_puts(h, L"\">");
        escape_range(h, ln->s, ln->len);
        buf_puts(h, L"</td>");
    }
}

static void emit_pair(DiffDraw *d, int leftIdx, int rightIdx)
{
    buf_puts(d->out, L"<tr>");
    emit_side(d, leftIdx, 1);
    emit_side(d, rightIdx, 0);
    buf_puts(d->out, L"</tr>\n");
}

static wchar_t *build_diff_html(const Line *A, int na, const Line *B, int nb, const EditBuf *eb,
                                const FRAMEDATA *fLeft, const FRAMEDATA *fRight)
{
    Buf h = {0};
    int i, add = 0, del = 0;
    int *oldAt, *newAt, *changes;
    int nChanges = 0, n = eb->n;

    buf_puts(&h, DIFF_CSS);
    buf_puts(&h, L"<div class=\"hdr\"><div class=\"title\">Сравнение файлов <span class=\"hint\">кнопка «Сравнить» ещё раз — закрыть</span></div><div class=\"files\"><span class=\"l\">");
    append_file_name(&h, fLeft, L"Без имени ", 1);
    buf_puts(&h, L"</span> &nbsp;↔&nbsp; <span class=\"r\">");
    append_file_name(&h, fRight, L"Без имени ", 2);
    buf_puts(&h, L"</span></div><div class=\"stats\">");

    for (i = 0; i < n; i++) {
        if (eb->p[i].type == L'+') add++;
        else if (eb->p[i].type == L'-') del++;
    }
    if (add == 0 && del == 0) {
        buf_puts(&h, L"Файлы идентичны");
        if (na == nb) {
            buf_puts(&h, L" — строк: ");
            buf_put_int(&h, na);
        }
        buf_puts(&h, L"</div></div><div class=\"same\">Файлы совпадают полностью — различий нет.</div>");
    } else {
        buf_puts(&h, L"<span class=\"addstat\">+");
        buf_put_int(&h, add);
        buf_puts(&h, L" добавлено</span> &nbsp; <span class=\"delstat\">−");
        buf_put_int(&h, del);
        buf_puts(&h, L" удалено</span> &nbsp; строк в файлах: ");
        buf_put_int(&h, na);
        buf_puts(&h, L" / ");
        buf_put_int(&h, nb);
        buf_puts(&h, L"</div></div>");

        oldAt = (int *)malloc((size_t)(n ? n : 1) * sizeof(int));
        newAt = (int *)malloc((size_t)(n ? n : 1) * sizeof(int));
        changes = (int *)malloc((size_t)(n ? n : 1) * sizeof(int));
        if (oldAt && newAt && changes) {
            int o = 1, nw = 1;
            DiffDraw draw;
            draw.out = &h;
            draw.A = A;
            draw.B = B;
            draw.eb = eb;
            draw.oldAt = oldAt;
            draw.newAt = newAt;
            for (i = 0; i < n; i++) {
                oldAt[i] = o;
                newAt[i] = nw;
                if (eb->p[i].type == L' ') { o++; nw++; }
                else if (eb->p[i].type == L'-') { o++; changes[nChanges++] = i; }
                else { nw++; changes[nChanges++] = i; }
            }
            buf_puts(&h, L"<table class=\"diff\"><colgroup><col style=\"width:46px\"><col><col style=\"width:46px\"><col></colgroup>");
            {
                int c = 0;
                int prevEnd = 0;
                while (c < nChanges) {
                    int first = changes[c];
                    int last = first;
                    int hStart, hEnd, k;
                    while (c + 1 < nChanges && changes[c + 1] - last <= 2 * DIFF_CONTEXT + 1) {
                        c++;
                        last = changes[c];
                    }
                    c++;
                    hStart = first - DIFF_CONTEXT;
                    if (hStart < 0) hStart = 0;
                    hEnd = last + DIFF_CONTEXT + 1;
                    if (hEnd > n) hEnd = n;
                    if (hStart > prevEnd) {
                        buf_puts(&h, L"<tr class=\"gap\"><td class=\"ln\"></td><td colspan=\"3\">··· пропущено строк: ");
                        buf_put_int(&h, hStart - prevEnd);
                        buf_puts(&h, L" ···</td></tr>\n");
                    }
                    k = hStart;
                    while (k < hEnd) {
                        if (eb->p[k].type == L' ') {
                            emit_pair(&draw, k, k);
                            k++;
                        } else {
                            int dels[256], adds[256];
                            int nd = 0, na2 = 0, t, mx;
                            while (k < hEnd && eb->p[k].type != L' ') {
                                if (eb->p[k].type == L'-') {
                                    if (nd < 256) dels[nd++] = k;
                                } else {
                                    if (na2 < 256) adds[na2++] = k;
                                }
                                k++;
                            }
                            mx = nd > na2 ? nd : na2;
                            for (t = 0; t < mx; t++) {
                                emit_pair(&draw, t < nd ? dels[t] : -1, t < na2 ? adds[t] : -1);
                            }
                        }
                    }
                    prevEnd = hEnd;
                }
            }
            buf_puts(&h, L"</table>");
        }
        free(oldAt);
        free(newAt);
        free(changes);
    }
    buf_puts(&h, L"</body></html>");
    if (!h.p) {
        h.p = (wchar_t *)malloc(sizeof(wchar_t));
        if (h.p) h.p[0] = 0;
    }
    return h.p;
}

/* ---------- overlay browser window ---------- */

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
    if (!hOverlay || !EnsureAtl()) return FALSE;
    if (!hOverlayAx) {
        RECT rc;
        GetClientRect(hOverlay, &rc);
        hOverlayAx = CreateWindowExW(0, L"AtlAxWin", L"Shell.Explorer.2", WS_CHILD | WS_VISIBLE,
                                     0, 0, rc.right - rc.left, rc.bottom - rc.top, hOverlay, (HMENU)1, hInstanceDLL, NULL);
        if (!hOverlayAx) return FALSE;
    }
    if (FAILED(pAtlAxGetControl(hOverlayAx, &unk)) || !unk) return FALSE;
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

static void CleanupOverlayResources(void)
{
    if (hOverlay) KillTimer(hOverlay, 1);
    if (lpBrowser) {
        IWebBrowser2_Release(lpBrowser);
        lpBrowser = NULL;
    }
    hOverlayAx = NULL;
    bNavigated = FALSE;
    if (wpPendingHtml) {
        free(wpPendingHtml);
        wpPendingHtml = NULL;
    }
    nComparedFrameID = 0;
}

static void CloseOverlay(void)
{
    if (hOverlay) {
        HWND hwnd = hOverlay;
        hOverlay = NULL;
        DestroyWindow(hwnd);
    }
    CleanupOverlayResources();
    if (hMainWnd) {
        HWND hEdit = (HWND)SendMessage(hMainWnd, AKD_GETFRAMEINFO, FI_WNDEDIT, 0);
        if (hEdit) SetFocus(hEdit);
    }
}

static void ResizeOverlayToParent(HWND hwnd)
{
    RECT rc;
    HWND parent = GetParent(hwnd);
    if (!parent) return;
    GetClientRect(parent, &rc);
    MoveWindow(hwnd, 0, 0, rc.right - rc.left, rc.bottom - rc.top, TRUE);
}

static LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_SIZE) {
        if (hOverlayAx) MoveWindow(hOverlayAx, 0, 0, LOWORD(lParam), HIWORD(lParam), TRUE);
        return 0;
    }
    if (msg == WM_TIMER) {
        if (wParam == 1 && TryWritePending()) KillTimer(hwnd, 1);
        return 0;
    }
    if (msg == WM_APP_RESIZE_OVERLAY) {
        ResizeOverlayToParent(hwnd);
        return 0;
    }
    if (msg == WM_APP_CLOSE_OVERLAY) {
        CloseOverlay();
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(hwnd, 1);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static BOOL CreateOverlay(void)
{
    WNDCLASSEXW wc;
    RECT rc;

    if (!hMdiClient) {
        hMdiClient = FindWindowExW(hMainWnd, NULL, L"MDIClient", NULL);
        if (!hMdiClient) return FALSE;
    }
    OleInitialize(NULL);
    if (!EnsureAtl()) {
        MessageBoxW(hMainWnd, L"Не удалось загрузить atl.dll (нужен для встроенного просмотра).", L"Сравнение файлов", MB_OK | MB_ICONERROR);
        return FALSE;
    }
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = OverlayProc;
    wc.hInstance = hInstanceDLL;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AkelPadDiffOverlay";
    RegisterClassExW(&wc);

    GetClientRect(hMdiClient, &rc);
    hOverlay = CreateWindowExW(0, wc.lpszClassName, L"Сравнение файлов",
                               WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                               0, 0, rc.right - rc.left, rc.bottom - rc.top,
                               hMdiClient, NULL, hInstanceDLL, NULL);
    if (!hOverlay) return FALSE;
    SetWindowPos(hOverlay, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    if (!InitBrowser()) {
        DestroyWindow(hOverlay);
        hOverlay = NULL;
        return FALSE;
    }
    return TRUE;
}

/* ---------- main window hook ---------- */

static LRESULT CALLBACK NewMainProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    LRESULT lResult = NewMainProcData->NextProc(hWnd, uMsg, wParam, lParam);
    if (uMsg == WM_SIZE) {
        if (hOverlay) PostMessage(hOverlay, WM_APP_RESIZE_OVERLAY, 0, 0);
    } else if (uMsg == AKDN_FRAME_ACTIVATE) {
        FRAMEDATA *fr = (FRAMEDATA *)lParam;
        if (hOverlay && nComparedFrameID && fr && fr->nFrameID != nComparedFrameID)
            PostMessage(hOverlay, WM_APP_CLOSE_OVERLAY, 0, 0);
    }
    return lResult;
}

static void InstallHook(void)
{
    if (!bHookInstalled) {
        bHookInstalled = TRUE;
        NewMainProcData = NULL;
        SendMessage(hMainWnd, AKD_SETMAINPROC, (WPARAM)NewMainProc, (LPARAM)&NewMainProcData);
    }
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
    FRAMEDATA *left = NULL, *right = NULL;
    wchar_t *t1 = NULL, *t2 = NULL;
    Line *A = NULL, *B = NULL;
    int na = 0, nb = 0;
    EditBuf eb = {0};
    wchar_t *html = NULL;

    if (hOverlay) {
        CloseOverlay();
        return;
    }
    right = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_CURRENT, 0);
    if (!right) {
        MessageBoxW(hMainWnd, L"Нет активного документа.", L"Сравнение файлов", MB_OK | MB_ICONINFORMATION);
        return;
    }
    left = (FRAMEDATA *)SendMessage(hMainWnd, AKD_FRAMEFINDW, FWF_TABPREV, (LPARAM)right);
    if (!left) {
        MessageBoxW(hMainWnd, L"Слева от активной вкладки нет файла для сравнения.\nПереключитесь на вкладку, у которой есть сосед слева.", L"Сравнение файлов", MB_OK | MB_ICONINFORMATION);
        return;
    }
    t1 = GetFrameText(left);
    t2 = GetFrameText(right);
    if (!t1 || !t2) {
        if (t1) SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t1);
        if (t2) SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t2);
        MessageBoxW(hMainWnd, L"Не удалось прочитать текст одного из документов.", L"Сравнение файлов", MB_OK | MB_ICONERROR);
        return;
    }
    A = split_lines(t1, (int)wcslen(t1), &na);
    B = split_lines(t2, (int)wcslen(t2), &nb);
    if (!A || !B || na > DIFF_MAX_LINES || nb > DIFF_MAX_LINES) {
        free(A); free(B);
        SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t1);
        SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)t2);
        MessageBoxW(hMainWnd, L"Файл слишком большой для построчного сравнения (более 20000 строк).", L"Сравнение файлов", MB_OK | MB_ICONWARNING);
        return;
    }
    lcs_rec(A, 0, na, B, 0, nb, &eb);
    html = build_diff_html(A, na, B, nb, &eb, left, right);
    if (html && CreateOverlay()) {
        nComparedFrameID = right->nFrameID;
        if (wpPendingHtml) free(wpPendingHtml);
        wpPendingHtml = html;
        html = NULL;
        if (!TryWritePending()) SetTimer(hOverlay, 1, 80, NULL);
    } else if (html) {
        free(html);
    }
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
    InstallHook();

    if (pd->lParam) {
        INT_PTR nAction = IsExtCallParamValid(pd->lParam, 1) ? GetExtCallParam(pd->lParam, 1) : 0;
        if (nAction == DLLA_DIFF_COMPARE) DoCompare();
        pd->nUnload = UD_NONUNLOAD_UNCHANGE;
        return;
    }
    pd->nUnload = UD_NONUNLOAD_ACTIVE;
}
