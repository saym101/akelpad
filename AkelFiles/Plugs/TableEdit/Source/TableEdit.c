#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <wchar.h>
#include <stdlib.h>
#include <string.h>
#include "../../Coder/Source/AkelEdit.h"
#include "../../Coder/Source/AkelDLL.h"

#define DLLA_TABLE_EDIT   1
#define DLLA_TABLE_ALIGN  2

#define MAX_ROWS   100
#define MAX_COLS   20
#define MAX_CELLS  600
#define ROW_H      24
#define DEFAULT_COLS 5
#define DEFAULT_ROWS 20
#define DEFAULT_COLW 14
#define MIN_COLW   4
#define MAX_COLW   60
#define BG_NONE    ((COLORREF)0xFFFFFFFF)
#define SEL_BG     RGB(204, 232, 255)

#define IDC_BTN_ADDROW   1001
#define IDC_BTN_DELROW   1002
#define IDC_BTN_ADDCOL   1003
#define IDC_BTN_DELCOL   1004
#define IDC_BTN_MERGE    1005
#define IDC_BTN_SPLIT    1006
#define IDC_BTN_ALIGNL   1007
#define IDC_BTN_ALIGNC   1008
#define IDC_BTN_ALIGNR   1009
#define IDC_BTN_COLOR    1010
#define IDC_BTN_NOCOLOR  1011
#define IDC_BTN_WMINUS   1012
#define IDC_BTN_WPLUS    1013
#define IDC_STATIC_WVAL  1014
#define IDC_STATIC_WLBL  1015
#define IDC_STATIC_UNIT  1016
#define IDC_RADIO_GFM    1017
#define IDC_RADIO_HTML   1018
#define IDC_STATIC_STATUS 1019
#define IDC_GRIDHOST     1020
#define IDC_STATIC_HINT  1021

typedef struct {
    wchar_t *text;
    COLORREF bg;
    int align;      /* 0 left, 1 center, 2 right */
    int rowspan;
    int colspan;
} Cell;

typedef struct {
    int rows;
    int cols;
    int colw[MAX_COLS];
    Cell *cells;
} Table;

typedef struct {
    HWND hwnd;
    int row;
    int col;
    WNDPROC orig;
} CellCtrl;

typedef struct {
    wchar_t *p;
    int len;
    int cap;
} WBuf;

typedef struct {
    int start;
    int end;
} LineSpan;

typedef struct {
    int row;
    int col;
    int colspan;
    int rowspan;
    int align;
    COLORREF bg;
    wchar_t *text;
} CellDef;

typedef struct {
    wchar_t name[16];
    BOOL closing;
    int colspan;
    int rowspan;
    int align;
    BOOL hasBg;
    COLORREF bg;
    int widthPx;
} TagInfo;

typedef struct {
    COLORREF cr;
    HBRUSH br;
} BrushCache;

static HINSTANCE hInstanceDLL = NULL;
static HWND hMainWnd = NULL;
static BOOL bInitCommon = FALSE;

static struct {
    HWND hDlg;
    HWND hGrid;
    HWND hStatus;
    HWND hWidthVal;
    HFONT hFontUi;
    HFONT hFontCell;
    Table tbl;
    CellCtrl **ctrls;
    int ctrlN;
    int selR1, selC1, selR2, selC2;
    int curRow, curCol;
    int anchorR, anchorC;
    BOOL suppressFocus;
    BOOL formatHtml;
    int scrollX, scrollY;
    int targetStart, targetEnd;
    int insertMode; /* 0 = replace range, 1 = insert after non-empty line */
    wchar_t *result;
    BrushCache brushes[64];
    int nBrush;
    COLORREF custColors[16];
} G;

/* ---------------------------------------------------------------- utils */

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

static HWND GetActiveEdit(void)
{
    if (!hMainWnd) return NULL;
    return (HWND)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_WNDEDIT, 0);
}

static void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) ExitProcess(1);
    return p;
}

static void *xcalloc(size_t n, size_t sz)
{
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) ExitProcess(1);
    return p;
}

static wchar_t *xwcsndup(const wchar_t *s, int n)
{
    wchar_t *p;
    if (n < 0) n = 0;
    p = (wchar_t *)xmalloc((size_t)(n + 1) * sizeof(wchar_t));
    if (n) memcpy(p, s, (size_t)n * sizeof(wchar_t));
    p[n] = 0;
    return p;
}

static wchar_t *xwcsdup(const wchar_t *s)
{
    if (!s) return NULL;
    return xwcsndup(s, (int)wcslen(s));
}

