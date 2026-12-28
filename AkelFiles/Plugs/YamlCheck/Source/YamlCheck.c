#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <wchar.h>
#include "../../Coder/Source/AkelEdit.h"
#include "../../Coder/Source/AkelDLL.h"

#define DLLA_YAML_CHECK 1
#define YC_MAX_ERRORS 300
#define YC_MAX_DEPTH 120
#define YC_HEADER_H 38
#define YC_DOCK_WIDTH 500
#define YC_DOCK_HEIGHT 600
#define YC_RESIZE_EDGE 6
#define YC_TIMER_ID 1
#define YC_ID_LIST 2

#define YS_ERROR 0
#define YS_WARN 1
#define YS_INFO 2

/* ---------- plugin globals ---------- */

static HINSTANCE hInstanceDLL = NULL;
static HWND hMainWnd = NULL;
static BOOL bInitCommon = FALSE;
static BOOL bInitMain = FALSE;

static HWND hWndDock = NULL;
static HWND hWndList = NULL;
static DOCK *lpDock = NULL;
static BOOL bDockShown = FALSE;
static HFONT hFontTitle = NULL;
static HFONT hFontSub = NULL;
static HFONT hFontList = NULL;
static HWND hLastValidatedEdit = NULL;
static BOOL bEmbedded = FALSE;
static UINT YamlNotifyMsg(void)
{
    static UINT msg = 0;
    if (!msg) msg = RegisterWindowMessageW(L"AkelPadSidePanelNotify");
    return msg;
}

static int gHeaderColorR = 17, gHeaderColorG = 99, gHeaderColorB = 41;
static wchar_t gHeaderTitle[160] = L"Проверка YAML";
static wchar_t gCheckedFile[MAX_PATH] = L"";

/* ---------- diagnostics structures ---------- */

typedef struct {
    const wchar_t *text;
    int len;
    int lineNo;
    int indent;
    int contentOff;
    int hasLeadingTab;
    int tabCol;
    int empty;
    int blank;
    int tabReported;
} YLine;

typedef struct {
    int line;
    int col;
    int severity;
    wchar_t msg[220];
} YErr;

typedef struct {
    const wchar_t *ptr;
    int len;
    int line;
} YKey;

typedef struct {
    YLine *lines;
    int nLines;
    YErr *errs;
    int nErrs;
    int capErrs;
    int tooMany;
    int hasCRLF;
    int hasCR;
    int hasLF;
    int docNewLine;
} VCtx;

static YErr *gErrs = NULL;
static int gNErrs = 0;
static int gErrCount = 0;
static int gWarnCount = 0;

/* ---------- plugin entry ---------- */