static BOOL IsSpaceW(wchar_t c)
{
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

static void BufInit(WBuf *b)
{
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
}

static void BufFree(WBuf *b)
{
    if (b->p) free(b->p);
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
}

static void BufReserve(WBuf *b, int extra)
{
    int need = b->len + extra + 1;
    if (need > b->cap) {
        int nc = b->cap ? b->cap * 2 : 64;
        while (nc < need) nc *= 2;
        b->p = (wchar_t *)realloc(b->p, (size_t)nc * sizeof(wchar_t));
        if (!b->p) ExitProcess(1);
        b->cap = nc;
    }
}

static void BufAppendN(WBuf *b, const wchar_t *s, int n)
{
    if (n <= 0) return;
    BufReserve(b, n);
    memcpy(b->p + b->len, s, (size_t)n * sizeof(wchar_t));
    b->len += n;
    b->p[b->len] = 0;
}

static void BufAppend(WBuf *b, const wchar_t *s)
{
    if (s) BufAppendN(b, s, (int)wcslen(s));
}

static void BufChar(WBuf *b, wchar_t c)
{
    BufReserve(b, 1);
    b->p[b->len++] = c;
    b->p[b->len] = 0;
}

static wchar_t *BufTake(WBuf *b)
{
    wchar_t *p;
    if (!b->p) return xwcsdup(L"");
    p = b->p;
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
    return p;
}

static BOOL NameEqCI(const wchar_t *s, int len, const wchar_t *name)
{
    int i;
    for (i = 0; i < len && name[i]; i++) {
        wchar_t a = s[i], b = name[i];
        if (a >= L'A' && a <= L'Z') a = (wchar_t)(a - L'A' + L'a');
        if (a != b) return FALSE;
    }
    return (i == len && !name[i]);
}

static int CharWidthW(wchar_t c)
{
    if (c < 32) return 0;
    if (c >= 0x0300 && c <= 0x036F) return 0;
    if ((c >= 0x1100 && c <= 0x115F) ||
        (c >= 0x2E80 && c <= 0xA4CF && c != 0x303F) ||
        (c >= 0xAC00 && c <= 0xD7A3) ||
        (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0xFE30 && c <= 0xFE4F) ||
        (c >= 0xFF00 && c <= 0xFF60) ||
        (c >= 0xFFE0 && c <= 0xFFE6))
        return 2;
    return 1;
}

static int StrWidthW(const wchar_t *s)
{
    int w = 0;
    while (s && *s) {
        wchar_t c = *s++;
        if (c >= 0xD800 && c <= 0xDBFF && *s >= 0xDC00 && *s <= 0xDFFF) {
            s++;
            w += 2;
        } else {
            w += CharWidthW(c);
        }
    }
    return w;
}

static void AppendSpaces(WBuf *b, int n)
{
    while (n-- > 0) BufChar(b, L' ');
}

/* ---------------------------------------------------------------- table model */

static Cell *CellAt(Table *t, int r, int c)
{
    return &t->cells[r * t->cols + c];
}

static Cell *CellAtC(const Table *t, int r, int c)
{
    return &t->cells[r * t->cols + c];
}

static void CellSetText(Cell *c, const wchar_t *s)
{
    if (c->text) {
        free(c->text);
        c->text = NULL;
    }
    if (s && *s) c->text = xwcsdup(s);
}

static void TableInit(Table *t, int rows, int cols)
{
    int i, j;
    memset(t, 0, sizeof(*t));
    t->rows = rows;
    t->cols = cols;
    for (i = 0; i < MAX_COLS; i++) t->colw[i] = DEFAULT_COLW;
    t->cells = (Cell *)xcalloc((size_t)(rows * cols), sizeof(Cell));
    for (i = 0; i < rows; i++) {
        for (j = 0; j < cols; j++) {
            Cell *c = CellAt(t, i, j);
            c->text = NULL;
            c->bg = BG_NONE;
            c->align = 0;
            c->rowspan = 1;
            c->colspan = 1;
        }
    }
}

static void TableFree(Table *t)
{
    int i, n;
    if (!t->cells) return;
    n = t->rows * t->cols;
    for (i = 0; i < n; i++) {
        if (t->cells[i].text) free(t->cells[i].text);
    }
    free(t->cells);
    memset(t, 0, sizeof(*t));
}

static void TableMarkCovered(Table *t)
{
    int r, c, dr, dc;
    for (r = 0; r < t->rows; r++) {
        for (c = 0; c < t->cols; c++) {
            Cell *a = CellAt(t, r, c);
            if (a->rowspan > 1 || a->colspan > 1) {
                if (r + a->rowspan > t->rows) a->rowspan = t->rows - r;
                if (c + a->colspan > t->cols) a->colspan = t->cols - c;
                for (dr = 0; dr < a->rowspan; dr++) {
                    for (dc = 0; dc < a->colspan; dc++) {
                        if (dr == 0 && dc == 0) continue;
                        Cell *x = CellAt(t, r + dr, c + dc);
                        if (x->text) { free(x->text); x->text = NULL; }
                        x->bg = BG_NONE;
                        x->align = 0;
                        x->rowspan = 0;
                        x->colspan = 0;
                    }
                }
            }
        }
    }
}

static BOOL TableHasMerges(const Table *t)
{
    int i, n = t->rows * t->cols;
    for (i = 0; i < n; i++) {
        if (t->cells[i].rowspan > 1 || t->cells[i].colspan > 1) return TRUE;
    }
    return FALSE;
}

static BOOL TableHasColors(const Table *t)
{
    int i, n = t->rows * t->cols;
    for (i = 0; i < n; i++) {
        if (t->cells[i].rowspan > 0 && t->cells[i].bg != BG_NONE) return TRUE;
    }
    return FALSE;
}

static BOOL IsAnchor(const Cell *c)
{
    return c->rowspan > 0 && c->colspan > 0;
}

static BOOL TableCanGrow(int rows, int cols)
{
    if (rows < 1 || cols < 1) return FALSE;
    if (rows > MAX_ROWS || cols > MAX_COLS) return FALSE;
    if (rows * cols > MAX_CELLS) return FALSE;
    return TRUE;
}

/* ---------------------------------------------------------------- text splitting */

static void TrimRange(const wchar_t *s, int *start, int *end)
{
    int a = *start, b = *end;
    while (a < b && IsSpaceW(s[a])) a++;
    while (b > a && IsSpaceW(s[b - 1])) b--;
    *start = a;
    *end = b;
}

static LineSpan *SplitLinesRange(const wchar_t *text, int a, int b, int *outN)
{
    int cap = 32, n = 0, s = a, i;
    LineSpan *arr = (LineSpan *)xmalloc((size_t)cap * sizeof(LineSpan));
    for (i = a; i <= b; i++) {
        if (i == b || text[i] == L'\r') {
            if (n == cap) {
                cap *= 2;
                arr = (LineSpan *)realloc(arr, (size_t)cap * sizeof(LineSpan));
                if (!arr) ExitProcess(1);
            }
            arr[n].start = s;
            arr[n].end = i;
            n++;
            s = i + 1;
        }
    }
    *outN = n;
    return arr;
}

static void PushCellStr(wchar_t ***cells, int *n, int *cap, const wchar_t *s, int len)
{
    int a = 0, b = len;
    while (a < b && (s[a] == L' ' || s[a] == L'\t')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t')) b--;
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 8;
        *cells = (wchar_t **)realloc(*cells, (size_t)(*cap) * sizeof(wchar_t *));
        if (!*cells) ExitProcess(1);
    }
    (*cells)[(*n)++] = xwcsndup(s + a, b - a);
}

static void FreeCellsList(wchar_t **cells, int n)
{
    int i;
    if (!cells) return;
    for (i = 0; i < n; i++) free(cells[i]);
    free(cells);
}

/* Split loose/aligned text: tab or 2+ spaces (or space before tab) is a delimiter; single space is content. */
static void SplitLooseLine(const wchar_t *s, int len, wchar_t ***outCells, int *outN)
{
    wchar_t **cells = NULL;
    int n = 0, cap = 0, i = 0;
    while (i < len && (s[i] == L' ' || s[i] == L'\t')) i++;
    while (i < len) {
        WBuf cell;
        BufInit(&cell);
        while (i < len) {
            if (s[i] == L'\t') break;
            if (s[i] == L' ') {
                int j = i;
                while (j < len && s[j] == L' ') j++;
                if (j - i >= 2 || (j < len && s[j] == L'\t')) break;
                BufChar(&cell, L' ');
                i++;
            } else {
                BufChar(&cell, s[i++]);
            }
        }
        while (cell.len > 0 && (cell.p[cell.len - 1] == L' ' || cell.p[cell.len - 1] == L'\t')) {
            cell.p[--cell.len] = 0;
        }
        PushCellStr(&cells, &n, &cap, cell.p ? cell.p : L"", cell.len);
        BufFree(&cell);
        while (i < len && (s[i] == L'\t' || s[i] == L' ')) i++;
    }
    *outCells = cells;
    *outN = n;
}

/* ---------------------------------------------------------------- GFM tables */

static void SplitGfmLine(const wchar_t *s, int len, wchar_t ***outCells, int *outN)
{
    wchar_t **cells = NULL;
    int n = 0, cap = 0, i = 0, j;
    while (i < len && IsSpaceW(s[i])) i++;
    while (j = len, j > i && IsSpaceW(s[j - 1])) len = j - 1;
    if (i < len && s[i] == L'|') i++;
    if (len > i && s[len - 1] == L'|') len--;
    {
        WBuf cell;
        BufInit(&cell);
        while (i < len) {
            if (s[i] == L'\\' && i + 1 < len && (s[i + 1] == L'|' || s[i + 1] == L'\\')) {
                BufChar(&cell, s[i + 1]);
                i += 2;
            } else if (s[i] == L'|') {
                PushCellStr(&cells, &n, &cap, cell.p ? cell.p : L"", cell.len);
                cell.len = 0;
                if (cell.p) cell.p[0] = 0;
                i++;
            } else {
                BufChar(&cell, s[i++]);
            }
        }
        PushCellStr(&cells, &n, &cap, cell.p ? cell.p : L"", cell.len);
        BufFree(&cell);
    }
    *outCells = cells;
    *outN = n;
}

static BOOL CheckGfmDelimCell(const wchar_t *s, int *align)
{
    int len = (int)wcslen(s), i, dashes = 0;
    BOOL left = FALSE, right = FALSE;
    if (len == 0) return FALSE;
    if (s[0] == L':') { left = TRUE; i = 1; } else i = 0;
    if (i < len && s[len - 1] == L':') { right = TRUE; len--; }
    for (; i < len; i++) {
        if (s[i] == L'-') dashes++;
        else return FALSE;
    }
    if (dashes == 0) return FALSE;
    *align = (left && right) ? 1 : (right ? 2 : 0);
    return TRUE;
}

static BOOL ParseGfmDelimiter(const wchar_t *s, int len, int *aligns, int maxAligns, int *outN)
{
    wchar_t **cells = NULL;
    int n = 0, i;
    BOOL ok = TRUE;
    SplitGfmLine(s, len, &cells, &n);
    if (n < 1 || n > maxAligns) ok = FALSE;
    for (i = 0; ok && i < n; i++) {
        if (!CheckGfmDelimCell(cells[i], &aligns[i])) ok = FALSE;
    }
    if (ok) *outN = n;
    FreeCellsList(cells, n);
    return ok;
}

static BOOL ParseGfmLines(const wchar_t *text, const LineSpan *lines, int nLines, Table *out)
{
    int delimAlign[MAX_COLS], nDelim = 0, r, c, maxCols, rows;
    int *counts;
    wchar_t ***parsed;
    BOOL ok = FALSE;

    memset(out, 0, sizeof(*out));
    if (nLines < 2) return FALSE;
    if (!ParseGfmDelimiter(text + lines[1].start, lines[1].end - lines[1].start, delimAlign, MAX_COLS, &nDelim))
        return FALSE;

    rows = nLines - 1;
    counts = (int *)xcalloc((size_t)rows, sizeof(int));
    parsed = (wchar_t ***)xcalloc((size_t)rows, sizeof(wchar_t **));
    maxCols = nDelim;
    for (r = 0; r < rows; r++) {
        int li = (r == 0) ? 0 : (r + 1);
        SplitGfmLine(text + lines[li].start, lines[li].end - lines[li].start, &parsed[r], &counts[r]);
        if (counts[r] > maxCols) maxCols = counts[r];
        if (counts[r] > MAX_COLS) maxCols = MAX_COLS + 1;
    }
    if (rows > MAX_ROWS || maxCols > MAX_COLS || !TableCanGrow(rows, maxCols) || maxCols < 1) {
        for (r = 0; r < rows; r++) FreeCellsList(parsed[r], counts[r]);
        free(parsed);
        free(counts);
        return FALSE;
    }

    TableInit(out, rows, maxCols);
    for (r = 0; r < rows; r++) {
        for (c = 0; c < counts[r] && c < maxCols; c++) {
            Cell *cell = CellAt(out, r, c);
            CellSetText(cell, parsed[r][c]);
            cell->align = (c < nDelim) ? delimAlign[c] : 0;
        }
        /* cells beyond parsed count still get column alignment */
        for (c = counts[r]; c < maxCols; c++) {
            CellAt(out, r, c)->align = (c < nDelim) ? delimAlign[c] : 0;
        }
        FreeCellsList(parsed[r], counts[r]);
    }
    free(parsed);
    free(counts);
    ok = TRUE;
    return ok;
}

static BOOL ParseGfmRange(const wchar_t *text, int a, int b, Table *out)
{
    LineSpan *lines;
    int n = 0;
    BOOL ok;
    lines = SplitLinesRange(text, a, b, &n);
    ok = ParseGfmLines(text, lines, n, out);
    free(lines);
    return ok;
}

/* ---------------------------------------------------------------- HTML helpers */

static int FindCI(const wchar_t *s, int len, int from, const wchar_t *needle)
{
    int nl = (int)wcslen(needle), i, j;
    if (from < 0) from = 0;
    for (i = from; i + nl <= len; i++) {
        for (j = 0; j < nl; j++) {
            wchar_t a = s[i + j], b = needle[j];
            if (a >= L'A' && a <= L'Z') a = (wchar_t)(a - L'A' + L'a');
            if (a != b) break;
        }
        if (j == nl) return i;
    }
    return -1;
}

static BOOL ParseHexColor(const wchar_t *s, int len, COLORREF *out)
{
    int i, v[6];
    if (len > 0 && s[0] == L'#') { s++; len--; }
    if (len == 3) {
        for (i = 0; i < 3; i++) {
            wchar_t ch = s[i];
            int d;
            if (ch >= L'0' && ch <= L'9') d = ch - L'0';
            else if (ch >= L'a' && ch <= L'f') d = ch - L'a' + 10;
            else if (ch >= L'A' && ch <= L'F') d = ch - L'A' + 10;
            else return FALSE;
            v[i] = d * 17;
        }
        *out = RGB(v[0], v[1], v[2]);
        return TRUE;
    }
    if (len != 6) return FALSE;
    for (i = 0; i < 6; i++) {
        wchar_t ch = s[i];
        if (ch >= L'0' && ch <= L'9') v[i] = ch - L'0';
        else if (ch >= L'a' && ch <= L'f') v[i] = ch - L'a' + 10;
        else if (ch >= L'A' && ch <= L'F') v[i] = ch - L'A' + 10;
        else return FALSE;
    }
    *out = RGB(v[0] * 16 + v[1], v[2] * 16 + v[3], v[4] * 16 + v[5]);
    return TRUE;
}

static int ParseIntSimple(const wchar_t *s, int len)
{
    int i, v = 0, sign = 1;
    if (len > 0 && s[0] == L'-') { sign = -1; s++; len--; }
    for (i = 0; i < len && s[i] >= L'0' && s[i] <= L'9'; i++) v = v * 10 + (s[i] - L'0');
    return v * sign;
}

static void ParseStyleValue(const wchar_t *v, int len, TagInfo *ti)
{
    int p = FindCI(v, len, 0, L"text-align");
    if (p >= 0) {
        int i = p + 10;
        while (i < len && IsSpaceW(v[i])) i++;
        if (i < len && v[i] == L':') {
            i++;
            while (i < len && IsSpaceW(v[i])) i++;
            if (i + 6 <= len && NameEqCI(v + i, 6, L"center")) ti->align = 1;
            else if (i + 5 <= len && NameEqCI(v + i, 5, L"right")) ti->align = 2;
            else if (i + 4 <= len && NameEqCI(v + i, 4, L"left")) ti->align = 0;
        }
    }
    p = FindCI(v, len, 0, L"background");
    if (p >= 0) {
        int i = p + 10;
        if (i + 6 <= len && NameEqCI(v + i, 6, L"-color")) i += 6;
        while (i < len && IsSpaceW(v[i])) i++;
        if (i < len && v[i] == L':') {
            i++;
            while (i < len && IsSpaceW(v[i])) i++;
            {
                int j = i;
                while (j < len && v[j] != L';' && !IsSpaceW(v[j])) j++;
                if (ParseHexColor(v + i, j - i, &ti->bg)) ti->hasBg = TRUE;
            }
        }
    }
    p = FindCI(v, len, 0, L"width");
    if (p >= 0) {
        int i = p + 5;
        while (i < len && IsSpaceW(v[i])) i++;
        if (i < len && v[i] == L':') {
            int j;
            i++;
            while (i < len && IsSpaceW(v[i])) i++;
            j = i;
            while (j < len && v[j] >= L'0' && v[j] <= L'9') j++;
            if (j > i) ti->widthPx = ParseIntSimple(v + i, j - i);
        }
    }
}

static void ParseTag(const wchar_t *s, int len, TagInfo *ti)
{
    int i = 0, nl = 0;
    memset(ti, 0, sizeof(*ti));
    ti->colspan = 1;
    ti->rowspan = 1;
    ti->bg = BG_NONE;
    while (i < len && IsSpaceW(s[i])) i++;
    if (i < len && s[i] == L'/') { ti->closing = TRUE; i++; }
    while (i < len && !IsSpaceW(s[i]) && s[i] != L'/' && s[i] != L'\\') {
        if (nl < 15) {
            wchar_t c = s[i];
            if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
            ti->name[nl++] = c;
        }
        i++;
    }
    ti->name[nl] = 0;
    if (ti->closing) return;

    while (i < len) {
        int ns, ne, vs = 0, ve = 0;
        while (i < len && (IsSpaceW(s[i]) || s[i] == L'/')) i++;
        ns = i;
        while (i < len && !IsSpaceW(s[i]) && s[i] != L'=' && s[i] != L'/' && s[i] != L'>') i++;
        ne = i;
        if (ne == ns) { i++; continue; }
        while (i < len && IsSpaceW(s[i])) i++;
        if (i < len && s[i] == L'=') {
            i++;
            while (i < len && IsSpaceW(s[i])) i++;
            if (i < len && (s[i] == L'"' || s[i] == L'\'')) {
                wchar_t q = s[i++];
                vs = i;
                while (i < len && s[i] != q) i++;
                ve = i;
                if (i < len) i++;
            } else {
                vs = i;
                while (i < len && !IsSpaceW(s[i]) && s[i] != L'>') i++;
                ve = i;
            }
        }
        if (NameEqCI(s + ns, ne - ns, L"colspan")) {
            int v = ParseIntSimple(s + vs, ve - vs);
            if (v >= 1) ti->colspan = v;
        } else if (NameEqCI(s + ns, ne - ns, L"rowspan")) {
            int v = ParseIntSimple(s + vs, ve - vs);
            if (v >= 1) ti->rowspan = v;
        } else if (NameEqCI(s + ns, ne - ns, L"align")) {
            if (NameEqCI(s + vs, ve - vs, L"center")) ti->align = 1;
            else if (NameEqCI(s + vs, ve - vs, L"right")) ti->align = 2;
            else if (NameEqCI(s + vs, ve - vs, L"left")) ti->align = 0;
        } else if (NameEqCI(s + ns, ne - ns, L"bgcolor")) {
            if (ParseHexColor(s + vs, ve - vs, &ti->bg)) ti->hasBg = TRUE;
        } else if (NameEqCI(s + ns, ne - ns, L"width")) {
            int v = ParseIntSimple(s + vs, ve - vs);
            if (v > 0) ti->widthPx = v;
        } else if (NameEqCI(s + ns, ne - ns, L"style")) {
            ParseStyleValue(s + vs, ve - vs, ti);
        }
    }
}

static void DecodeEntity(const wchar_t *s, int len, int *pos, WBuf *out)
{
    int i = *pos;
    int semi = -1, j;
    for (j = i + 1; j < len && j < i + 10; j++) {
        if (s[j] == L';') { semi = j; break; }
    }
    if (semi > 0) {
        const wchar_t *e = s + i + 1;
        int el = semi - (i + 1);
        if (NameEqCI(e, el, L"amp")) BufChar(out, L'&');
        else if (NameEqCI(e, el, L"lt")) BufChar(out, L'<');
        else if (NameEqCI(e, el, L"gt")) BufChar(out, L'>');
        else if (NameEqCI(e, el, L"quot")) BufChar(out, L'"');
        else if (NameEqCI(e, el, L"apos") || (el == 3 && e[0] == L'#' && e[1] == L'3' && e[2] == L'9')) BufChar(out, L'\'');
        else if (NameEqCI(e, el, L"nbsp")) BufChar(out, L' ');
        else { BufAppendN(out, s + i, semi - i + 1); }
        *pos = semi + 1;
        return;
    }
    BufChar(out, s[i]);
    *pos = i + 1;
}

static void ExtractCellContent(const wchar_t *s, int len, int *pos, WBuf *out)
{
    int i = *pos;
    BufInit(out);
    while (i < len) {
        if (s[i] == L'<') {
            int gt = i + 1;
            TagInfo ti;
            while (gt < len && s[gt] != L'>') gt++;
            if (gt >= len) break;
            ParseTag(s + i + 1, gt - i - 1, &ti);
            i = gt + 1;
            if (ti.closing && (wcscmp(ti.name, L"td") == 0 || wcscmp(ti.name, L"th") == 0)) break;
            if (!ti.closing && wcscmp(ti.name, L"br") == 0) BufChar(out, L' ');
        } else if (s[i] == L'&') {
            DecodeEntity(s, len, &i, out);
        } else {
            BufChar(out, s[i++]);
        }
    }
    while (out->len > 0 && (out->p[out->len - 1] == L' ' || out->p[out->len - 1] == L'\t' || out->p[out->len - 1] == L'\r' || out->p[out->len - 1] == L'\n')) {
        out->p[--out->len] = 0;
    }
    {
        int st = 0;
        while (st < out->len && (out->p[st] == L' ' || out->p[st] == L'\t' || out->p[st] == L'\r' || out->p[st] == L'\n')) st++;
        if (st > 0) {
            memmove(out->p, out->p + st, (size_t)(out->len - st + 1) * sizeof(wchar_t));
            out->len -= st;
        }
    }
    *pos = i;
}

static BOOL ParseHtmlTable(const wchar_t *s, int len, Table *out)
{
    CellDef *defs = NULL;
    int ndefs = 0, capDefs = 0, pos = 0, row = -1, nTr = 0, i, j;
    static unsigned char occ[MAX_ROWS][MAX_COLS];
    int maxR = 0, maxC = 0;
    int colPx[MAX_COLS], nColPx = 0;
    BOOL ok = FALSE;

    memset(out, 0, sizeof(*out));
    /* skip opening <table ...> */
    if (FindCI(s, len, 0, L"<table") < 0) return FALSE;
    {
        int gt = 0;
        while (gt < len && s[gt] != L'>') gt++;
        if (gt >= len) return FALSE;
        pos = gt + 1;
    }
    while (pos < len) {
        int lt = pos;
        int gt;
        TagInfo ti;
        while (lt < len && s[lt] != L'<') lt++;
        if (lt >= len) break;
        gt = lt + 1;
        while (gt < len && s[gt] != L'>') gt++;
        if (gt >= len) break;
        ParseTag(s + lt + 1, gt - lt - 1, &ti);
        if (ti.closing && wcscmp(ti.name, L"table") == 0) break;
        if (!ti.closing && wcscmp(ti.name, L"col") == 0) {
            if (nColPx < MAX_COLS) colPx[nColPx++] = ti.widthPx;
            pos = gt + 1;
            continue;
        }
        if (!ti.closing && wcscmp(ti.name, L"tr") == 0) {
            row++;
            nTr++;
            pos = gt + 1;
            continue;
        }
        if (!ti.closing && (wcscmp(ti.name, L"td") == 0 || wcscmp(ti.name, L"th") == 0)) {
            CellDef d;
            WBuf content;
            if (row < 0) { row = 0; nTr = 1; }
            memset(&d, 0, sizeof(d));
            d.row = row;
            d.colspan = ti.colspan;
            d.rowspan = ti.rowspan;
            if (d.colspan < 1) d.colspan = 1;
            if (d.rowspan < 1) d.rowspan = 1;
            d.align = ti.align;
            d.bg = ti.hasBg ? ti.bg : BG_NONE;
            pos = gt + 1;
            ExtractCellContent(s, len, &pos, &content);
            d.text = BufTake(&content);
            if (ndefs == capDefs) {
                capDefs = capDefs ? capDefs * 2 : 32;
                defs = (CellDef *)realloc(defs, (size_t)capDefs * sizeof(CellDef));
                if (!defs) ExitProcess(1);
            }
            defs[ndefs++] = d;
            continue;
        }
        pos = gt + 1;
    }
    if (ndefs == 0) goto done;

    memset(occ, 0, sizeof(occ));
    for (i = 0; i < ndefs; i++) {
        CellDef *d = &defs[i];
        int col = 0;
        if (d->row < 0) d->row = 0;
        if (d->row >= MAX_ROWS) goto done;
        while (col < MAX_COLS && occ[d->row][col]) col++;
        if (col + d->colspan > MAX_COLS || d->row + d->rowspan > MAX_ROWS) goto done;
        for (j = 0; j < d->rowspan; j++) {
            int k;
            for (k = 0; k < d->colspan; k++) occ[d->row + j][col + k] = 1;
        }
        d->col = col;
        if (d->row + d->rowspan > maxR) maxR = d->row + d->rowspan;
        if (col + d->colspan > maxC) maxC = col + d->colspan;
    }
    if (nTr > maxR) maxR = nTr;
    if (maxR < 1) maxR = 1;
    if (maxC < 1) maxC = 1;
    if (!TableCanGrow(maxR, maxC)) goto done;

    TableInit(out, maxR, maxC);
    for (i = 0; i < nColPx && i < maxC; i++) {
        if (colPx[i] >= 48) {
            int cw = (colPx[i] - 16 + 4) / 8;
            if (cw < MIN_COLW) cw = MIN_COLW;
            if (cw > MAX_COLW) cw = MAX_COLW;
            out->colw[i] = cw;
        }
    }
    for (i = 0; i < ndefs; i++) {
        CellDef *d = &defs[i];
        Cell *cell = CellAt(out, d->row, d->col);
        cell->text = d->text;
        d->text = NULL;
        cell->bg = d->bg;
        cell->align = d->align;
        cell->rowspan = d->rowspan;
        cell->colspan = d->colspan;
    }
    TableMarkCovered(out);
    ok = TRUE;

done:
    for (i = 0; i < ndefs; i++) if (defs[i].text) free(defs[i].text);
    if (defs) free(defs);
    if (!ok) TableFree(out);
    return ok;
}

/* ---------------------------------------------------------------- serializers */

static void AppendHtmlEscaped(WBuf *b, const wchar_t *s)
{
    while (s && *s) {
        wchar_t c = *s++;
        if (c == L'&') BufAppend(b, L"&amp;");
        else if (c == L'<') BufAppend(b, L"&lt;");
        else if (c == L'>') BufAppend(b, L"&gt;");
        else if (c == L'\r' || c == L'\n') BufAppend(b, L"<br>");
        else BufChar(b, c);
    }
}

static void SerializeHtml(const Table *t, WBuf *b)
{
    int r, c;
    BufInit(b);
    BufAppend(b, L"<table>\r\n  <colgroup>\r\n");
    for (c = 0; c < t->cols; c++) {
        wchar_t tmp[64];
        int px = t->colw[c] * 8 + 16;
        wsprintfW(tmp, L"    <col style=\"width: %dpx\">\r\n", px);
        BufAppend(b, tmp);
    }
    BufAppend(b, L"  </colgroup>\r\n");
    for (r = 0; r < t->rows; r++) {
        BufAppend(b, L"  <tr>\r\n");
        for (c = 0; c < t->cols; c++) {
            const Cell *cell = CellAtC(t, r, c);
            if (!IsAnchor(cell)) continue;
            BufAppend(b, L"    <td");
            if (cell->colspan > 1) {
                wchar_t tmp[32];
                wsprintfW(tmp, L" colspan=\"%d\"", cell->colspan);
                BufAppend(b, tmp);
            }
            if (cell->rowspan > 1) {
                wchar_t tmp[32];
                wsprintfW(tmp, L" rowspan=\"%d\"", cell->rowspan);
                BufAppend(b, tmp);
            }
            if (cell->align != 0 || cell->bg != BG_NONE) {
                WBuf st;
                BufInit(&st);
                if (cell->align != 0) {
                    BufAppend(&st, cell->align == 1 ? L"text-align:center" : L"text-align:right");
                }
                if (cell->bg != BG_NONE) {
                    wchar_t tmp[32];
                    if (st.len) BufAppend(&st, L"; ");
                    wsprintfW(tmp, L"background:#%02X%02X%02X", GetRValue(cell->bg), GetGValue(cell->bg), GetBValue(cell->bg));
                    BufAppend(&st, tmp);
                }
                BufAppend(b, L" style=\"");
                BufAppendN(b, st.p ? st.p : L"", st.len);
                BufAppend(b, L"\"");
                BufFree(&st);
            }
            BufAppend(b, L">");
            AppendHtmlEscaped(b, cell->text);
            BufAppend(b, L"</td>\r\n");
        }
        BufAppend(b, L"  </tr>\r\n");
    }
    BufAppend(b, L"</table>");
}

static void AppendGfmCell(WBuf *b, const wchar_t *s)
{
    while (s && *s) {
        wchar_t c = *s++;
        if (c == L'|') BufAppend(b, L"\\|");
        else if (c == L'\\') BufAppend(b, L"\\\\");
        else if (c == L'\r' || c == L'\n') BufAppend(b, L"<br>");
        else BufChar(b, c);
    }
}

static void SerializeGfm(const Table *t, WBuf *b)
{
    int c, r, *w;
    int *colAlign;
    w = (int *)xcalloc((size_t)t->cols, sizeof(int));
    colAlign = (int *)xcalloc((size_t)t->cols, sizeof(int));
    BufInit(b);

    for (c = 0; c < t->cols; c++) {
        w[c] = t->colw[c];
        if (w[c] < 3) w[c] = 3;
    }
    for (r = 0; r < t->rows; r++) {
        for (c = 0; c < t->cols; c++) {
            const Cell *cell = CellAtC(t, r, c);
            int cw;
            if (!IsAnchor(cell)) continue;
            cw = StrWidthW(cell->text ? cell->text : L"");
            if (cw > w[c]) w[c] = cw;
        }
    }
    for (c = 0; c < t->cols; c++) {
        Cell *h = CellAt((Table *)t, 0, c);
        colAlign[c] = h->align;
        if (colAlign[c] == 1 && w[c] < 3) w[c] = 3;
    }
    for (r = 0; r < t->rows; r++) {
        BufAppend(b, L"|");
        for (c = 0; c < t->cols; c++) {
            const Cell *cell = CellAtC(t, r, c);
            const wchar_t *txt = (IsAnchor(cell) && cell->text) ? cell->text : L"";
            WBuf esc;
            BufInit(&esc);
            AppendGfmCell(&esc, txt);
            BufChar(b, L' ');
            if (esc.p) BufAppendN(b, esc.p, esc.len);
            AppendSpaces(b, w[c] - StrWidthW(txt));
            BufAppend(b, L" |");
            BufFree(&esc);
        }
        BufAppend(b, L"\r");
        if (r == 0) {
            BufAppend(b, L"|");
            for (c = 0; c < t->cols; c++) {
                int width = w[c];
                int i;
                BufChar(b, L' ');
                if (colAlign[c] == 1) {
                    if (width < 3) width = 3;
                    BufChar(b, L':');
                    for (i = 0; i < width - 2; i++) BufChar(b, L'-');
                    BufChar(b, L':');
                } else if (colAlign[c] == 2) {
                    for (i = 0; i < width - 1; i++) BufChar(b, L'-');
                    BufChar(b, L':');
                } else {
                    BufChar(b, L':');
                    for (i = 0; i < width - 1; i++) BufChar(b, L'-');
                }
                BufAppend(b, L" |");
            }
            BufAppend(b, L"\r");
        }
    }
    /* strip final \r */
    if (b->len > 0 && b->p[b->len - 1] == L'\r') b->p[--b->len] = 0;
    free(w);
    free(colAlign);
}

/* ---------------------------------------------------------------- loose text -> table / align */

static BOOL ParseLooseRange(const wchar_t *text, int a, int b, Table *out)
{
    LineSpan *lines;
    int n = 0, i, maxCols = 1, rows, r;
    wchar_t ***cells;
    int *counts;
    BOOL ok = FALSE;
    lines = SplitLinesRange(text, a, b, &n);
    rows = n;
    if (rows > MAX_ROWS) { free(lines); return FALSE; }
    counts = (int *)xcalloc((size_t)rows, sizeof(int));
    cells = (wchar_t ***)xcalloc((size_t)rows, sizeof(wchar_t **));
    for (r = 0; r < rows; r++) {
        int ts = lines[r].start, te = lines[r].end;
        TrimRange(text, &ts, &te);
        if (ts == te) { counts[r] = 0; cells[r] = NULL; continue; }
        SplitLooseLine(text + ts, te - ts, &cells[r], &counts[r]);
        if (counts[r] > maxCols) maxCols = counts[r];
    }
    free(lines);
    if (maxCols > MAX_COLS || !TableCanGrow(rows, maxCols)) goto done;
    TableInit(out, rows, maxCols);
    for (r = 0; r < rows; r++) {
        for (i = 0; i < counts[r]; i++) {
            CellSetText(CellAt(out, r, i), cells[r][i]);
        }
    }
    ok = TRUE;
done:
    for (r = 0; r < rows; r++) FreeCellsList(cells[r], counts[r]);
    free(cells);
    free(counts);
    if (!ok) TableFree(out);
    return ok;
}

static void BuildAlignedText(const wchar_t *text, int a, int b, WBuf *out)
{
    LineSpan *lines;
    int n = 0, r, c, maxCols = 0;
    wchar_t ***cells;
    int *counts, *widths;
    BufInit(out);
    lines = SplitLinesRange(text, a, b, &n);
    counts = (int *)xcalloc((size_t)n, sizeof(int));
    cells = (wchar_t ***)xcalloc((size_t)n, sizeof(wchar_t **));
    for (r = 0; r < n; r++) {
        int ts = lines[r].start, te = lines[r].end;
        TrimRange(text, &ts, &te);
        if (ts == te) { counts[r] = 0; cells[r] = NULL; continue; }
        SplitLooseLine(text + ts, te - ts, &cells[r], &counts[r]);
        if (counts[r] > maxCols) maxCols = counts[r];
    }
    widths = (int *)xcalloc((size_t)(maxCols ? maxCols : 1), sizeof(int));
    for (r = 0; r < n; r++) {
        for (c = 0; c < counts[r]; c++) {
            int cw = StrWidthW(cells[r][c]);
            if (cw > widths[c]) widths[c] = cw;
        }
    }
    for (r = 0; r < n; r++) {
        if (r > 0) BufChar(out, L'\r');
        if (counts[r] == 0) continue;
        for (c = 0; c < counts[r]; c++) {
            int cw = StrWidthW(cells[r][c]);
            BufAppend(out, cells[r][c]);
            if (c + 1 < counts[r]) {
                int pad = widths[c] - cw + 2;
                AppendSpaces(out, pad < 1 ? 1 : pad);
            }
        }
    }
    for (r = 0; r < n; r++) FreeCellsList(cells[r], counts[r]);
    free(cells);
    free(counts);
    free(widths);
    free(lines);
}

/* ---------------------------------------------------------------- document helpers */

static BOOL ReadDocument(HWND hEdit, wchar_t **out)
{
    GETTEXTRANGE gtr;
    gtr.cpMin = 0;
    gtr.cpMax = -1;
    gtr.pText = NULL;
    if (SendMessageW(hMainWnd, AKD_GETTEXTRANGEW, (WPARAM)hEdit, (LPARAM)&gtr) && gtr.pText) {
        *out = xwcsdup((const wchar_t *)gtr.pText);
        SendMessageW(hMainWnd, AKD_FREETEXT, 0, (LPARAM)gtr.pText);
        return TRUE;
    }
    *out = xwcsdup(L"");
    return TRUE;
}

static void FreeDocumentText(wchar_t *text)
{
    if (text) free(text);
}

static void ReplaceRange(HWND hEdit, int start, int end, const wchar_t *text)
{
    SendMessageW(hEdit, EM_SETSEL, (WPARAM)start, (LPARAM)end);
    SendMessageW(hMainWnd, AKD_REPLACESELW, (WPARAM)hEdit, (LPARAM)text);
    SendMessageW(hEdit, EM_SCROLLCARET, 0, 0);
}

static BOOL FindHtmlTableAt(const wchar_t *text, int len, int pos, int *outS, int *outE)
{
    int i = 0, idx;
    while ((idx = FindCI(text, len, i, L"<table")) >= 0) {
        int after = idx + 6;
        int close;
        if (after < len) {
            wchar_t ch = text[after];
            if ((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9')) {
                i = after;
                continue;
            }
        }
        close = FindCI(text, len, after, L"</table>");
        if (close < 0) break;
        if (pos >= idx && pos <= close + 8) {
            *outS = idx;
            *outE = close + 8;
            return TRUE;
        }
        i = close + 8;
    }
    return FALSE;
}

/* ---------------------------------------------------------------- grid UI */

static HBRUSH GetBrush(COLORREF cr)
{
    int i;
    for (i = 0; i < G.nBrush; i++) {
        if (G.brushes[i].cr == cr) return G.brushes[i].br;
    }
    if (G.nBrush < 64) {
        G.brushes[G.nBrush].cr = cr;
        G.brushes[G.nBrush].br = CreateSolidBrush(cr);
        return G.brushes[G.nBrush++].br;
    }
    return (HBRUSH)GetStockObject(WHITE_BRUSH);
}

static BOOL IsSelectedAnchor(int r, int c)
{
    return r >= G.selR1 && r <= G.selR2 && c >= G.selC1 && c <= G.selC2;
}

static void InvalidateGridCells(void)
{
    int i;
    if (!G.ctrls) return;
    for (i = 0; i < G.ctrlN; i++) {
        CellCtrl *ctrl = G.ctrls[i];
        if (ctrl && ctrl->hwnd) InvalidateRect(ctrl->hwnd, NULL, TRUE);
    }
}

static void UpdateStatusBar(void)
{
    wchar_t buf[256];
    if (!G.hDlg) return;
    if (G.curCol >= 0 && G.curCol < G.tbl.cols) {
        wchar_t tmp[32];
        wsprintfW(tmp, L"%d", G.tbl.colw[G.curCol]);
        if (G.hWidthVal) SetWindowTextW(G.hWidthVal, tmp);
    }
    wsprintfW(buf, L"Ячейка: %d×%d   |   Выделено: строки %d–%d, столбцы %d–%d   |   Shift+клик — диапазон",
              G.curRow + 1, G.curCol + 1, G.selR1 + 1, G.selR2 + 1, G.selC1 + 1, G.selC2 + 1);
    if (G.hStatus) SetWindowTextW(G.hStatus, buf);
}

static void SyncEditTexts(void)
{
    int i, n;
    if (!G.ctrls) return;
    n = G.ctrlN;
    for (i = 0; i < n; i++) {
        CellCtrl *ctrl = G.ctrls[i];
        if (!ctrl || !ctrl->hwnd) continue;
        if (IsWindow(ctrl->hwnd)) {
            int len = GetWindowTextLengthW(ctrl->hwnd);
            wchar_t *buf = (wchar_t *)xmalloc((size_t)(len + 1) * sizeof(wchar_t));
            GetWindowTextW(ctrl->hwnd, buf, len + 1);
            CellSetText(CellAt(&G.tbl, ctrl->row, ctrl->col), buf);
            free(buf);
        }
    }
}

static void FreeCellCtrls(void)
{
    int i, n;
    if (!G.ctrls) return;
    n = G.ctrlN;
    for (i = 0; i < n; i++) {
        if (G.ctrls[i]) {
            if (G.ctrls[i]->hwnd && IsWindow(G.ctrls[i]->hwnd)) DestroyWindow(G.ctrls[i]->hwnd);
            free(G.ctrls[i]);
        }
    }
    free(G.ctrls);
    G.ctrls = NULL;
    G.ctrlN = 0;
}

static void FreeCellCtrlStructsOnly(void)
{
    int i, n;
    if (!G.ctrls) return;
    n = G.ctrlN;
    for (i = 0; i < n; i++) {
        if (G.ctrls[i]) free(G.ctrls[i]);
    }
    free(G.ctrls);
    G.ctrls = NULL;
    G.ctrlN = 0;
}

static void LayoutGrid(void)
{
    int colX[MAX_COLS + 1];
    int c, totalW, totalH, clientW, clientH, maxX, maxY, i, n;
    SCROLLINFO si;
    RECT rc;
    if (!G.hGrid || !IsWindow(G.hGrid)) return;

    colX[0] = 0;
    for (c = 0; c < G.tbl.cols; c++) {
        int px = G.tbl.colw[c] * 8 + 16;
        if (px < 48) px = 48;
        colX[c + 1] = colX[c] + px;
    }
    totalW = colX[G.tbl.cols];
    totalH = G.tbl.rows * ROW_H;
    GetClientRect(G.hGrid, &rc);
    clientW = rc.right - rc.left;
    clientH = rc.bottom - rc.top;
    maxX = totalW > clientW ? totalW - clientW : 0;
    maxY = totalH > clientH ? totalH - clientH : 0;
    if (G.scrollX > maxX) G.scrollX = maxX;
    if (G.scrollX < 0) G.scrollX = 0;
    if (G.scrollY > maxY) G.scrollY = maxY;
    if (G.scrollY < 0) G.scrollY = 0;

    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = totalW > 0 ? totalW - 1 : 0;
    si.nPage = (UINT)(clientW > 0 ? clientW : 1);
    si.nPos = G.scrollX;
    SetScrollInfo(G.hGrid, SB_HORZ, &si, TRUE);
    si.nMax = totalH > 0 ? totalH - 1 : 0;
    si.nPage = (UINT)(clientH > 0 ? clientH : 1);
    si.nPos = G.scrollY;
    SetScrollInfo(G.hGrid, SB_VERT, &si, TRUE);
    ShowScrollBar(G.hGrid, SB_HORZ, totalW > clientW);
    ShowScrollBar(G.hGrid, SB_VERT, totalH > clientH);

    if (!G.ctrls) return;
    n = G.ctrlN;
    for (i = 0; i < n; i++) {
        CellCtrl *ctrl = G.ctrls[i];
        Cell *cell;
        int x, y, w, h;
        if (!ctrl || !ctrl->hwnd) continue;
        cell = CellAt(&G.tbl, ctrl->row, ctrl->col);
        x = colX[ctrl->col] + G.scrollX + 1;
        y = ctrl->row * ROW_H + G.scrollY + 1;
        w = colX[ctrl->col + cell->colspan] - colX[ctrl->col] - 2;
        h = cell->rowspan * ROW_H - 2;
        if (w < 8) w = 8;
        if (h < 8) h = 8;
        MoveWindow(ctrl->hwnd, x, y, w, h, TRUE);
    }
}

static void HandleScroll(int bar, int code)
{
    SCROLLINFO si;
    int pos = (bar == SB_HORZ) ? G.scrollX : G.scrollY;
    int step = (bar == SB_HORZ) ? 32 : ROW_H * 2;
    si.cbSize = sizeof(si);
    si.fMask = SIF_ALL;
    GetScrollInfo(G.hGrid, bar, &si);
    switch (code) {
    case SB_LINELEFT: pos -= step; break;
    case SB_LINERIGHT: pos += step; break;
    case SB_PAGELEFT: pos -= (int)si.nPage; break;
    case SB_PAGERIGHT: pos += (int)si.nPage; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: pos = si.nTrackPos; break;
    case SB_TOP: pos = 0; break;
    case SB_BOTTOM: pos = si.nMax; break;
    }
    if (bar == SB_HORZ) G.scrollX = pos;
    else G.scrollY = pos;
    LayoutGrid();
}

static LRESULT CALLBACK GridWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_HSCROLL:
        HandleScroll(SB_HORZ, LOWORD(wParam));
        return 0;
    case WM_VSCROLL:
        HandleScroll(SB_VERT, LOWORD(wParam));
        return 0;
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        G.scrollY -= delta * ROW_H * 3;
        LayoutGrid();
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        HDC hdc = (HDC)wParam;
        HWND hEdit = (HWND)lParam;
        CellCtrl *ctrl = (CellCtrl *)GetWindowLongPtrW(hEdit, GWLP_USERDATA);
        COLORREF bg;
        if (!ctrl) break;
        if (IsSelectedAnchor(ctrl->row, ctrl->col)) bg = SEL_BG;
        else {
            Cell *cell = CellAt(&G.tbl, ctrl->row, ctrl->col);
            bg = (cell->bg != BG_NONE) ? cell->bg : GetSysColor(COLOR_WINDOW);
        }
        SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor(hdc, bg);
        SetBkMode(hdc, OPAQUE);
        return (LRESULT)GetBrush(bg);
    }
    case WM_ERASEBKGND: {
        HDC hdc = (HDC)wParam;
        RECT rc;
        GetClientRect(hWnd, &rc);
        FillRect(hdc, &rc, GetSysColorBrush(COLOR_BTNFACE));
        return 1;
    }
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}


static void SetActiveCell(int r, int c, BOOL extend)
{
    if (r < 0) r = 0;
    if (c < 0) c = 0;
    if (r >= G.tbl.rows) r = G.tbl.rows - 1;
    if (c >= G.tbl.cols) c = G.tbl.cols - 1;
    G.curRow = r;
    G.curCol = c;
    if (extend) {
        G.selR2 = r;
        G.selC2 = c;
    } else {
        G.anchorR = r;
        G.anchorC = c;
        G.selR1 = G.selR2 = r;
        G.selC1 = G.selC2 = c;
    }
    if (G.selR1 > G.selR2) { int t = G.selR1; G.selR1 = G.selR2; G.selR2 = t; }
    if (G.selC1 > G.selC2) { int t = G.selC1; G.selC1 = G.selC2; G.selC2 = t; }
    InvalidateGridCells();
    UpdateStatusBar();
}

static LRESULT CALLBACK CellEditProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    CellCtrl *ctrl = (CellCtrl *)GetWindowLongPtrW(hWnd, GWLP_USERDATA);
    if (!ctrl) return DefWindowProcW(hWnd, msg, wParam, lParam);
    switch (msg) {
    case WM_LBUTTONDOWN: {
        BOOL shift = (wParam & MK_SHIFT) != 0;
        SetActiveCell(ctrl->row, ctrl->col, shift);
        G.suppressFocus = TRUE;
        {
            LRESULT r = CallWindowProcW(ctrl->orig, hWnd, msg, wParam, lParam);
            G.suppressFocus = FALSE;
            return r;
        }
    }
    case WM_SETFOCUS:
        if (!G.suppressFocus) SetActiveCell(ctrl->row, ctrl->col, FALSE);
        break;
    case WM_MOUSEWHEEL:
        if (G.hGrid) {
            SendMessageW(G.hGrid, WM_MOUSEWHEEL, wParam, lParam);
            return 0;
        }
        break;
    }
    return CallWindowProcW(ctrl->orig, hWnd, msg, wParam, lParam);
}