void __declspec(dllexport) DllAkelPadID(PLUGINVERSION *pv)
{
    pv->dwAkelDllVersion = AKELDLL;
    pv->dwExeMinVersion3x = MAKE_IDENTIFIER(-1, -1, -1, -1);
    pv->dwExeMinVersion4x = MAKE_IDENTIFIER(4, 9, 7, 0);
    pv->pPluginName = "YamlCheck";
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

/* ---------- small helpers ---------- */

static int is_sp(wchar_t c)
{
    return c == L' ' || c == L'\t';
}

static int ltrim_sp(const wchar_t *p, int len)
{
    int i = 0;
    while (i < len && is_sp(p[i])) i++;
    return i;
}

static int rtrim_sp(const wchar_t *p, int len)
{
    while (len > 0 && is_sp(p[len - 1])) len--;
    return len;
}

static int starts_dash_item(const wchar_t *p, int len)
{
    if (len <= 0 || p[0] != L'-') return 0;
    return (len == 1 || is_sp(p[1]));
}

static int tail_equals_ci(const wchar_t *path, const wchar_t *suffix)
{
    size_t pl = wcslen(path), sl = wcslen(suffix);
    size_t i;
    if (pl < sl) return 0;
    path += pl - sl;
    for (i = 0; i < sl; i++) {
        wchar_t a = path[i], b = suffix[i];
        if (a >= L'A' && a <= L'Z') a = (wchar_t)(a - L'A' + L'a');
        if (b >= L'A' && b <= L'Z') b = (wchar_t)(b - L'A' + L'a');
        if (a != b) return 0;
    }
    return 1;
}

static void add_errs(VCtx *c, int line, int col, int sev, const wchar_t *msg)
{
    YErr *ne;
    if (c->tooMany) return;
    if (c->nErrs >= YC_MAX_ERRORS) {
        c->tooMany = 1;
    }
    if (c->nErrs == c->capErrs) {
        int nc = c->capErrs ? c->capErrs * 2 : 32;
        if (nc < c->nErrs + 2) nc = c->nErrs + 2;
        ne = (YErr *)realloc(c->errs, (size_t)nc * sizeof(YErr));
        if (!ne) return;
        c->errs = ne;
        c->capErrs = nc;
    }
    {
        YErr *e = &c->errs[c->nErrs++];
        e->line = line;
        e->col = col;
        e->severity = sev;
        if (c->tooMany && msg != NULL && wcsncmp(msg, L"Слишком много", 12) != 0) {
            lstrcpynW(e->msg, L"Слишком много ошибок — проверка остановлена", 220);
        } else {
            lstrcpynW(e->msg, msg ? msg : L"", 220);
        }
    }
}

static int err_cmp(const void *a, const void *b)
{
    const YErr *ea = (const YErr *)a, *eb = (const YErr *)b;
    if (ea->line != eb->line) return ea->line < eb->line ? -1 : 1;
    if (ea->col != eb->col) return ea->col < eb->col ? -1 : 1;
    if (ea->severity != eb->severity) return ea->severity < eb->severity ? -1 : 1;
    return 0;
}

/* ---------- line preprocessing ---------- */

static void split_lines(VCtx *c, const wchar_t *text)
{
    int total = (int)wcslen(text);
    int cap = 64, n = 0, i = 0;

    c->lines = (YLine *)malloc((size_t)cap * sizeof(YLine));
    if (!c->lines) { c->nLines = 0; return; }

    while (i < total) {
        int start = i, end = i, off = 0, hasTab = 0, tabCol = 0;
        YLine *yl;
        if (n == cap) {
            YLine *nl;
            cap *= 2;
            nl = (YLine *)realloc(c->lines, (size_t)cap * sizeof(YLine));
            if (!nl) break;
            c->lines = nl;
        }
        while (end < total && text[end] != L'\r' && text[end] != L'\n') end++;
        if (end < total) {
            if (text[end] == L'\r') {
                if (end + 1 < total && text[end + 1] == L'\n') {
                    c->hasCRLF++;
                    i = end + 2;
                } else {
                    c->hasCR++;
                    i = end + 1;
                }
            } else {
                c->hasLF++;
                i = end + 1;
            }
        } else {
            i = end;
        }
        yl = &c->lines[n++];
        yl->text = text + start;
        yl->len = end - start;
        yl->lineNo = n;
        while (off < yl->len && (yl->text[off] == L' ' || yl->text[off] == L'\t')) {
            if (yl->text[off] == L'\t' && !hasTab) {
                hasTab = 1;
                tabCol = off;
            }
            off++;
        }
        yl->indent = off;
        yl->contentOff = off;
        yl->hasLeadingTab = hasTab;
        yl->tabCol = tabCol;
        yl->tabReported = 0;
        yl->empty = (off >= yl->len);
        yl->blank = (yl->empty || yl->text[off] == L'#');
        if (end >= total) break;
    }
    c->nLines = n;
}

static void prepare_line(VCtx *c, int idx)
{
    YLine *ln = &c->lines[idx];
    if (!ln->blank && ln->hasLeadingTab && !ln->tabReported) {
        ln->tabReported = 1;
        add_errs(c, ln->lineNo, ln->tabCol + 1, YS_ERROR,
                 L"Табуляция в отступе (нужны пробелы)");
    }
}

static int skip_blank(VCtx *c, int idx)
{
    while (idx < c->nLines && c->lines[idx].blank) idx++;
    return idx;
}

static int is_doc_marker_line(VCtx *c, int idx)
{
    YLine *ln = &c->lines[idx];
    const wchar_t *p = ln->text;
    if (ln->indent != 0 || ln->len < 3) return 0;
    if ((p[0] == L'-' && p[1] == L'-' && p[2] == L'-') ||
        (p[0] == L'.' && p[1] == L'.' && p[2] == L'.')) {
        if (ln->len == 3 || is_sp(p[3]) || p[3] == L'#') return 1;
    }
    return 0;
}

static int is_directive_line(VCtx *c, int idx)
{
    YLine *ln = &c->lines[idx];
    return (ln->indent == 0 && ln->len > 0 && ln->text[0] == L'%');
}

/* ---------- key / colon helpers ---------- */

static int find_colon(const wchar_t *p, int len, int *out)
{
    int i, depth = 0;
    wchar_t q = 0;
    for (i = 0; i < len; i++) {
        wchar_t ch = p[i];
        if (q) {
            if (q == L'\'' && ch == L'\'' && i + 1 < len && p[i + 1] == L'\'') { i++; continue; }
            if (q == L'"' && ch == L'\\' && i + 1 < len) { i++; continue; }
            if (ch == q) q = 0;
            continue;
        }
        if ((ch == L'\'' || ch == L'"') &&
            (i == 0 || is_sp(p[i - 1]) || p[i - 1] == L'[' || p[i - 1] == L'{' || p[i - 1] == L',')) {
            q = ch;
            continue;
        }
        if (ch == L'#' && depth == 0 && (i == 0 || is_sp(p[i - 1]))) return 0;
        if (ch == L'[' || ch == L'{') { depth++; continue; }
        if (ch == L']' || ch == L'}') { if (depth > 0) depth--; continue; }
        if (depth == 0 && ch == L':' && (i + 1 >= len || is_sp(p[i + 1]))) {
            *out = i;
            return 1;
        }
    }
    return 0;
}

static int plain_end(const wchar_t *p, int len)
{
    int i;
    for (i = 0; i < len; i++) {
        if (p[i] == L'#' && (i == 0 || is_sp(p[i - 1]))) return i;
    }
    return len;
}

static void key_norm(const wchar_t *p, int len, const wchar_t **np, int *nl)
{
    if (len >= 2 && (p[0] == L'\'' || p[0] == L'"') && p[len - 1] == p[0]) {
        *np = p + 1;
        *nl = len - 2;
    } else {
        *np = p;
        *nl = len;
    }
}

static int find_key(YKey *keys, int nKeys, const wchar_t *p, int len)
{
    int i;
    for (i = 0; i < nKeys; i++) {
        if (keys[i].len == len && wcsncmp(keys[i].ptr, p, (size_t)len) == 0)
            return keys[i].line;
    }
    return 0;
}

static void add_key(YKey **keys, int *nKeys, int *capKeys, const wchar_t *p, int len, int line)
{
    if (*nKeys == *capKeys) {
        int nc = *capKeys ? *capKeys * 2 : 16;
        YKey *nk = (YKey *)realloc(*keys, (size_t)nc * sizeof(YKey));
        if (!nk) return;
        *keys = nk;
        *capKeys = nc;
    }
    (*keys)[*nKeys].ptr = p;
    (*keys)[*nKeys].len = len;
    (*keys)[*nKeys].line = line;
    (*nKeys)++;
}

/* ---------- forward declarations ---------- */

static int parse_block(VCtx *c, int idx, int indent, int depth);
static int parse_map(VCtx *c, int idx, int mapIndent, const wchar_t *firstPtr, int firstLen, int depth);
static int parse_seq(VCtx *c, int idx, int seqIndent, const wchar_t *firstPtr, int firstLen, int depth);
static int handle_value(VCtx *c, int lineIdx, int parentIndent, int baseCol, const wchar_t *vp, int vlen, int depth);

/* ---------- flow collection validator ---------- */

static int validate_flow(VCtx *c, int lineIdx, int baseCol, const wchar_t *vp, int vlen)
{
    int li = lineIdx;
    int pos = (int)(vp - c->lines[lineIdx].text);
    wchar_t stackCh[128];
    int stackLine[128], stackCol[128];
    int depth = 0;
    wchar_t quote = 0;
    int qLine = 0, qCol = 0;

    (void)vlen;
    while (li < c->nLines) {
        YLine *ln = &c->lines[li];
        const wchar_t *p = ln->text;
        int len = ln->len;
        int i;
        for (i = pos; i < len; i++) {
            wchar_t ch = p[i];
            int col = i + 1;
            if (quote) {
                if (quote == L'"') {
                    if (ch == L'\\') {
                        if (i + 1 < len) { i++; continue; }
                        break; /* line continuation */
                    }
                    if (ch == L'"') quote = 0;
                } else {
                    if (ch == L'\'') {
                        if (i + 1 < len && p[i + 1] == L'\'') { i++; continue; }
                        quote = 0;
                    }
                }
                continue;
            }
            if (ch == L'\'' || ch == L'"') {
                quote = ch;
                qLine = ln->lineNo;
                qCol = col;
                continue;
            }
            if (ch == L'#' && (i == 0 || is_sp(p[i - 1]))) break;
            if (ch == L'[' || ch == L'{') {
                if (depth < 128) {
                    stackCh[depth] = ch;
                    stackLine[depth] = ln->lineNo;
                    stackCol[depth] = col;
                }
                depth++;
                continue;
            }
            if (ch == L']' || ch == L'}') {
                if (depth <= 0) {
                    add_errs(c, ln->lineNo, col, YS_ERROR, L"Лишняя закрывающая скобка");
                    return li + 1;
                }
                if (depth <= 128) {
                    wchar_t expected = (ch == L']') ? L'[' : L'{';
                    if (stackCh[depth - 1] != expected) {
                        add_errs(c, ln->lineNo, col, YS_ERROR, L"Несовпадающая закрывающая скобка");
                    }
                }
                depth--;
                if (depth == 0) {
                    int k = i + 1;
                    while (k < len && is_sp(p[k])) k++;
                    if (k < len && p[k] != L'#') {
                        add_errs(c, ln->lineNo, k + 1, YS_ERROR, L"Лишний текст после закрытия скобки");
                    }
                    return li + 1;
                }
                continue;
            }
        }
        if (quote) {
            li++;
            if (li >= c->nLines) {
                add_errs(c, qLine, qCol, YS_ERROR, L"Не закрыта кавычка в выражении в скобках");
                return c->nLines;
            }
            pos = 0;
            continue;
        }
        if (depth <= 0) return li + 1;
        li++;
        if (li >= c->nLines) {
            int k = (depth <= 128) ? depth - 1 : 127;
            add_errs(c, stackLine[k], stackCol[k], YS_ERROR,
                     stackCh[k] == L'[' ? L"Не закрыта квадратная скобка [" : L"Не закрыта фигурная скобка {");
            return c->nLines;
        }
        if (is_doc_marker_line(c, li)) {
            int k = (depth <= 128) ? depth - 1 : 127;
            add_errs(c, stackLine[k], stackCol[k], YS_ERROR, L"Не закрыта скобка до конца документа");
            return li;
        }
        pos = 0;
    }
    if (depth > 0) {
        int k = (depth <= 128) ? depth - 1 : 127;
        add_errs(c, stackLine[k], stackCol[k], YS_ERROR,
                 stackCh[k] == L'[' ? L"Не закрыта квадратная скобка [" : L"Не закрыта фигурная скобка {");
    } else if (quote) {
        add_errs(c, qLine, qCol, YS_ERROR, L"Не закрыта кавычка");
    }
    return c->nLines;
}

/* ---------- quoted scalar validator ---------- */

static int validate_quoted(VCtx *c, int lineIdx, int baseCol, const wchar_t *vp, int vlen)
{
    wchar_t q = vp[0];
    int openLine = c->lines[lineIdx].lineNo;
    int openCol = baseCol;
    int li = lineIdx;
    int pos = (int)(vp - c->lines[lineIdx].text) + 1;

    (void)vlen;
    while (li < c->nLines) {
        YLine *ln = &c->lines[li];
        const wchar_t *p = ln->text;
        int len = ln->len;
        int i;
        int closed = -1;

        for (i = pos; i < len; i++) {
            wchar_t ch = p[i];
            if (q == L'\'') {
                if (ch == L'\'') {
                    if (i + 1 < len && p[i + 1] == L'\'') { i++; continue; }
                    closed = i;
                    break;
                }
            } else {
                if (ch == L'\\') {
                    if (i + 1 < len) { i++; continue; }
                    break;
                }
                if (ch == L'"') {
                    closed = i;
                    break;
                }
            }
        }
        if (closed >= 0) {
            int k = closed + 1;
            while (k < len && is_sp(p[k])) k++;
            if (k < len && p[k] != L'#') {
                add_errs(c, ln->lineNo, k + 1, YS_ERROR, L"Лишний текст после строки в кавычках");
            }
            return li + 1;
        }
        li++;
        if (li >= c->nLines) {
            add_errs(c, openLine, openCol, YS_ERROR, q == L'\'' ? L"Не закрыта одинарная кавычка" : L"Не закрыта двойная кавычка");
            return c->nLines;
        }
        pos = 0;
    }
    return c->nLines;
}

/* ---------- block scalar ---------- */

static int consume_block_scalar(VCtx *c, int lineIdx, int parentIndent, int baseCol, const wchar_t *vp, int vlen)
{
    int i = 1, chomp = 0, digit = 0;
    int j;

    while (i < vlen) {
        wchar_t ch = vp[i];
        if (ch == L'+' || ch == L'-') {
            if (chomp) {
                add_errs(c, c->lines[lineIdx].lineNo, baseCol + i, YS_ERROR, L"Повторный индикатор блочного скаляра");
                break;
            }
            chomp = 1;
            i++;
        } else if (ch >= L'1' && ch <= L'9') {
            if (digit) {
                add_errs(c, c->lines[lineIdx].lineNo, baseCol + i, YS_ERROR, L"Повторный индикатор отступа блочного скаляра");
                break;
            }
            digit = 1;
            i++;
        } else {
            break;
        }
    }
    while (i < vlen && is_sp(vp[i])) i++;
    if (i < vlen && vp[i] != L'#') {
        add_errs(c, c->lines[lineIdx].lineNo, baseCol + i, YS_ERROR,
                 L"Неверный заголовок блочного скаляра (ожидается | или > с индикаторами +, -, цифрой или комментарием)");
    }

    j = lineIdx + 1;
    while (j < c->nLines) {
        YLine *ln = &c->lines[j];
        if (ln->empty) { j++; continue; }
        if (ln->indent > parentIndent) { j++; continue; }
        break;
    }
    return j;
}

/* ---------- plain scalar continuation ---------- */

static int consume_plain_continuation(VCtx *c, int lineIdx, int parentIndent)
{
    int j = lineIdx + 1;
    while (j < c->nLines) {
        YLine *ln = &c->lines[j];
        if (ln->empty) { j++; continue; }
        if (ln->blank) break;
        if (is_doc_marker_line(c, j)) break;
        if (ln->indent > parentIndent) {
            const wchar_t *p;
            int len, elen, cc, k;
            prepare_line(c, j);
            p = ln->text + ln->contentOff;
            len = ln->len - ln->contentOff;
            elen = rtrim_sp(p, plain_end(p, len));
            if (elen > 0) {
                if (starts_dash_item(p, elen) || find_colon(p, elen, &cc)) {
                    add_errs(c, ln->lineNo, ln->contentOff + 1, YS_ERROR,
                             L"Неожиданный отступ: вложенная структура после значения");
                    j++;
                    continue;
                }
                for (k = 0; k < elen; k++) {
                    if (p[k] == L':' && (k + 1 >= elen || is_sp(p[k + 1]))) {
                        add_errs(c, ln->lineNo, ln->contentOff + 1 + k, YS_ERROR,
                                 L"Двоеточие с пробелом в значении — возьмите в кавычки");
                        break;
                    }
                }
            }
            j++;
            continue;
        }
        break;
    }
    return j;
}

/* ---------- child block after empty value ---------- */

static int consume_child_block(VCtx *c, int lineIdx, int parentIndent, int depth)
{
    int j = lineIdx + 1;
    while (j < c->nLines && c->lines[j].blank) j++;
    if (j >= c->nLines) return c->nLines;
    if (is_doc_marker_line(c, j)) return j;
    if (c->lines[j].indent > parentIndent) {
        int ind = c->lines[j].indent;
        return parse_block(c, j, ind, depth + 1);
    }
    if (c->lines[j].indent == parentIndent) {
        YLine *ln = &c->lines[j];
        if (!ln->blank) {
            const wchar_t *p = ln->text + ln->contentOff;
            int len = ln->len - ln->contentOff;
            if (starts_dash_item(p, len)) {
                prepare_line(c, j);
                return parse_seq(c, j, parentIndent, NULL, 0, depth + 1);
            }
        }
    }
    return lineIdx + 1;
}

/* ---------- generic inline value ---------- */

static int handle_value(VCtx *c, int lineIdx, int parentIndent, int baseCol, const wchar_t *vp, int vlen, int depth)
{
    /* trim leading / trailing spaces */
    while (vlen > 0 && is_sp(*vp)) { vp++; vlen--; baseCol++; }
    while (vlen > 0 && is_sp(vp[vlen - 1])) vlen--;

    if (vlen == 0 || vp[0] == L'#') {
        return consume_child_block(c, lineIdx, parentIndent, depth);
    }

    /* YAML node properties: anchors and tags */
    for (;;) {
        if (vp[0] == L'&' || vp[0] == L'!') {
            int k = 0;
            while (k < vlen && !is_sp(vp[k])) k++;
            if (vp[0] == L'&' && k == 1) {
                add_errs(c, c->lines[lineIdx].lineNo, baseCol, YS_ERROR, L"Пустое имя якоря (&)");
            }
            vp += k;
            vlen -= k;
            baseCol += k;
            while (vlen > 0 && is_sp(*vp)) { vp++; vlen--; baseCol++; }
            while (vlen > 0 && is_sp(vp[vlen - 1])) vlen--;
            if (vlen == 0 || vp[0] == L'#') {
                return consume_child_block(c, lineIdx, parentIndent, depth);
            }
            continue;
        }
        break;
    }

    if (vp[0] == L'|' || vp[0] == L'>') {
        return consume_block_scalar(c, lineIdx, parentIndent, baseCol, vp, vlen);
    }
    if (vp[0] == L'[' || vp[0] == L'{') {
        return validate_flow(c, lineIdx, baseCol, vp, vlen);
    }
    if (vp[0] == L'\'' || vp[0] == L'"') {
        return validate_quoted(c, lineIdx, baseCol, vp, vlen);
    }

    /* plain scalar */
    if (starts_dash_item(vp, vlen)) {
        add_errs(c, c->lines[lineIdx].lineNo, baseCol, YS_ERROR,
                 L"Элемент списка «-» должен начинаться с новой строки");
    }

    {
        int elen = plain_end(vp, vlen);
        int i;
        elen = rtrim_sp(vp, elen);
        if (elen == 0) return consume_child_block(c, lineIdx, parentIndent, depth);
        for (i = 0; i < elen; i++) {
            if (vp[i] == L':' && (i + 1 >= elen || is_sp(vp[i + 1]))) {
                add_errs(c, c->lines[lineIdx].lineNo, baseCol + i, YS_ERROR,
                         L"Двоеточие с пробелом в значении — возьмите в кавычки");
                break;
            }
        }
    }
    return consume_plain_continuation(c, lineIdx, parentIndent);
}

/* ---------- mapping ---------- */

static int map_entry(VCtx *c, int lineIdx, int mapIndent, int baseCol, const wchar_t *p, int len, int depth,
                     YKey **keys, int *nKeys, int *capKeys)
{
    int colon = 0;
    int ly = c->lines[lineIdx].lineNo;
    const wchar_t *vp;
    int vlen, vcol;

    if (!find_colon(p, len, &colon)) {
        return lineIdx + 1;
    }

    {
        int klen = colon;
        while (klen > 0 && is_sp(p[klen - 1])) klen--;
        if (klen == 0) {
            add_errs(c, ly, baseCol, YS_ERROR, L"Пустой ключ");
        } else {
            const wchar_t *kp, *nkp;
            int kl, nkl, firstLine;
            key_norm(p, klen, &nkp, &nkl);
            kp = p;
            kl = klen;
            (void)kp;
            (void)kl;
            /* YAML allows several merge keys */
            if (!(nkl == 2 && nkp[0] == L'<' && nkp[1] == L'<')) {
                firstLine = find_key(*keys, *nKeys, nkp, nkl);
                if (firstLine > 0) {
                    wchar_t kb[80], msg[260];
                    int cp = klen < 60 ? klen : 60;
                    memcpy(kb, p, (size_t)cp * sizeof(wchar_t));
                    kb[cp] = 0;
                    swprintf(msg, 260, L"Дубликат ключа: «%ls» (первый раз в строке %d)", kb, firstLine);
                    add_errs(c, ly, baseCol, YS_ERROR, msg);
                } else {
                    add_key(keys, nKeys, capKeys, nkp, nkl, ly);
                }
            }
        }
    }

    vp = p + colon + 1;
    vlen = len - (colon + 1);
    vcol = baseCol + colon + 1;
    return handle_value(c, lineIdx, mapIndent, vcol, vp, vlen, depth + 1);
}

static int parse_map(VCtx *c, int idx, int mapIndent, const wchar_t *firstPtr, int firstLen, int depth)
{
    YKey *keys = NULL;
    int nKeys = 0, capKeys = 0;
    int cur = idx;

    if (depth > YC_MAX_DEPTH) {
        add_errs(c, c->lines[idx].lineNo, 1, YS_ERROR, L"Слишком глубокая вложенность");
        return idx + 1;
    }

    if (firstPtr) {
        int next = map_entry(c, cur, mapIndent, mapIndent + 1, firstPtr, firstLen, depth, &keys, &nKeys, &capKeys);
        cur = (next > cur) ? next : cur + 1;
    }

    for (;;) {
        YLine *ln;
        const wchar_t *p;
        int len, colon;

        cur = skip_blank(c, cur);
        if (cur >= c->nLines) break;
        if (is_doc_marker_line(c, cur)) break;
        ln = &c->lines[cur];
        prepare_line(c, cur);
        if (ln->indent < mapIndent) break;
        if (ln->indent > mapIndent) {
            add_errs(c, ln->lineNo, ln->indent + 1, YS_ERROR, L"Неожиданный отступ");
            cur++;
            continue;
        }
        p = ln->text + ln->contentOff;
        len = ln->len - ln->contentOff;

        if (p[0] == L'?' && (len == 1 || is_sp(p[1]))) {
            /* explicit key: remember it for duplicate diagnostics if simple */
            int off = ltrim_sp(p + 1, len - 1);
            int klen = rtrim_sp(p + 1 + off, len - 1 - off);
            if (klen > 0) {
                const wchar_t *nkp;
                int nkl, firstLine;
                key_norm(p + 1 + off, klen, &nkp, &nkl);
                firstLine = find_key(keys, nKeys, nkp, nkl);
                if (firstLine > 0) {
                    wchar_t kb[80], msg[260];
                    int cp = klen < 60 ? klen : 60;
                    memcpy(kb, p + 1 + off, (size_t)cp * sizeof(wchar_t));
                    kb[cp] = 0;
                    swprintf(msg, 260, L"Дубликат ключа: «%ls» (первый раз в строке %d)", kb, firstLine);
                    add_errs(c, ln->lineNo, ln->contentOff + 3, YS_ERROR, msg);
                } else {
                    add_key(&keys, &nKeys, &capKeys, nkp, nkl, ln->lineNo);
                }
            }
            cur++;
            continue;
        }
        if (p[0] == L':' && (len == 1 || is_sp(p[1]))) {
            int next = handle_value(c, cur, mapIndent, ln->contentOff + 2, p + 1, len - 1, depth + 1);
            cur = (next > cur) ? next : cur + 1;
            continue;
        }
        if (!find_colon(p, len, &colon)) {
            add_errs(c, ln->lineNo, ln->contentOff + 1, YS_ERROR, L"Ожидается «ключ: значение»");
            cur++;
            continue;
        }
        {
            int next = map_entry(c, cur, mapIndent, ln->contentOff + 1, p, len, depth, &keys, &nKeys, &capKeys);
            cur = (next > cur) ? next : cur + 1;
        }
    }
    free(keys);
    return cur;
}

/* ---------- sequence ---------- */

static int seq_item(VCtx *c, int lineIdx, int seqIndent, int baseCol, const wchar_t *p, int len, int depth)
{
    int off, rlen, baseRest, colon;
    const wchar_t *rp;

    if (len <= 0 || p[0] != L'-') return lineIdx + 1;
    off = 1;
    while (off < len && is_sp(p[off])) off++;
    rp = p + off;
    rlen = len - off;
    baseRest = baseCol + off;
    rlen = rtrim_sp(rp, rlen);

    if (rlen == 0 || rp[0] == L'#') {
        return consume_child_block(c, lineIdx, seqIndent, depth);
    }
    if (starts_dash_item(rp, rlen)) {
        int nestedIndent = baseRest - 1;
        return parse_seq(c, lineIdx, nestedIndent, rp, rlen, depth + 1);
    }
    if (find_colon(rp, rlen, &colon)) {
        int mapIndent = baseRest - 1;
        return parse_map(c, lineIdx, mapIndent, rp, rlen, depth + 1);
    }
    return handle_value(c, lineIdx, seqIndent, baseRest, rp, rlen, depth + 1);
}

static int parse_seq(VCtx *c, int idx, int seqIndent, const wchar_t *firstPtr, int firstLen, int depth)
{
    int cur = idx;

    if (depth > YC_MAX_DEPTH) {
        add_errs(c, c->lines[idx].lineNo, 1, YS_ERROR, L"Слишком глубокая вложенность");
        return idx + 1;
    }

    if (firstPtr) {
        int next = seq_item(c, cur, seqIndent, seqIndent + 1, firstPtr, firstLen, depth);
        cur = (next > cur) ? next : cur + 1;
    }

    for (;;) {
        YLine *ln;
        const wchar_t *p;
        int len;

        cur = skip_blank(c, cur);
        if (cur >= c->nLines) break;
        if (is_doc_marker_line(c, cur)) break;
        ln = &c->lines[cur];
        prepare_line(c, cur);
        if (ln->indent < seqIndent) break;
        if (ln->indent > seqIndent) {
            add_errs(c, ln->lineNo, ln->indent + 1, YS_ERROR, L"Неожиданный отступ");
            cur++;
            continue;
        }
        p = ln->text + ln->contentOff;
        len = ln->len - ln->contentOff;
        if (!starts_dash_item(p, len)) break;
        {
            int next = seq_item(c, cur, seqIndent, ln->contentOff + 1, p, len, depth);
            cur = (next > cur) ? next : cur + 1;
        }
    }
    return cur;
}

/* ---------- block dispatcher ---------- */

static int parse_block(VCtx *c, int idx, int indent, int depth)
{
    YLine *ln;
    const wchar_t *p;
    int len, colon;

    idx = skip_blank(c, idx);
    if (idx >= c->nLines) return c->nLines;
    if (is_doc_marker_line(c, idx)) return idx;
    ln = &c->lines[idx];
    indent = ln->indent;
    prepare_line(c, idx);
    p = ln->text + ln->contentOff;
    len = ln->len - ln->contentOff;

    if (starts_dash_item(p, len)) {
        return parse_seq(c, idx, indent, NULL, 0, depth + 1);
    }
    if (ln->indent == 0 && p[0] == L'?' && (len == 1 || is_sp(p[1]))) {
        /* root explicit mapping */
        return parse_map(c, idx, indent, NULL, 0, depth + 1);
    }
    if (find_colon(p, len, &colon)) {
        return parse_map(c, idx, indent, NULL, 0, depth + 1);
    }
    /* scalar block (possibly multiline) */
    return handle_value(c, idx, indent - 1, ln->contentOff + 1, p, len, depth + 1);
}

/* ---------- top-level validation ---------- */

static void validate_text(VCtx *c, const wchar_t *text)
{
    int i = 0;
    split_lines(c, text);
    if (c->nLines == 0) return;

    if (c->docNewLine == NEWLINE_WIN) {
        add_errs(c, 1, 1, YS_WARN,
                 L"CRLF: для Linux лучше LF (Правка → Формат перевода строки → Unix)");
    }

    while (i < c->nLines) {
        int next;
        i = skip_blank(c, i);
        if (i >= c->nLines) break;
        if (is_doc_marker_line(c, i) || is_directive_line(c, i)) {
            i++;
            continue;
        }
        {
            YLine *ln = &c->lines[i];
            next = parse_block(c, i, ln->indent, 0);
            if (next <= i) {
                prepare_line(c, i);
                add_errs(c, ln->lineNo, ln->contentOff + 1, YS_ERROR, L"Не удалось разобрать строку");
                next = i + 1;
            }
        }
        i = next;
        i = skip_blank(c, i);
        if (i >= c->nLines) break;
        if (is_doc_marker_line(c, i) || is_directive_line(c, i)) {
            i++;
            continue;
        }
        {
            YLine *ln = &c->lines[i];
            prepare_line(c, i);
            add_errs(c, ln->lineNo, ln->indent + 1, YS_ERROR, L"Неожиданный текст вне блока");
            i++;
        }
    }
    if (c->nErrs > 1) {
        qsort(c->errs, (size_t)c->nErrs, sizeof(YErr), err_cmp);
    }
}

/* ======================================================================== */
/*                              UI part                                     */
/* ======================================================================== */

static void HideDock(void);
static void DoCheck(void);

static HWND GetActiveEdit(void)
{
    if (!hMainWnd) return NULL;
    return (HWND)SendMessage(hMainWnd, AKD_GETFRAMEINFO, FI_WNDEDIT, 0);
}

static int find_selected_row(void)
{
    if (!hWndList) return -1;
    return (int)SendMessage(hWndList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
}

static void JumpToError(const YErr *e)
{
    HWND hEdit = GetActiveEdit();
    int line, lineCount;
    AECHARINDEX ciLine, ciPos;

    if (!hEdit || !e) return;
    if (hLastValidatedEdit && hEdit != hLastValidatedEdit) return;

    line = e->line - 1;
    if (line < 0) line = 0;
    lineCount = (int)SendMessage(hEdit, AEM_GETLINENUMBER, (WPARAM)AEGL_LINECOUNT, 0);
    if (lineCount <= 0) return;
    if (line >= lineCount) line = lineCount - 1;

    ZeroMemory(&ciLine, sizeof(ciLine));
    if (!SendMessage(hEdit, AEM_GETLINEINDEX, (WPARAM)line, (LPARAM)&ciLine)) return;
    ciPos = ciLine;
    if (e->col > 1) {
        AEINDEXOFFSET io;
        ZeroMemory(&io, sizeof(io));
        io.ciCharIn = &ciLine;
        io.ciCharOut = &ciPos;
        io.nOffset = e->col - 1;
        io.nNewLine = AELB_ASIS;
        SendMessage(hEdit, AEM_INDEXOFFSET, 0, (LPARAM)&io);
    }
    SetFocus(hEdit);
    SendMessage(hEdit, AEM_EXSETSEL, (WPARAM)&ciPos, (LPARAM)&ciPos);
    SendMessage(hEdit, EM_SCROLLCARET, 0, 0);
}

static void JumpSelected(void)
{
    int row = find_selected_row();
    LVITEMW it;

    if (row < 0) return;
    ZeroMemory(&it, sizeof(it));
    it.iItem = row;
    it.mask = LVIF_PARAM;
    if (!SendMessage(hWndList, LVM_GETITEMW, 0, (LPARAM)&it)) return;
    if (it.lParam < 0 || it.lParam >= (LPARAM)gNErrs) return;
    JumpToError(&gErrs[it.lParam]);
}

static void SetListColumnWidths(void)
{
    RECT rc;
    LVCOLUMNW col;
    int width, msgw;
    if (!hWndList || !hWndDock) return;
    GetClientRect(hWndList, &rc);
    width = rc.right - rc.left;
    msgw = width - 46 - 46 - 22;
    if (msgw < 60) msgw = 60;
    ZeroMemory(&col, sizeof(col));
    col.mask = LVCF_WIDTH;
    col.cx = msgw;
    SendMessage(hWndList, LVM_SETCOLUMNW, 2, (LPARAM)&col);
}

static void InsertListRow(int row, const wchar_t *c1, const wchar_t *c2, const wchar_t *c3, LPARAM lParam)
{
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.mask = LVIF_TEXT | LVIF_PARAM;
    it.iItem = row;
    it.pszText = (LPWSTR)c1;
    it.lParam = lParam;
    SendMessage(hWndList, LVM_INSERTITEMW, 0, (LPARAM)&it);

    ZeroMemory(&it, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = row;
    it.iSubItem = 1;
    it.pszText = (LPWSTR)c2;
    SendMessage(hWndList, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);

    it.iSubItem = 2;
    it.pszText = (LPWSTR)c3;
    SendMessage(hWndList, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
}

static void PopulateList(void)
{
    int i;
    if (!hWndList) return;
    SendMessage(hWndList, WM_SETREDRAW, FALSE, 0);
    SendMessage(hWndList, LVM_DELETEALLITEMS, 0, 0);
    if (gNErrs == 0) {
        InsertListRow(0, L"", L"", L"Синтаксических ошибок не найдено", (LPARAM)-1);
    } else {
        for (i = 0; i < gNErrs; i++) {
            wchar_t l1[16], l2[16];
            swprintf(l1, 16, L"%d", gErrs[i].line);
            swprintf(l2, 16, L"%d", gErrs[i].col);
            InsertListRow(i, l1, l2, gErrs[i].msg, (LPARAM)i);
        }
    }
    SendMessage(hWndList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hWndList, NULL, TRUE);
    SetListColumnWidths();
}

static void ShowDock(void)
{
    if (bEmbedded) {
        bDockShown = TRUE;
        if (hWndDock) PostMessageW(GetParent(hWndDock), YamlNotifyMsg(), 1, (LPARAM)hWndDock);
        return;
    }
    if (!lpDock) return;
    if (!bDockShown) {
        SendMessage(hMainWnd, AKD_DOCK, DK_SHOW, (LPARAM)lpDock);
        bDockShown = TRUE;
        SendMessage(hMainWnd, AKD_RESIZE, 0, 0);
    }
}

static void HideDock(void)
{
    if (bEmbedded) {
        bDockShown = FALSE;
        hLastValidatedEdit = NULL;
        return;
    }
    if (!lpDock) return;
    if (bDockShown) {
        SendMessage(hMainWnd, AKD_DOCK, DK_HIDE, (LPARAM)lpDock);
        bDockShown = FALSE;
        SendMessage(hMainWnd, AKD_RESIZE, 0, 0);
    }
    hLastValidatedEdit = NULL;
}

static LRESULT HandleListCustomDraw(LPNMHDR hdr, LRESULT *pResult)
{
    LPNMLVCUSTOMDRAW cd = (LPNMLVCUSTOMDRAW)hdr;
    if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
        *pResult = CDRF_NOTIFYITEMDRAW;
        return TRUE;
    }
    if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
        int idx = (int)cd->nmcd.lItemlParam;
        if (idx >= 0 && idx < gNErrs) {
            if (gErrs[idx].severity == YS_ERROR) cd->clrText = RGB(180, 35, 24);
            else if (gErrs[idx].severity == YS_WARN) cd->clrText = RGB(154, 52, 18);
            else cd->clrText = RGB(17, 99, 41);
        } else {
            cd->clrText = RGB(17, 99, 41);
        }
        *pResult = CDRF_NEWFONT;
        return TRUE;
    }
    *pResult = CDRF_DODEFAULT;
    return FALSE;
}

static LRESULT CALLBACK DockProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_SIZE) {
        int w = LOWORD(lParam) - YC_RESIZE_EDGE;
        int h = HIWORD(lParam);
        if (w < 0) w = 0;
        if (hWndList) {
            int lw = w - 2;
            int lh = h - YC_HEADER_H - 1;
            if (lw < 0) lw = 0;
            if (lh < 0) lh = 0;
            MoveWindow(hWndList, 1, YC_HEADER_H, lw, lh, TRUE);
            SetListColumnWidths();
        }
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        HBRUSH br;
        HPEN pen;
        HGDIOBJ oldPen, oldFont;
        int w;

        GetClientRect(hwnd, &rc);
        w = rc.right - rc.left;

        br = CreateSolidBrush(RGB(246, 248, 250));
        FillRect(hdc, &rc, br);
        DeleteObject(br);

        /* bottom border under header */
        pen = CreatePen(PS_SOLID, 1, RGB(216, 222, 228));
        oldPen = SelectObject(hdc, pen);
        MoveToEx(hdc, 0, YC_HEADER_H - 1, NULL);
        LineTo(hdc, w - YC_RESIZE_EDGE, YC_HEADER_H - 1);
        SelectObject(hdc, oldPen);
        DeleteObject(pen);

        /* right resize strip */
        if (w > YC_RESIZE_EDGE) {
            RECT strip, dot;
            int cx, cy, k;
            HBRUSH dotBr;
            strip.left = w - YC_RESIZE_EDGE;
            strip.top = rc.top;
            strip.right = w;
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
            cx = strip.left + YC_RESIZE_EDGE / 2 - 1;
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

        /* header texts */
        SetBkMode(hdc, TRANSPARENT);
        oldFont = SelectObject(hdc, hFontTitle);
        SetTextColor(hdc, RGB(gHeaderColorR, gHeaderColorG, gHeaderColorB));
        {
            RECT rt;
            rt.left = 10;
            rt.top = 5;
            rt.right = rc.right - YC_RESIZE_EDGE - 30;
            rt.bottom = 22;
            DrawTextW(hdc, gHeaderTitle, -1, &rt, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        }
        SelectObject(hdc, hFontSub);
        SetTextColor(hdc, RGB(87, 96, 106));
        {
            RECT rt;
            rt.left = 10;
            rt.top = 21;
            rt.right = rc.right - YC_RESIZE_EDGE - 30;
            rt.bottom = YC_HEADER_H - 3;
            DrawTextW(hdc, gCheckedFile, -1, &rt, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_PATH_ELLIPSIS);
        }
        SelectObject(hdc, hFontTitle);
        SetTextColor(hdc, RGB(120, 130, 140));
        {
            RECT rx;
            rx.left = rc.right - YC_RESIZE_EDGE - 26;
            rx.top = 6;
            rx.right = rc.right - YC_RESIZE_EDGE - 6;
            rx.bottom = 26;
            DrawTextW(hdc, L"×", 1, &rx, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(hdc, oldFont);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_TIMER) {
        if (wParam == YC_TIMER_ID && bDockShown && !bEmbedded) {
            HWND hCur = GetActiveEdit();
            if (!hCur || hCur != hLastValidatedEdit) HideDock();
        }
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        RECT rc;
        int x = (int)(short)LOWORD(lParam);
        int y = (int)(short)HIWORD(lParam);
        GetClientRect(hwnd, &rc);
        if (y < YC_HEADER_H && x >= rc.right - YC_RESIZE_EDGE - 28 && x < rc.right - YC_RESIZE_EDGE - 2) {
            HideDock();
            return 0;
        }
        return 0;
    }
    if (msg == WM_SETFOCUS) {
        if (hWndList) SetFocus(hWndList);
        return 0;
    }
    if (msg == WM_NOTIFY) {
        NMHDR *hdr = (NMHDR *)lParam;
        if (hdr && hdr->hwndFrom == hWndList) {
            if (hdr->code == NM_CUSTOMDRAW) {
                LRESULT res = 0;
                HandleListCustomDraw(hdr, &res);
                return res;
            }
            if (hdr->code == NM_CLICK || hdr->code == NM_DBLCLK) {
                JumpSelected();
                return 0;
            }
            if (hdr->code == LVN_KEYDOWN) {
                NMLVKEYDOWN *kd = (NMLVKEYDOWN *)lParam;
                if (kd->wVKey == VK_RETURN) JumpSelected();
                else if (kd->wVKey == VK_ESCAPE) HideDock();
                return 0;
            }
        }
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(hwnd, YC_TIMER_ID);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void CreateUiFonts(void)
{
    NONCLIENTMETRICSW ncm;
    LOGFONTW lf;
    HDC hdc;

    ZeroMemory(&ncm, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        hFontList = CreateFontIndirectW(&ncm.lfMessageFont);
    }

    hdc = GetDC(NULL);
    ZeroMemory(&lf, sizeof(lf));
    lf.lfHeight = -MulDiv(10, GetDeviceCaps(hdc, LOGPIXELSY), 72);
    lf.lfWeight = FW_SEMIBOLD;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lstrcpynW(lf.lfFaceName, L"Segoe UI", LF_FACESIZE);
    hFontTitle = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(8, GetDeviceCaps(hdc, LOGPIXELSY), 72);
    lf.lfWeight = FW_NORMAL;
    hFontSub = CreateFontIndirectW(&lf);
    ReleaseDC(NULL, hdc);
}

static void DestroyUiFonts(void)
{
    if (hFontTitle) { DeleteObject(hFontTitle); hFontTitle = NULL; }
    if (hFontSub) { DeleteObject(hFontSub); hFontSub = NULL; }
    if (hFontList) { DeleteObject(hFontList); hFontList = NULL; }
}

static BOOL CreateDock(void)
{
    WNDCLASSEXW wc;
    DOCK dk;
    LVCOLUMNW col;
    INITCOMMONCONTROLSEX icc;

    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DockProc;
    wc.hInstance = hInstanceDLL;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AkelPadYamlCheckDock";
    RegisterClassExW(&wc);

    {
        HWND hHost = (HWND)GetPropW(hMainWnd, L"AkelPadSidePanelHost");
        if (hHost) {
            bEmbedded = TRUE;
            CreateUiFonts();
            hWndDock = CreateWindowExW(0, wc.lpszClassName, L"Проверка YAML",
                                       WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                       0, 0, YC_DOCK_WIDTH, YC_DOCK_HEIGHT,
                                       hHost, NULL, hInstanceDLL, NULL);
            if (!hWndDock) { bEmbedded = FALSE; DestroyUiFonts(); return FALSE; }
            hWndList = CreateWindowExW(0, WC_LISTVIEWW, L"",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER |
                                       LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                       1, YC_HEADER_H, YC_DOCK_WIDTH - YC_RESIZE_EDGE - 2, YC_DOCK_HEIGHT - YC_HEADER_H - 1,
                                       hWndDock, (HMENU)(INT_PTR)YC_ID_LIST, hInstanceDLL, NULL);
            if (hWndList) {
                ListView_SetExtendedListViewStyle(hWndList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
                if (hFontList) SendMessage(hWndList, WM_SETFONT, (WPARAM)hFontList, TRUE);
                ZeroMemory(&col, sizeof(col));
                col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
                col.fmt = LVCFMT_RIGHT; col.cx = 46; col.pszText = L"Стр.";
                SendMessage(hWndList, LVM_INSERTCOLUMNW, 0, (LPARAM)&col);
                col.pszText = L"Столб.";
                SendMessage(hWndList, LVM_INSERTCOLUMNW, 1, (LPARAM)&col);
                col.fmt = LVCFMT_LEFT; col.cx = 300; col.pszText = L"Сообщение";
                SendMessage(hWndList, LVM_INSERTCOLUMNW, 2, (LPARAM)&col);
            }
            SetTimer(hWndDock, YC_TIMER_ID, 250, NULL);
            return TRUE;
        }
    }

    CreateUiFonts();
    if (!hFontTitle || !hFontSub) {
        /* fallbacks should not normally happen */
    }

    ZeroMemory(&dk, sizeof(dk));
    dk.dwFlags = 0;
    dk.nSide = DKS_LEFT;
    dk.rcSize.left = 0;
    dk.rcSize.top = 0;
    dk.rcSize.right = YC_DOCK_WIDTH;
    dk.rcSize.bottom = YC_DOCK_HEIGHT;

    lpDock = (DOCK *)SendMessage(hMainWnd, AKD_DOCK, DK_ADD, (LPARAM)&dk);
    if (!lpDock) {
        DestroyUiFonts();
        return FALSE;
    }

    hWndDock = CreateWindowExW(0, wc.lpszClassName, L"Проверка YAML",
                               WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                               0, 0, YC_DOCK_WIDTH, YC_DOCK_HEIGHT,
                               hMainWnd, NULL, hInstanceDLL, NULL);
    if (!hWndDock) {
        SendMessage(hMainWnd, AKD_DOCK, DK_DELETE, (LPARAM)lpDock);
        lpDock = NULL;
        DestroyUiFonts();
        return FALSE;
    }
    if (!lpDock->rcSize.right || !lpDock->rcSize.bottom) {
        lpDock->rcSize.left = 0;
        lpDock->rcSize.top = 0;
        lpDock->rcSize.right = YC_DOCK_WIDTH;
        lpDock->rcSize.bottom = YC_DOCK_HEIGHT;
    }

    hWndList = CreateWindowExW(0, WC_LISTVIEWW, L"",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER |
                               LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                               1, YC_HEADER_H, YC_DOCK_WIDTH - YC_RESIZE_EDGE - 2, YC_DOCK_HEIGHT - YC_HEADER_H - 1,
                               hWndDock, (HMENU)(INT_PTR)YC_ID_LIST, hInstanceDLL, NULL);
    if (hWndList) {
        ListView_SetExtendedListViewStyle(hWndList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
        if (hFontList) SendMessage(hWndList, WM_SETFONT, (WPARAM)hFontList, TRUE);
        ZeroMemory(&col, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        col.fmt = LVCFMT_RIGHT;
        col.cx = 46;
        col.pszText = L"Стр.";
        SendMessage(hWndList, LVM_INSERTCOLUMNW, 0, (LPARAM)&col);
        col.fmt = LVCFMT_RIGHT;
        col.cx = 46;
        col.pszText = L"Столб.";
        SendMessage(hWndList, LVM_INSERTCOLUMNW, 1, (LPARAM)&col);
        col.fmt = LVCFMT_LEFT;
        col.cx = 300;
        col.pszText = L"Сообщение";
        SendMessage(hWndList, LVM_INSERTCOLUMNW, 2, (LPARAM)&col);
    }

    lpDock->hWnd = hWndDock;
    SendMessage(hMainWnd, AKD_DOCK, DK_SUBCLASS, (LPARAM)lpDock);
    lpDock->dwFlags |= DKF_HIDDEN;
    bDockShown = FALSE;
    SetTimer(hWndDock, YC_TIMER_ID, 250, NULL);
    return TRUE;
}

static void DoCheck(void)
{
    HWND hEdit;
    const wchar_t *file;
    GETTEXTRANGE gtr;
    VCtx c;

    hEdit = GetActiveEdit();
    if (!hEdit) {
        MessageBoxW(hMainWnd, L"Нет активного документа.", L"Проверка YAML", MB_OK | MB_ICONINFORMATION);
        return;
    }
    file = (const wchar_t *)SendMessage(hMainWnd, AKD_GETFRAMEINFO, FI_FILEW, 0);
    if (file && *file) {
        const wchar_t *name = file;
        const wchar_t *p;
        for (p = file; *p; p++) {
            if (*p == L'\\' || *p == L'/') name = p + 1;
        }
        {
            const wchar_t *dot = wcsrchr(name, L'.');
            if (dot && dot[1] != 0 && !tail_equals_ci(file, L".yaml") && !tail_equals_ci(file, L".yml")) {
                MessageBoxW(hMainWnd, L"Активный файл не .yaml/.yml.", L"Проверка YAML", MB_OK | MB_ICONINFORMATION);
                return;
            }
        }
    }
    if (!hWndDock) {
        if (!CreateDock()) {
            MessageBoxW(hMainWnd, L"Не удалось создать панель проверки YAML.", L"Проверка YAML", MB_OK | MB_ICONERROR);
            return;
        }
    }

    ZeroMemory(&gtr, sizeof(gtr));
    gtr.cpMin = 0;
    gtr.cpMax = -1;
    {
        static const wchar_t emptyText[] = L"";
        const wchar_t *text = NULL;
        INT_PTR textLen = (INT_PTR)SendMessage(hMainWnd, AKD_GETTEXTLENGTH, (WPARAM)hEdit, 0);
        if (textLen <= 0) {
            text = emptyText;
        } else if (SendMessage(hMainWnd, AKD_GETTEXTRANGEW, (WPARAM)hEdit, (LPARAM)&gtr) && gtr.pText) {
            text = (const wchar_t *)gtr.pText;
        } else {
            MessageBoxW(hMainWnd, L"Не удалось прочитать текст документа.", L"Проверка YAML", MB_OK | MB_ICONERROR);
            return;
        }

        ZeroMemory(&c, sizeof(c));
        c.docNewLine = (int)SendMessage(hMainWnd, AKD_GETFRAMEINFO, FI_NEWLINE, 0);
        validate_text(&c, text);
        if (gtr.pText) SendMessage(hMainWnd, AKD_FREETEXT, 0, (LPARAM)gtr.pText);
    }

    if (gErrs) { free(gErrs); gErrs = NULL; }
    gErrs = c.errs;
    gNErrs = c.nErrs;
    if (c.lines) free(c.lines);

    gErrCount = 0;
    gWarnCount = 0;
    {
        int i;
        for (i = 0; i < gNErrs; i++) {
            if (gErrs[i].severity == YS_ERROR) gErrCount++;
            else if (gErrs[i].severity == YS_WARN) gWarnCount++;
        }
    }

    if (file && *file) lstrcpynW(gCheckedFile, file, MAX_PATH);
    else lstrcpynW(gCheckedFile, L"Без имени", MAX_PATH);

    if (gErrCount > 0) {
        if (gWarnCount > 0) swprintf(gHeaderTitle, 160, L"Ошибок: %d, предупреждений: %d", gErrCount, gWarnCount);
        else swprintf(gHeaderTitle, 160, L"Ошибок: %d", gErrCount);
        gHeaderColorR = 180; gHeaderColorG = 35; gHeaderColorB = 24;
    } else if (gWarnCount > 0) {
        swprintf(gHeaderTitle, 160, L"Ошибок нет, предупреждений: %d", gWarnCount);
        gHeaderColorR = 154; gHeaderColorG = 52; gHeaderColorB = 18;
    } else {
        lstrcpynW(gHeaderTitle, L"Ошибок нет — YAML корректен", 160);
        gHeaderColorR = 17; gHeaderColorG = 99; gHeaderColorB = 41;
    }

    hLastValidatedEdit = hEdit;
    PopulateList();
    ShowDock();
    if (hWndDock) InvalidateRect(hWndDock, NULL, TRUE);
}

static void InitMain(void)
{
    CreateDock();
    bInitMain = TRUE;
}

static void UninitMain(void)
{
    if (hWndList) {
        DestroyWindow(hWndList);
        hWndList = NULL;
    }
    if (lpDock) {
        SendMessage(hMainWnd, AKD_DOCK, DK_DELETE, (LPARAM)lpDock);
        lpDock = NULL;
    }
    if (hWndDock) {
        DestroyWindow(hWndDock);
        hWndDock = NULL;
    }
    DestroyUiFonts();
    if (gErrs) { free(gErrs); gErrs = NULL; gNErrs = 0; }
    bDockShown = FALSE;
    hLastValidatedEdit = NULL;
    if (hMainWnd) SendMessage(hMainWnd, AKD_RESIZE, 0, 0);
    bInitMain = FALSE;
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
        if (nAction == DLLA_YAML_CHECK) DoCheck();
        pd->nUnload = UD_NONUNLOAD_UNCHANGE;
        return;
    }

    if (bInitMain) {
        UninitMain();
    } else {
        InitMain();
        pd->nUnload = UD_NONUNLOAD_ACTIVE;
    }
}