static void RebuildGrid(BOOL syncFirst)
{
    int r, c, n;
    if (syncFirst) SyncEditTexts();
    FreeCellCtrls();
    if (!G.hGrid) return;
    n = G.tbl.rows * G.tbl.cols;
    G.ctrls = (CellCtrl **)xcalloc((size_t)n, sizeof(CellCtrl *));
    G.ctrlN = n;
    for (r = 0; r < G.tbl.rows; r++) {
        for (c = 0; c < G.tbl.cols; c++) {
            Cell *cell = CellAt(&G.tbl, r, c);
            HWND hEdit;
            CellCtrl *ctrl;
            DWORD style;
            if (!IsAnchor(cell)) continue;
            style = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;
            if (cell->align == 1) style |= ES_CENTER;
            else if (cell->align == 2) style |= ES_RIGHT;
            else style |= ES_LEFT;
            hEdit = CreateWindowExW(0, L"EDIT", cell->text ? cell->text : L"", style,
                                    0, 0, 10, 10, G.hGrid, NULL, hInstanceDLL, NULL);
            if (!hEdit) continue;
            SendMessageW(hEdit, WM_SETFONT, (WPARAM)G.hFontCell, FALSE);
            SendMessageW(hEdit, EM_SETLIMITTEXT, 0, 0);
            ctrl = (CellCtrl *)xcalloc(1, sizeof(CellCtrl));
            ctrl->hwnd = hEdit;
            ctrl->row = r;
            ctrl->col = c;
            ctrl->orig = (WNDPROC)SetWindowLongPtrW(hEdit, GWLP_WNDPROC, (LONG_PTR)CellEditProc);
            SetWindowLongPtrW(hEdit, GWLP_USERDATA, (LONG_PTR)ctrl);
            G.ctrls[r * G.tbl.cols + c] = ctrl;
        }
    }
    LayoutGrid();
    UpdateStatusBar();
}

static void ApplyAlignStyle(CellCtrl *ctrl, int align)
{
    LONG_PTR st;
    if (!ctrl || !ctrl->hwnd) return;
    st = GetWindowLongPtrW(ctrl->hwnd, GWL_STYLE);
    st &= ~(LONG_PTR)(ES_LEFT | ES_CENTER | ES_RIGHT);
    st |= (align == 1) ? ES_CENTER : (align == 2 ? ES_RIGHT : ES_LEFT);
    SetWindowLongPtrW(ctrl->hwnd, GWL_STYLE, st);
    SetWindowPos(ctrl->hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    InvalidateRect(ctrl->hwnd, NULL, TRUE);
}

static void ExpandRectToMerges(int *r1, int *c1, int *r2, int *c2)
{
    int changed = TRUE, guard = 0;
    while (changed && guard++ < 20) {
        int r, c;
        changed = FALSE;
        for (r = 0; r < G.tbl.rows; r++) {
            for (c = 0; c < G.tbl.cols; c++) {
                Cell *a = CellAt(&G.tbl, r, c);
                int ar2, ac2;
                if (!IsAnchor(a) || (a->rowspan <= 1 && a->colspan <= 1)) continue;
                ar2 = r + a->rowspan - 1;
                ac2 = c + a->colspan - 1;
                if (ar2 < *r1 || r > *r2 || ac2 < *c1 || c > *c2) continue;
                if (r < *r1) { *r1 = r; changed = TRUE; }
                if (ar2 > *r2) { *r2 = ar2; changed = TRUE; }
                if (c < *c1) { *c1 = c; changed = TRUE; }
                if (ac2 > *c2) { *c2 = ac2; changed = TRUE; }
            }
        }
    }
}

static void SetSelectionRange(int r1, int c1, int r2, int c2)
{
    G.selR1 = r1; G.selR2 = r2; G.selC1 = c1; G.selC2 = c2;
    if (G.selR1 > G.selR2) { int t = G.selR1; G.selR1 = G.selR2; G.selR2 = t; }
    if (G.selC1 > G.selC2) { int t = G.selC1; G.selC1 = G.selC2; G.selC2 = t; }
    G.curRow = r1; G.curCol = c1;
    G.anchorR = r1; G.anchorC = c1;
    InvalidateGridCells();
    UpdateStatusBar();
}

/* ---------------------------------------------------------------- table operations */

static void OnAddRow(void)
{
    Table nt;
    int r, c, at;
    SyncEditTexts();
    if (!TableCanGrow(G.tbl.rows + 1, G.tbl.cols)) {
        MessageBoxW(G.hDlg, L"Достигнут предел размера таблицы.", L"Таблица", MB_OK | MB_ICONINFORMATION);
        return;
    }
    at = G.curRow + 1;
    if (at > G.tbl.rows) at = G.tbl.rows;
    TableInit(&nt, G.tbl.rows + 1, G.tbl.cols);
    memcpy(nt.colw, G.tbl.colw, sizeof(nt.colw));
    for (r = 0; r < G.tbl.rows; r++) {
        for (c = 0; c < G.tbl.cols; c++) {
            Cell *old = CellAt(&G.tbl, r, c);
            int nr, nrs;
            Cell *nc;
            if (!IsAnchor(old)) continue;
            nrs = old->rowspan;
            if (r < at) {
                nr = r;
                if (at < r + old->rowspan) nrs++;
            } else {
                nr = r + 1;
            }
            nc = CellAt(&nt, nr, c);
            nc->text = old->text; old->text = NULL;
            nc->bg = old->bg; nc->align = old->align;
            nc->rowspan = nrs; nc->colspan = old->colspan;
        }
    }
    TableMarkCovered(&nt);
    TableFree(&G.tbl);
    G.tbl = nt;
    SetSelectionRange(at, G.curCol, at, G.curCol);
    RebuildGrid(FALSE);
}

static void OnDelRow(void)
{
    Table nt;
    int r, c, r1, r2, del, nr;
    SyncEditTexts();
    if (TableHasMerges(&G.tbl)) {
        MessageBoxW(G.hDlg, L"Перед удалением строк разъедините объединённые ячейки.", L"Таблица", MB_OK | MB_ICONINFORMATION);
        return;
    }
    r1 = G.selR1; r2 = G.selR2;
    del = r2 - r1 + 1;
    if (G.tbl.rows - del < 1) {
        MessageBoxW(G.hDlg, L"Нельзя удалить все строки таблицы.", L"Таблица", MB_OK | MB_ICONINFORMATION);
        return;
    }
    TableInit(&nt, G.tbl.rows - del, G.tbl.cols);
    memcpy(nt.colw, G.tbl.colw, sizeof(nt.colw));
    for (r = 0; r < G.tbl.rows; r++) {
        if (r >= r1 && r <= r2) continue;
        nr = (r < r1) ? r : (r - del);
        for (c = 0; c < G.tbl.cols; c++) {
            Cell *old = CellAt(&G.tbl, r, c);
            Cell *nc = CellAt(&nt, nr, c);
            nc->text = old->text; old->text = NULL;
            nc->bg = old->bg; nc->align = old->align;
            nc->rowspan = old->rowspan; nc->colspan = old->colspan;
        }
    }
    TableFree(&G.tbl);
    G.tbl = nt;
    if (r1 >= G.tbl.rows) r1 = G.tbl.rows - 1;
    if (G.curCol >= G.tbl.cols) G.curCol = G.tbl.cols - 1;
    SetSelectionRange(r1, G.curCol, r1, G.curCol);
    RebuildGrid(FALSE);
}

static void OnAddCol(void)
{
    Table nt;
    int r, c, at;
    SyncEditTexts();
    if (!TableCanGrow(G.tbl.rows, G.tbl.cols + 1)) {
        MessageBoxW(G.hDlg, L"Достигнут предел размера таблицы.", L"Таблица", MB_OK | MB_ICONINFORMATION);
        return;
    }
    at = G.curCol + 1;
    if (at > G.tbl.cols) at = G.tbl.cols;
    TableInit(&nt, G.tbl.rows, G.tbl.cols + 1);
    for (c = 0; c < G.tbl.cols; c++) {
        nt.colw[c < at ? c : c + 1] = G.tbl.colw[c];
    }
    nt.colw[at] = DEFAULT_COLW;
    for (r = 0; r < G.tbl.rows; r++) {
        for (c = 0; c < G.tbl.cols; c++) {
            Cell *old = CellAt(&G.tbl, r, c);
            int ncpos, ncs;
            Cell *nc;
            if (!IsAnchor(old)) continue;
            ncs = old->colspan;
            if (c < at) {
                ncpos = c;
                if (at < c + old->colspan) ncs++;
            } else {
                ncpos = c + 1;
            }
            nc = CellAt(&nt, r, ncpos);
            nc->text = old->text; old->text = NULL;
            nc->bg = old->bg; nc->align = old->align;
            nc->rowspan = old->rowspan; nc->colspan = ncs;
        }
    }
    TableMarkCovered(&nt);
    TableFree(&G.tbl);
    G.tbl = nt;
    if (G.curRow >= G.tbl.rows) G.curRow = G.tbl.rows - 1;
    SetSelectionRange(G.curRow, at, G.curRow, at);
    RebuildGrid(FALSE);
}

static void OnDelCol(void)
{
    Table nt;
    int r, c, c1, c2, del, nc;
    SyncEditTexts();
    if (TableHasMerges(&G.tbl)) {
        MessageBoxW(G.hDlg, L"Перед удалением столбцов разъедините объединённые ячейки.", L"Таблица", MB_OK | MB_ICONINFORMATION);
        return;
    }
    c1 = G.selC1; c2 = G.selC2;
    del = c2 - c1 + 1;
    if (G.tbl.cols - del < 1) {
        MessageBoxW(G.hDlg, L"Нельзя удалить все столбцы таблицы.", L"Таблица", MB_OK | MB_ICONINFORMATION);
        return;
    }
    TableInit(&nt, G.tbl.rows, G.tbl.cols - del);
    for (c = 0; c < G.tbl.cols; c++) {
        if (c >= c1 && c <= c2) continue;
        nt.colw[c < c1 ? c : c - del] = G.tbl.colw[c];
    }
    for (r = 0; r < G.tbl.rows; r++) {
        for (c = 0; c < G.tbl.cols; c++) {
            Cell *old, *nc2;
            if (c >= c1 && c <= c2) continue;
            nc = (c < c1) ? c : (c - del);
            old = CellAt(&G.tbl, r, c);
            nc2 = CellAt(&nt, r, nc);
            nc2->text = old->text; old->text = NULL;
            nc2->bg = old->bg; nc2->align = old->align;
            nc2->rowspan = old->rowspan; nc2->colspan = old->colspan;
        }
    }
    TableFree(&G.tbl);
    G.tbl = nt;
    if (c1 >= G.tbl.cols) c1 = G.tbl.cols - 1;
    if (G.curRow >= G.tbl.rows) G.curRow = G.tbl.rows - 1;
    SetSelectionRange(G.curRow, c1, G.curRow, c1);
    RebuildGrid(FALSE);
}

static void OnMerge(void)
{
    int r1, r2, c1, c2, r, c, sr, sc;
    wchar_t *srcText = NULL;
    COLORREF srcBg = BG_NONE;
    int srcAlign = 0;
    SyncEditTexts();
    r1 = G.selR1; r2 = G.selR2; c1 = G.selC1; c2 = G.selC2;
    if (r1 == r2 && c1 == c2) {
        MessageBoxW(G.hDlg, L"Выделите несколько ячеек: клик по первой, затем Shift+клик по последней.", L"Таблица", MB_OK | MB_ICONINFORMATION);
        return;
    }
    ExpandRectToMerges(&r1, &c1, &r2, &c2);
    if (r1 == r2 && c1 == c2) return;

    /* take first non-empty text and its style in reading order */
    for (r = r1; r <= r2 && !srcText; r++) {
        for (c = c1; c <= c2 && !srcText; c++) {
            Cell *cell = CellAt(&G.tbl, r, c);
            if (cell->text && cell->text[0]) {
                srcText = cell->text;
                cell->text = NULL;
                srcBg = cell->bg;
                srcAlign = cell->align;
            }
        }
    }
    /* clear rectangle and make all cells independent */
    for (r = r1; r <= r2; r++) {
        for (c = c1; c <= c2; c++) {
            Cell *cell = CellAt(&G.tbl, r, c);
            if (cell->text) { free(cell->text); cell->text = NULL; }
            cell->rowspan = 1;
            cell->colspan = 1;
            cell->bg = BG_NONE;
            cell->align = 0;
        }
    }
    sr = r1; sc = c1;
    {
        Cell *anchor = CellAt(&G.tbl, sr, sc);
        anchor->text = srcText;
        anchor->bg = srcBg;
        anchor->align = srcAlign;
        anchor->rowspan = r2 - r1 + 1;
        anchor->colspan = c2 - c1 + 1;
    }
    TableMarkCovered(&G.tbl);
    SetSelectionRange(r1, c1, r2, c2);
    RebuildGrid(FALSE);
}

static void OnSplit(void)
{
    int r, c, r1, r2, c1, c2;
    BOOL changed = FALSE;
    SyncEditTexts();
    r1 = G.selR1; r2 = G.selR2; c1 = G.selC1; c2 = G.selC2;
    ExpandRectToMerges(&r1, &c1, &r2, &c2);
    for (r = r1; r <= r2; r++) {
        for (c = c1; c <= c2; c++) {
            Cell *a = CellAt(&G.tbl, r, c);
            if (IsAnchor(a) && (a->rowspan > 1 || a->colspan > 1)) {
                int rr, cc;
                for (rr = r; rr < r + a->rowspan; rr++) {
                    for (cc = c; cc < c + a->colspan; cc++) {
                        Cell *x = CellAt(&G.tbl, rr, cc);
                        if (rr == r && cc == c) continue;
                        x->rowspan = 1;
                        x->colspan = 1;
                    }
                }
                a->rowspan = 1;
                a->colspan = 1;
                changed = TRUE;
            }
        }
    }
    if (changed) {
        SetSelectionRange(r1, c1, r2, c2);
        RebuildGrid(FALSE);
    }
}

static void OnAlign(int align)
{
    int r, c;
    if (!G.formatHtml) {
        /* GFM alignment is column-wide: apply to whole columns intersecting selection */
        for (c = G.selC1; c <= G.selC2; c++) {
            for (r = 0; r < G.tbl.rows; r++) {
                Cell *cell = CellAt(&G.tbl, r, c);
                if (IsAnchor(cell)) cell->align = align;
            }
        }
    } else {
        for (r = G.selR1; r <= G.selR2; r++) {
            for (c = G.selC1; c <= G.selC2; c++) {
                Cell *cell = CellAt(&G.tbl, r, c);
                if (IsAnchor(cell)) cell->align = align;
            }
        }
    }
    if (G.ctrls) {
        int i, n = G.ctrlN;
        for (i = 0; i < n; i++) {
            CellCtrl *ctrl = G.ctrls[i];
            if (!ctrl || !ctrl->hwnd) continue;
            if (!G.formatHtml) {
                if (ctrl->col >= G.selC1 && ctrl->col <= G.selC2)
                    ApplyAlignStyle(ctrl, CellAt(&G.tbl, ctrl->row, ctrl->col)->align);
            } else {
                if (IsSelectedAnchor(ctrl->row, ctrl->col))
                    ApplyAlignStyle(ctrl, CellAt(&G.tbl, ctrl->row, ctrl->col)->align);
            }
        }
    }
    InvalidateGridCells();
}

static void OnColor(void)
{
    CHOOSECOLORW cc;
    COLORREF init = RGB(255, 255, 255);
    Cell *cur = CellAt(&G.tbl, G.curRow, G.curCol);
    memset(&cc, 0, sizeof(cc));
    if (cur->bg != BG_NONE) init = cur->bg;
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = G.hDlg;
    cc.rgbResult = init;
    cc.lpCustColors = G.custColors;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&cc)) return;
    {
        int r, c;
        for (r = G.selR1; r <= G.selR2; r++) {
            for (c = G.selC1; c <= G.selC2; c++) {
                Cell *cell = CellAt(&G.tbl, r, c);
                if (IsAnchor(cell)) cell->bg = cc.rgbResult;
            }
        }
    }
    InvalidateGridCells();
}

static void OnNoColor(void)
{
    int r, c;
    for (r = G.selR1; r <= G.selR2; r++) {
        for (c = G.selC1; c <= G.selC2; c++) {
            Cell *cell = CellAt(&G.tbl, r, c);
            if (IsAnchor(cell)) cell->bg = BG_NONE;
        }
    }
    InvalidateGridCells();
}

static void OnWidthDelta(int delta)
{
    int c = G.curCol;
    if (c < 0 || c >= G.tbl.cols) return;
    G.tbl.colw[c] += delta;
    if (G.tbl.colw[c] < MIN_COLW) G.tbl.colw[c] = MIN_COLW;
    if (G.tbl.colw[c] > MAX_COLW) G.tbl.colw[c] = MAX_COLW;
    LayoutGrid();
    UpdateStatusBar();
}

/* ---------------------------------------------------------------- dialog */

static HWND MakeButton(HWND hDlg, int id, const wchar_t *text)
{
    HWND h = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                             0, 0, 10, 10, hDlg, (HMENU)(INT_PTR)id, hInstanceDLL, NULL);
    if (h && G.hFontUi) SendMessageW(h, WM_SETFONT, (WPARAM)G.hFontUi, FALSE);
    return h;
}

static HWND MakeStatic(HWND hDlg, int id, const wchar_t *text, DWORD extraStyle)
{
    HWND h = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | extraStyle,
                             0, 0, 10, 10, hDlg, (HMENU)(INT_PTR)id, hInstanceDLL, NULL);
    if (h && G.hFontUi) SendMessageW(h, WM_SETFONT, (WPARAM)G.hFontUi, FALSE);
    return h;
}

static void LayoutDialog(HWND hDlg)
{
    RECT rc;
    int W, H, x, y, bottomY, statusW, okX, cancelX, gridH;
    GetClientRect(hDlg, &rc);
    W = rc.right - rc.left;
    H = rc.bottom - rc.top;
    x = 10;
    /* row 1 */
    y = 10;
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_ADDROW), x, y, 94, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_DELROW), x + 98, y, 94, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_ADDCOL), x + 200, y, 94, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_DELCOL), x + 298, y, 94, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_MERGE), x + 400, y, 104, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_SPLIT), x + 508, y, 92, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_ALIGNL), x + 610, y, 34, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_ALIGNC), x + 646, y, 34, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_ALIGNR), x + 682, y, 34, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_COLOR), x + 726, y, 92, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_NOCOLOR), x + 822, y, 96, 26, TRUE);
    /* row 2 */
    y = 42;
    MoveWindow(GetDlgItem(hDlg, IDC_STATIC_WLBL), x, y, 114, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_WMINUS), x + 116, y, 28, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_STATIC_WVAL), x + 146, y, 34, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_BTN_WPLUS), x + 182, y, 28, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_STATIC_UNIT), x + 214, y, 64, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_RADIO_GFM), x + 286, y, 138, 26, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDC_RADIO_HTML), x + 430, y, 214, 26, TRUE);
    if (W < 960) W = 960;
    /* grid */
    bottomY = H - 42;
    gridH = bottomY - 76;
    if (gridH < 100) gridH = 100;
    MoveWindow(G.hGrid, 10, 76, W - 20, gridH, TRUE);
    /* bottom */
    y = bottomY + 6;
    cancelX = W - 10 - 88;
    okX = cancelX - 8 - 88;
    MoveWindow(GetDlgItem(hDlg, IDOK), okX, y, 88, 28, TRUE);
    MoveWindow(GetDlgItem(hDlg, IDCANCEL), cancelX, y, 88, 28, TRUE);
    statusW = okX - 10 - 12;
    if (statusW < 100) statusW = 100;
    MoveWindow(G.hStatus, 10, y, statusW, 28, TRUE);
}

static void OnOk(HWND hDlg)
{
    WBuf b;
    BOOL hasMerge, hasColor;
    SyncEditTexts();
    hasMerge = TableHasMerges(&G.tbl);
    hasColor = TableHasColors(&G.tbl);
    if (!G.formatHtml && (hasMerge || hasColor)) {
        int r = MessageBoxW(hDlg,
            L"В формате Markdown (GFM) не сохраняются объединения ячеек и цвета.\n\nСохранить как HTML-таблицу?",
            L"Таблица", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL) return;
        if (r == IDYES) G.formatHtml = TRUE;
    }
    if (G.formatHtml) SerializeHtml(&G.tbl, &b);
    else SerializeGfm(&G.tbl, &b);
    if (G.result) free(G.result);
    G.result = BufTake(&b);
    EndDialog(hDlg, IDOK);
}

static INT_PTR CALLBACK TableDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_INITDIALOG: {
        RECT rc;
        int idx;
        G.hDlg = hDlg;
        SetWindowPos(hDlg, NULL, 0, 0, 980, 660, SWP_NOMOVE | SWP_NOZORDER);
        if (GetWindowRect(hMainWnd, &rc)) {
            int x = rc.left + ((rc.right - rc.left) - 980) / 2;
            int y = rc.top + ((rc.bottom - rc.top) - 660) / 2;
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            SetWindowPos(hDlg, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        }
        SetWindowTextW(hDlg, L"Редактор таблиц");

        G.hFontUi = CreateFontW(-MulDiv(9, GetDeviceCaps(GetDC(hDlg), LOGPIXELSY), 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        G.hFontCell = CreateFontW(-MulDiv(9, GetDeviceCaps(GetDC(hDlg), LOGPIXELSY), 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  FIXED_PITCH | FF_MODERN, L"Consolas");

        MakeButton(hDlg, IDC_BTN_ADDROW, L"+ строка");
        MakeButton(hDlg, IDC_BTN_DELROW, L"− строка");
        MakeButton(hDlg, IDC_BTN_ADDCOL, L"+ столбец");
        MakeButton(hDlg, IDC_BTN_DELCOL, L"− столбец");
        MakeButton(hDlg, IDC_BTN_MERGE, L"Объединить");
        MakeButton(hDlg, IDC_BTN_SPLIT, L"Разъединить");
        MakeButton(hDlg, IDC_BTN_ALIGNL, L"Л");
        MakeButton(hDlg, IDC_BTN_ALIGNC, L"Ц");
        MakeButton(hDlg, IDC_BTN_ALIGNR, L"П");
        MakeButton(hDlg, IDC_BTN_COLOR, L"Цвет…");
        MakeButton(hDlg, IDC_BTN_NOCOLOR, L"Без цвета");
        MakeButton(hDlg, IDC_BTN_WMINUS, L"−");
        MakeButton(hDlg, IDC_BTN_WPLUS, L"+");
        MakeButton(hDlg, IDOK, L"Применить");
        MakeButton(hDlg, IDCANCEL, L"Отмена");
        MakeStatic(hDlg, IDC_STATIC_WLBL, L"Ширина столбца:", SS_LEFT);
        MakeStatic(hDlg, IDC_STATIC_WVAL, L"14", SS_CENTER);
        MakeStatic(hDlg, IDC_STATIC_UNIT, L"символов", SS_LEFT);
        MakeStatic(hDlg, IDC_STATIC_STATUS, L"", SS_LEFT | SS_ENDELLIPSIS);

        {
            HWND hGfm = CreateWindowExW(0, L"BUTTON", L"Markdown (GFM)",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON,
                                        0, 0, 10, 10, hDlg, (HMENU)(INT_PTR)IDC_RADIO_GFM, hInstanceDLL, NULL);
            HWND hHtml = CreateWindowExW(0, L"BUTTON", L"HTML (цвета, объединения)",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON,
                                         0, 0, 10, 10, hDlg, (HMENU)(INT_PTR)IDC_RADIO_HTML, hInstanceDLL, NULL);
            SendMessageW(hGfm, WM_SETFONT, (WPARAM)G.hFontUi, FALSE);
            SendMessageW(hHtml, WM_SETFONT, (WPARAM)G.hFontUi, FALSE);
            SendMessageW(hGfm, BM_SETCHECK, G.formatHtml ? BST_UNCHECKED : BST_CHECKED, 0);
            SendMessageW(hHtml, BM_SETCHECK, G.formatHtml ? BST_CHECKED : BST_UNCHECKED, 0);
            G.hStatus = GetDlgItem(hDlg, IDC_STATIC_STATUS);
            G.hWidthVal = GetDlgItem(hDlg, IDC_STATIC_WVAL);
            (void)hGfm; (void)hHtml;
        }

        G.hGrid = CreateWindowExW(0, L"AkelTableGrid", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_HSCROLL | WS_VSCROLL | WS_CLIPCHILDREN,
                                  0, 0, 10, 10, hDlg, (HMENU)(INT_PTR)IDC_GRIDHOST, hInstanceDLL, NULL);
        LayoutDialog(hDlg);
        RebuildGrid(FALSE);
        UpdateStatusBar();
        idx = G.curRow * G.tbl.cols + G.curCol;
        if (G.ctrls && G.ctrls[idx] && G.ctrls[idx]->hwnd) {
            SetFocus(G.ctrls[idx]->hwnd);
            SendMessageW(G.ctrls[idx]->hwnd, EM_SETSEL, 0, -1);
        }
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam), code = HIWORD(wParam);
        if (code == BN_CLICKED) {
            switch (id) {
            case IDOK: OnOk(hDlg); return TRUE;
            case IDCANCEL: EndDialog(hDlg, IDCANCEL); return TRUE;
            case IDC_BTN_ADDROW: OnAddRow(); return TRUE;
            case IDC_BTN_DELROW: OnDelRow(); return TRUE;
            case IDC_BTN_ADDCOL: OnAddCol(); return TRUE;
            case IDC_BTN_DELCOL: OnDelCol(); return TRUE;
            case IDC_BTN_MERGE: OnMerge(); return TRUE;
            case IDC_BTN_SPLIT: OnSplit(); return TRUE;
            case IDC_BTN_ALIGNL: OnAlign(0); return TRUE;
            case IDC_BTN_ALIGNC: OnAlign(1); return TRUE;
            case IDC_BTN_ALIGNR: OnAlign(2); return TRUE;
            case IDC_BTN_COLOR: OnColor(); return TRUE;
            case IDC_BTN_NOCOLOR: OnNoColor(); return TRUE;
            case IDC_BTN_WMINUS: OnWidthDelta(-1); return TRUE;
            case IDC_BTN_WPLUS: OnWidthDelta(1); return TRUE;
            case IDC_RADIO_GFM: G.formatHtml = FALSE; return TRUE;
            case IDC_RADIO_HTML: G.formatHtml = TRUE; return TRUE;
            }
        }
        return TRUE;
    }
    case WM_CLOSE:
        EndDialog(hDlg, IDCANCEL);
        return TRUE;
    case WM_DESTROY:
        G.hDlg = NULL;
        return TRUE;
    }
    return FALSE;
}

static void CleanupDialogData(void)
{
    int i;
    FreeCellCtrlStructsOnly();
    TableFree(&G.tbl);
    for (i = 0; i < G.nBrush; i++) {
        if (G.brushes[i].br) DeleteObject(G.brushes[i].br);
    }
    G.nBrush = 0;
    if (G.hFontUi) { DeleteObject(G.hFontUi); G.hFontUi = NULL; }
    if (G.hFontCell) { DeleteObject(G.hFontCell); G.hFontCell = NULL; }
    if (G.result) { free(G.result); G.result = NULL; }
    G.hDlg = NULL;
    G.hGrid = NULL;
    G.hStatus = NULL;
    G.hWidthVal = NULL;
    G.ctrls = NULL;
    G.scrollX = G.scrollY = 0;
}

static void DoTableEdit(void)
{
    HWND hEdit = GetActiveEdit();
    wchar_t *text = NULL;
    int len = 0, selS = 0, selE = 0, caretLine = 0;
    DWORD s = 0, e = 0;
    BOOL prepared = FALSE;

    if (!hEdit) return;
    if (SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_READONLY, 0)) {
        MessageBoxW(hMainWnd, L"Документ открыт только для чтения.", L"Таблица", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!ReadDocument(hEdit, &text)) return;
    len = (int)wcslen(text);

    memset(&G, 0, sizeof(G));
    G.targetStart = G.targetEnd = 0;
    G.insertMode = 0;
    G.formatHtml = FALSE;
    G.selR1 = G.selR2 = G.selC1 = G.selC2 = 0;
    G.anchorR = G.anchorC = G.curRow = G.curCol = 0;

    SendMessageW(hEdit, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    selS = (int)s; selE = (int)e;
    if (selS > selE) { int t = selS; selS = selE; selE = t; }
    if (selS < 0) selS = 0;
    if (selE > len) selE = len;

    if (selE > selS) {
        int a = selS, b = selE;
        while (b > a && text[b - 1] == L'\r') b--;
        if (b > a) {
            int ts = a, te = b;
            TrimRange(text, &ts, &te);
            if (te > ts && FindCI(text + ts, te - ts, 0, L"<table") == 0) {
                if (ParseHtmlTable(text + ts, te - ts, &G.tbl)) {
                    G.targetStart = a; G.targetEnd = b; G.formatHtml = TRUE; prepared = TRUE;
                }
            }
            if (!prepared && ParseGfmRange(text, a, b, &G.tbl)) {
                G.targetStart = a; G.targetEnd = b; G.formatHtml = FALSE; prepared = TRUE;
            }
            if (!prepared) {
                if (ParseLooseRange(text, a, b, &G.tbl)) {
                    G.targetStart = a; G.targetEnd = b; G.formatHtml = FALSE; prepared = TRUE;
                } else {
                    MessageBoxW(hMainWnd, L"Выделено слишком много строк или столбцов (максимум 100×20, 600 ячеек).", L"Таблица", MB_OK | MB_ICONINFORMATION);
                    FreeDocumentText(text);
                    return;
                }
            }
        }
    }

    if (!prepared) {
        LineSpan *lines = NULL;
        int n = 0;
        caretLine = (int)SendMessageW(hEdit, AEM_GETLINENUMBER, (WPARAM)AEGL_UNWRAPLINEFROMRICHOFFSET, (LPARAM)-1);
        lines = SplitLinesRange(text, 0, len, &n);
        if (caretLine < 0) caretLine = 0;
        if (caretLine >= n) caretLine = n - 1;
        {
            int hs, he;
            if (FindHtmlTableAt(text, len, selS, &hs, &he)) {
                if (ParseHtmlTable(text + hs, he - hs, &G.tbl)) {
                    G.targetStart = hs; G.targetEnd = he; G.formatHtml = TRUE; prepared = TRUE;
                }
            }
        }
        if (!prepared) {
            int ls = caretLine, le = caretLine;
            #define LINE_HAS_PIPE(i) ({ int _s = lines[i].start, _e = lines[i].end, _has = 0; while (_s < _e) { if (text[_s] == L'|') { _has = 1; break; } _s++; } _has; })
            if (LINE_HAS_PIPE(caretLine)) {
                while (ls > 0 && LINE_HAS_PIPE(ls - 1)) ls--;
                while (le + 1 < n && LINE_HAS_PIPE(le + 1)) le++;
                if (le - ls + 1 >= 2) {
                    if (ParseGfmLines(text, lines + ls, le - ls + 1, &G.tbl)) {
                        G.targetStart = lines[ls].start;
                        G.targetEnd = lines[le].end;
                        G.formatHtml = FALSE;
                        prepared = TRUE;
                    }
                }
            }
            #undef LINE_HAS_PIPE
        }
        if (!prepared) {
            int lsOff, leOff, i, emptyLine = TRUE;
            TableInit(&G.tbl, DEFAULT_ROWS, DEFAULT_COLS);
            G.formatHtml = FALSE;
            lsOff = lines[caretLine].start;
            leOff = lines[caretLine].end;
            for (i = lsOff; i < leOff; i++) {
                if (text[i] != L' ' && text[i] != L'\t') { emptyLine = FALSE; break; }
            }
            if (emptyLine) {
                G.targetStart = lsOff;
                G.targetEnd = leOff;
                G.insertMode = 0;
            } else {
                G.targetStart = leOff;
                G.targetEnd = leOff;
                G.insertMode = 1;
            }
        }
        free(lines);
    }
    FreeDocumentText(text);

    {
        DLGTEMPLATE tpl;
        struct {
            DLGTEMPLATE dlg;
            WORD menu;
            WORD windowClass;
            wchar_t title[40];
        } t;
        memset(&t, 0, sizeof(t));
        t.dlg.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
        t.dlg.dwExtendedStyle = 0;
        t.dlg.cdit = 0;
        lstrcpyW(t.title, L"Редактор таблиц");
        (void)tpl;

        if (DialogBoxIndirectParamW(hInstanceDLL, (LPCDLGTEMPLATEW)&t, hMainWnd, TableDlgProc, 0) == IDOK) {
            WBuf fin;
            const wchar_t *block = G.result ? G.result : L"";
            BufInit(&fin);
            if (G.insertMode == 1) BufAppend(&fin, L"\r\r");
            BufAppend(&fin, block);
            {
                wchar_t *rep = BufTake(&fin);
                ReplaceRange(hEdit, G.targetStart, G.targetEnd, rep);
                free(rep);
            }
        }
    }
    CleanupDialogData();
}

static void DoAlignColumns(void)
{
    HWND hEdit = GetActiveEdit();
    wchar_t *text = NULL;
    DWORD s = 0, e = 0;
    int selS, selE, len;
    WBuf out;

    if (!hEdit) return;
    if (SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_READONLY, 0)) {
        MessageBoxW(hMainWnd, L"Документ открыт только для чтения.", L"Выравнивание по столбцам", MB_OK | MB_ICONINFORMATION);
        return;
    }
    SendMessageW(hEdit, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    selS = (int)s; selE = (int)e;
    if (selS > selE) { int t = selS; selS = selE; selE = t; }
    if (selE - selS < 2) {
        MessageBoxW(hMainWnd, L"Выделите несколько строк для выравнивания по столбцам.\n\nТаблицы по табам или 2+ пробелам считаются разделителями столбцов, одиночный пробел остаётся внутри ячейки.",
                    L"Выравнивание по столбцам", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!ReadDocument(hEdit, &text)) return;
    len = (int)wcslen(text);
    if (selS < 0) selS = 0;
    if (selE > len) selE = len;
    BuildAlignedText(text, selS, selE, &out);
    {
        wchar_t *rep = BufTake(&out);
        ReplaceRange(hEdit, selS, selE, rep);
        free(rep);
    }
    FreeDocumentText(text);
}

/* ---------------------------------------------------------------- plugin entry */

void __declspec(dllexport) DllAkelPadID(PLUGINVERSION *pv)
{
    pv->dwAkelDllVersion = AKELDLL;
    pv->dwExeMinVersion3x = MAKE_IDENTIFIER(-1, -1, -1, -1);
    pv->dwExeMinVersion4x = MAKE_IDENTIFIER(4, 9, 7, 0);
    pv->pPluginName = "TableEdit";
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        WNDCLASSW wc;
        hInstanceDLL = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        memset(&wc, 0, sizeof(wc));
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = GridWndProc;
        wc.hInstance = hinstDLL;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = L"AkelTableGrid";
        RegisterClassW(&wc);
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
        if (nAction == DLLA_TABLE_EDIT) DoTableEdit();
        else if (nAction == DLLA_TABLE_ALIGN) DoAlignColumns();
        pd->nUnload = UD_NONUNLOAD_UNCHANGE;
        return;
    }
    pd->nUnload = UD_NONUNLOAD_ACTIVE;
}
