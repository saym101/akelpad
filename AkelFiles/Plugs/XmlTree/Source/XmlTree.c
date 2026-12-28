#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <wchar.h>
#include "../../Coder/Source/AkelEdit.h"
#include "../../Coder/Source/AkelDLL.h"

#define DLLA_XML_TREE_TOGGLE 1
#define XML_DOCK_WIDTH 380
#define XML_DOCK_HEIGHT 600
#define XML_RESIZE_EDGE 6
#define XML_TIMER_ID 1
#define XML_MAX_NODES 30000
#define XML_MAX_LABEL 260
#define XML_MAX_DEPTH 256

/* ---------- XML DOM structures ---------- */

enum {
    XN_ROOT = 0,
    XN_ELEMENT,
    XN_TEXT,
    XN_CDATA,
    XN_COMMENT,
    XN_PI,
    XN_DOCTYPE
};

typedef struct {
    int kind;
    int parent;
    int firstChild;
    int lastChild;
    int nextSibling;
    int depth;
    int startOff, endOff;
    int startLine, startCol, endLine, endCol;
    int nameOff, nameLen;
    wchar_t *label;
    HTREEITEM hItem;
} XmlNode;

typedef struct {
    XmlNode *nodes;
    int nNodes;
    int capNodes;
    int truncated;
} XmlDoc;

typedef struct {
    const wchar_t *text;
    int len;
    int pos;
    int line, col;
    XmlDoc *doc;
    int stack[XML_MAX_DEPTH];
    int stackLen;
} XmlParser;

/* ---------- plugin globals ---------- */

static HINSTANCE hInstanceDLL = NULL;
static HWND hMainWnd = NULL;
static BOOL bInitCommon = FALSE;
static BOOL bInitMain = FALSE;

static HWND hWndDock = NULL;
static HWND hWndTree = NULL;
static DOCK *lpDock = NULL;
static BOOL bDockShown = FALSE;
static BOOL bTreeEnabled = TRUE;
static BOOL bEmbedded = FALSE;
static HFONT hFontTree = NULL;

static XmlDoc *gDoc = NULL;
static HWND hLastEdit = NULL;
static HWND hLastParsedEdit = NULL;
static DWORD dwLastHash = 0;
static int nLastCaretLine = -1;
static int nLastCaretCol = -1;
static BOOL bSuppressSelect = FALSE;

static void UpdateTree(void);
static void HideDock(void);

/* ---------- small helpers ---------- */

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

static int is_xml_file(const wchar_t *path)
{
    static const wchar_t *exts[] = {
        L".xml", L".xsl", L".xslt", L".svg", L".xhtml", L".xht", L".config",
        L".csproj", L".vbproj", L".fsproj", L".vcxproj", L".props", L".targets",
        L".resx", L".manifest", L".plist", L".xsd", L".wsdl", L".rss", L".atom",
        L".xaml", L".nuspec", L".pom", L".kml", L".gpx", L".rdf", L".xliff",
        L".xlf", L".dae", L".storyboard", L".appxmanifest", L".csdef", L".cscfg",
        NULL
    };
    int i;
    if (!path || !*path) return 0;
    for (i = 0; exts[i]; i++) {
        if (tail_equals_ci(path, exts[i])) return 1;
    }
    return 0;
}

static int is_ws(wchar_t c)
{
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

/* ---------- DOM helpers ---------- */

static void doc_free(XmlDoc *d)
{
    int i;
    if (!d) return;
    for (i = 0; i < d->nNodes; i++) {
        if (d->nodes[i].label) free(d->nodes[i].label);
    }
    free(d->nodes);
    free(d);
}

static int doc_new_node(XmlDoc *d, int kind, int parent, int startOff, int startLine, int startCol)
{
    XmlNode *n;
    int idx;

    if (!d) return -1;
    if (d->nNodes >= XML_MAX_NODES) {
        d->truncated = 1;
        return -1;
    }
    if (d->nNodes == d->capNodes) {
        int nc = d->capNodes ? d->capNodes * 2 : 128;
        XmlNode *nn = (XmlNode *)realloc(d->nodes, (size_t)nc * sizeof(XmlNode));
        if (!nn) return -1;
        d->nodes = nn;
        d->capNodes = nc;
    }
    idx = d->nNodes++;
    n = &d->nodes[idx];
    ZeroMemory(n, sizeof(XmlNode));
    n->kind = kind;
    n->parent = parent;
    n->firstChild = -1;
    n->lastChild = -1;
    n->nextSibling = -1;
    n->startOff = startOff;
    n->endOff = startOff;
    n->startLine = startLine;
    n->startCol = startCol;
    n->endLine = startLine;
    n->endCol = startCol;
    n->depth = (parent >= 0) ? d->nodes[parent].depth + 1 : 0;
    if (parent >= 0) {
        n = &d->nodes[idx];
        if (d->nodes[parent].lastChild >= 0)
            d->nodes[d->nodes[parent].lastChild].nextSibling = idx;
        else
            d->nodes[parent].firstChild = idx;
        d->nodes[parent].lastChild = idx;
    }
    return idx;
}

/* Build a collapsed, truncated display label from text[start..end) with optional prefix. */
static wchar_t *make_label(const wchar_t *prefix, const wchar_t *text, int start, int end, int maxChars)
{
    int plen = prefix ? (int)wcslen(prefix) : 0;
    wchar_t *out;
    int o = 0, i;
    int lastWasSpace = 0;
    int maxTotal = plen + maxChars + 3;
    int contentChars = 0;
    int truncated = 0;

    out = (wchar_t *)malloc((size_t)(maxTotal + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    if (plen > 0) {
        memcpy(out, prefix, (size_t)plen * sizeof(wchar_t));
        o = plen;
    }
    for (i = start; i < end; i++) {
        wchar_t c = text[i];
        if (is_ws(c)) {
            if (o > plen && !lastWasSpace) {
                if (contentChars >= maxChars) { truncated = 1; break; }
                out[o++] = L' ';
                contentChars++;
                lastWasSpace = 1;
            }
        } else {
            if (contentChars >= maxChars) { truncated = 1; break; }
            out[o++] = c;
            contentChars++;
            lastWasSpace = 0;
        }
    }
    while (o > plen && out[o - 1] == L' ') o--;
    if (truncated) out[o++] = 0x2026; /* … */
    out[o] = 0;
    if (o == plen) {
        /* nothing meaningful in range */
        if (plen == 0) {
            free(out);
            return NULL;
        }
    }
    return out;
}

/* ---------- XML parser ---------- */

static wchar_t adv_char(XmlParser *p)
{
    wchar_t c;
    if (p->pos >= p->len) return 0;
    c = p->text[p->pos++];
    if (c == L'\r') {
        if (p->pos < p->len && p->text[p->pos] == L'\n') p->pos++;
        p->line++;
        p->col = 1;
        return L'\n';
    }
    if (c == L'\n') {
        p->line++;
        p->col = 1;
        return L'\n';
    }
    p->col++;
    return c;
}

static int starts_with(const XmlParser *p, const wchar_t *lit)
{
    int n = (int)wcslen(lit);
    if (p->pos + n > p->len) return 0;
    return wcsncmp(p->text + p->pos, lit, (size_t)n) == 0;
}

static void parse_comment(XmlParser *p)
{
    int startOff = p->pos, sl = p->line, sc = p->col;
    int parent = p->stackLen ? p->stack[p->stackLen - 1] : 0;
    int idx;

    adv_char(p); adv_char(p); adv_char(p); adv_char(p); /* <!-- */
    while (p->pos < p->len) {
        if (starts_with(p, L"-->")) {
            adv_char(p); adv_char(p); adv_char(p);
            break;
        }
        adv_char(p);
    }
    idx = doc_new_node(p->doc, XN_COMMENT, parent, startOff, sl, sc);
    if (idx >= 0) {
        XmlNode *n = &p->doc->nodes[idx];
        n->endOff = p->pos;
        n->endLine = p->line;
        n->endCol = p->col;
        n->label = make_label(L"", p->text, startOff, p->pos, 180);
    }
}

static void parse_cdata(XmlParser *p)
{
    int startOff = p->pos, sl = p->line, sc = p->col;
    int contentStart;
    int parent = p->stackLen ? p->stack[p->stackLen - 1] : 0;
    int idx;
    int k;

    for (k = 0; k < 9; k++) adv_char(p); /* <![CDATA[ */
    contentStart = p->pos;
    while (p->pos < p->len) {
        if (starts_with(p, L"]]>")) {
            int contentEnd = p->pos;
            int el = p->line, ec = p->col;
            adv_char(p); adv_char(p); adv_char(p);
            idx = doc_new_node(p->doc, XN_CDATA, parent, startOff, sl, sc);
            if (idx >= 0) {
                XmlNode *n = &p->doc->nodes[idx];
                n->endOff = p->pos;
                n->endLine = p->line;
                n->endCol = p->col;
                n->label = make_label(L"CDATA: ", p->text, contentStart, contentEnd, 160);
                if (!n->label) {
                    n->label = (wchar_t *)malloc(8 * sizeof(wchar_t));
                    if (n->label) lstrcpynW(n->label, L"CDATA", 8);
                }
            }
            (void)el; (void)ec;
            return;
        }
        adv_char(p);
    }
    /* unterminated CDATA */
    idx = doc_new_node(p->doc, XN_CDATA, parent, startOff, sl, sc);
    if (idx >= 0) {
        XmlNode *n = &p->doc->nodes[idx];
        n->endOff = p->pos;
        n->endLine = p->line;
        n->endCol = p->col;
        n->label = make_label(L"CDATA: ", p->text, contentStart, p->pos, 160);
        if (!n->label) {
            n->label = (wchar_t *)malloc(8 * sizeof(wchar_t));
            if (n->label) lstrcpynW(n->label, L"CDATA", 8);
        }
    }
}

static void parse_pi(XmlParser *p)
{
    int startOff = p->pos, sl = p->line, sc = p->col;
    int parent = p->stackLen ? p->stack[p->stackLen - 1] : 0;
    int idx;

    adv_char(p); adv_char(p); /* <? */
    while (p->pos < p->len) {
        if (starts_with(p, L"?>")) {
            adv_char(p); adv_char(p);
            break;
        }
        adv_char(p);
    }
    idx = doc_new_node(p->doc, XN_PI, parent, startOff, sl, sc);
    if (idx >= 0) {
        XmlNode *n = &p->doc->nodes[idx];
        n->endOff = p->pos;
        n->endLine = p->line;
        n->endCol = p->col;
        n->label = make_label(L"", p->text, startOff, p->pos, 180);
    }
}

static void parse_doctype(XmlParser *p)
{
    int startOff = p->pos, sl = p->line, sc = p->col;
    int parent = p->stackLen ? p->stack[p->stackLen - 1] : 0;
    int idx;
    int bracket = 0;
    wchar_t q = 0;

    while (p->pos < p->len) {
        wchar_t c = p->text[p->pos];
        if (q) {
            if (c == q) q = 0;
            adv_char(p);
            continue;
        }
        if (c == L'"' || c == L'\'') {
            q = c;
            adv_char(p);
            continue;
        }
        if (c == L'[') {
            bracket++;
            adv_char(p);
            continue;
        }
        if (c == L']') {
            if (bracket > 0) bracket--;
            adv_char(p);
            continue;
        }
        if (c == L'>' && bracket == 0) {
            adv_char(p);
            break;
        }
        adv_char(p);
    }
    idx = doc_new_node(p->doc, XN_DOCTYPE, parent, startOff, sl, sc);
    if (idx >= 0) {
        XmlNode *n = &p->doc->nodes[idx];
        n->endOff = p->pos;
        n->endLine = p->line;
        n->endCol = p->col;
        n->label = make_label(L"", p->text, startOff, p->pos, 180);
    }
}

static void parse_element(XmlParser *p)
{
    int startOff = p->pos, sl = p->line, sc = p->col;
    int nameStart, nameLen;
    int closed = 0, selfClosing = 0;
    int parent = p->stackLen ? p->stack[p->stackLen - 1] : 0;
    int idx;
    wchar_t q = 0;

    adv_char(p); /* < */
    nameStart = p->pos;
    while (p->pos < p->len) {
        wchar_t c = p->text[p->pos];
        if (is_ws(c) || c == L'>' || c == L'/' || c == L'<') break;
        adv_char(p);
    }
    nameLen = p->pos - nameStart;

    while (p->pos < p->len) {
        wchar_t c = p->text[p->pos];
        if (q) {
            if (c == q) q = 0;
            adv_char(p);
            continue;
        }
        if (c == L'"' || c == L'\'') {
            q = c;
            adv_char(p);
            continue;
        }
        if (c == L'>') {
            int k = p->pos - 1;
            while (k >= startOff && is_ws(p->text[k])) k--;
            selfClosing = (k > startOff && p->text[k] == L'/');
            adv_char(p);
            closed = 1;
            break;
        }
        if (c == L'<') {
            /* malformed start tag: stop before next tag */
            break;
        }
        adv_char(p);
    }

    idx = doc_new_node(p->doc, XN_ELEMENT, parent, startOff, sl, sc);
    if (idx >= 0) {
        XmlNode *n = &p->doc->nodes[idx];
        n->nameOff = nameStart;
        n->nameLen = nameLen;
        n->endOff = p->pos;
        n->endLine = p->line;
        n->endCol = p->col;
        n->label = make_label(L"", p->text, startOff, p->pos, XML_MAX_LABEL);
        if (!n->label) {
            n->label = (wchar_t *)malloc(8 * sizeof(wchar_t));
            if (n->label) lstrcpynW(n->label, L"<>", 8);
        }
        if (closed && !selfClosing) {
            if (p->stackLen < XML_MAX_DEPTH) {
                p->stack[p->stackLen++] = idx;
            } else {
                /* too deep: treat as self-closed */
                n->endOff = p->pos;
                n->endLine = p->line;
                n->endCol = p->col;
            }
        }
    }
    (void)closed;
}

static void parse_end_tag(XmlParser *p)
{
    int startOff = p->pos, sl = p->line, sc = p->col;
    int nameStart, nameLen;
    int match = -1, k;

    adv_char(p); /* < */
    adv_char(p); /* / */
    while (p->pos < p->len && is_ws(p->text[p->pos])) adv_char(p);
    nameStart = p->pos;
    while (p->pos < p->len) {
        wchar_t c = p->text[p->pos];
        if (is_ws(c) || c == L'>' || c == L'<') break;
        adv_char(p);
    }
    nameLen = p->pos - nameStart;
    while (p->pos < p->len && p->text[p->pos] != L'>' && p->text[p->pos] != L'<') adv_char(p);
    if (p->pos < p->len && p->text[p->pos] == L'>') adv_char(p);

    for (k = p->stackLen - 1; k >= 0; k--) {
        XmlNode *el = &p->doc->nodes[p->stack[k]];
        if (el->nameLen == nameLen && nameLen > 0 &&
            wcsncmp(p->text + el->nameOff, p->text + nameStart, (size_t)nameLen) == 0) {
            match = k;
            break;
        }
    }
    if (match >= 0) {
        for (k = p->stackLen - 1; k > match; k--) {
            XmlNode *un = &p->doc->nodes[p->stack[k]];
            un->endOff = startOff;
            un->endLine = sl;
            un->endCol = sc;
        }
        {
            XmlNode *m = &p->doc->nodes[p->stack[match]];
            m->endOff = p->pos;
            m->endLine = p->line;
            m->endCol = p->col;
        }
        p->stackLen = match;
    }
}

static void parse_text(XmlParser *p)
{
    int segStart = p->pos;
    int segEnd;
    int firstNonWs = -1, fLine = 0, fCol = 0;
    int parent = p->stackLen ? p->stack[p->stackLen - 1] : 0;
    int idx;

    while (p->pos < p->len && p->text[p->pos] != L'<') {
        wchar_t c = p->text[p->pos];
        if (firstNonWs < 0 && !is_ws(c)) {
            firstNonWs = p->pos;
            fLine = p->line;
            fCol = p->col;
        }
        adv_char(p);
    }
    segEnd = p->pos;
    if (firstNonWs >= 0) {
        idx = doc_new_node(p->doc, XN_TEXT, parent, firstNonWs, fLine, fCol);
        if (idx >= 0) {
            XmlNode *n = &p->doc->nodes[idx];
            wchar_t *lbl;
            n->endOff = segEnd;
            n->endLine = p->line;
            n->endCol = p->col;
            /* label from first non-ws to end of segment, collapsing trailing ws */
            lbl = make_label(L"#text: ", p->text, firstNonWs, segEnd, 150);
            if (!lbl) lbl = make_label(L"#text: ", p->text, segStart, segEnd, 150);
            n->label = lbl;
            if (!n->label) {
                /* remove empty text node from tree ordering is complicated; give fallback */
                n->label = (wchar_t *)malloc(16 * sizeof(wchar_t));
                if (n->label) lstrcpynW(n->label, L"#text", 16);
            }
        }
    }
}

static XmlDoc *parse_xml(const wchar_t *text)
{
    XmlDoc *d = (XmlDoc *)calloc(1, sizeof(XmlDoc));
    XmlParser p;
    int rootIdx;

    if (!d) return NULL;
    p.text = text;
    p.len = (int)wcslen(text);
    p.pos = 0;
    p.line = 1;
    p.col = 1;
    p.doc = d;
    p.stackLen = 0;

    rootIdx = doc_new_node(d, XN_ROOT, -1, 0, 1, 1);
    if (rootIdx < 0) { doc_free(d); return NULL; }

    while (p.pos < p.len && !d->truncated) {
        if (p.text[p.pos] != L'<') {
            parse_text(&p);
            continue;
        }
        if (starts_with(&p, L"<!--")) {
            parse_comment(&p);
        } else if (starts_with(&p, L"<![CDATA[")) {
            parse_cdata(&p);
        } else if (starts_with(&p, L"<?")) {
            parse_pi(&p);
        } else if (starts_with(&p, L"</")) {
            parse_end_tag(&p);
        } else if (starts_with(&p, L"<!")) {
            parse_doctype(&p);
        } else {
            parse_element(&p);
        }
    }

    /* close remaining open elements at EOF */
    {
        int k;
        for (k = 0; k < p.stackLen; k++) {
            XmlNode *n = &d->nodes[p.stack[k]];
            n->endOff = p.len;
            n->endLine = p.line;
            n->endCol = p.col;
        }
    }
    return d;
}

/* ---------- tree view ---------- */

static int FindNodeAt(const XmlDoc *d, int line, int col)
{
    int i, best = -1, bestDepth = -1;
    if (!d) return -1;
    for (i = 1; i < d->nNodes; i++) {
        const XmlNode *n = &d->nodes[i];
        int afterStart = (line > n->startLine) || (line == n->startLine && col >= n->startCol);
        int beforeEnd = (line < n->endLine) || (line == n->endLine && col <= n->endCol);
        if (afterStart && beforeEnd) {
            if (n->depth > bestDepth) {
                best = i;
                bestDepth = n->depth;
            }
        }
    }
    return best;
}

static int nInsertedItems = 0;

static void InsertNodeRec(HWND hTree, XmlDoc *d, int idx, HTREEITEM parentItem, int depth)
{
    int child;
    for (child = d->nodes[idx].firstChild; child >= 0; child = d->nodes[child].nextSibling) {
        TVINSERTSTRUCTW tvis;
        HTREEITEM hItem;
        if (nInsertedItems >= XML_MAX_NODES) { d->truncated = 1; break; }
        ZeroMemory(&tvis, sizeof(tvis));
        tvis.hParent = parentItem;
        tvis.hInsertAfter = TVI_LAST;
        tvis.item.mask = TVIF_TEXT | TVIF_PARAM;
        tvis.item.pszText = d->nodes[child].label;
        tvis.item.lParam = (LPARAM)child;
        hItem = (HTREEITEM)SendMessageW(hTree, TVM_INSERTITEMW, 0, (LPARAM)&tvis);
        d->nodes[child].hItem = hItem;
        nInsertedItems++;
        if (hItem && depth < XML_MAX_DEPTH && d->nodes[child].firstChild >= 0) {
            InsertNodeRec(hTree, d, child, hItem, depth + 1);
        }
    }
}

static void ExpandNodeRec(HWND hTree, XmlDoc *d, int idx, int depth, int maxDepth)
{
    int child;
    if (depth > maxDepth) return;
    for (child = d->nodes[idx].firstChild; child >= 0; child = d->nodes[child].nextSibling) {
        if (d->nodes[child].hItem && d->nodes[child].firstChild >= 0) {
            SendMessageW(hTree, TVM_EXPAND, TVE_EXPAND, (LPARAM)d->nodes[child].hItem);
            if (depth + 1 < maxDepth) ExpandNodeRec(hTree, d, child, depth + 1, maxDepth);
        }
    }
}

static void RebuildTreeView(HWND hTree, XmlDoc *d)
{
    int maxExpandDepth;
    bSuppressSelect = TRUE;
    SendMessageW(hTree, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    if (d && d->nNodes > 1) {
        nInsertedItems = 0;
        InsertNodeRec(hTree, d, 0, TVI_ROOT, 0);
        maxExpandDepth = (d->nNodes <= 5000) ? 10000 : 3;
        ExpandNodeRec(hTree, d, 0, 0, maxExpandDepth);
    }
    bSuppressSelect = FALSE;
}

/* ---------- dock UI ---------- */

static HWND GetActiveEdit(void)
{
    if (!hMainWnd) return NULL;
    return (HWND)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_WNDEDIT, 0);
}

static void JumpToNode(int idx)
{
    HWND hEdit = GetActiveEdit();
    int line, lineCount;
    AECHARINDEX ciLine, ciPos;

    if (!gDoc || idx <= 0 || idx >= gDoc->nNodes) return;
    if (!hEdit) return;
    if (hLastParsedEdit && hEdit != hLastParsedEdit) return;

    line = gDoc->nodes[idx].startLine - 1;
    if (line < 0) line = 0;
    lineCount = (int)SendMessageW(hEdit, AEM_GETLINENUMBER, (WPARAM)AEGL_LINECOUNT, 0);
    if (lineCount <= 0) return;
    if (line >= lineCount) line = lineCount - 1;

    ZeroMemory(&ciLine, sizeof(ciLine));
    if (!SendMessageW(hEdit, AEM_GETLINEINDEX, (WPARAM)line, (LPARAM)&ciLine)) return;
    ciPos = ciLine;
    if (gDoc->nodes[idx].startCol > 1) {
        AEINDEXOFFSET io;
        ZeroMemory(&io, sizeof(io));
        io.ciCharIn = &ciLine;
        io.ciCharOut = &ciPos;
        io.nOffset = gDoc->nodes[idx].startCol - 1;
        io.nNewLine = AELB_ASIS;
        SendMessageW(hEdit, AEM_INDEXOFFSET, 0, (LPARAM)&io);
    }
    SetFocus(hEdit);
    SendMessageW(hEdit, AEM_EXSETSEL, (WPARAM)&ciPos, (LPARAM)&ciPos);
    SendMessageW(hEdit, EM_SCROLLCARET, 0, 0);
}

static void SyncSelectionToCaret(void)
{
    HWND hEdit;
    AECHARINDEX ci;
    int line, col, idx;

    if (!gDoc || !hWndTree) return;
    hEdit = GetActiveEdit();
    if (!hEdit || hEdit != hLastParsedEdit) return;

    ZeroMemory(&ci, sizeof(ci));
    if (!SendMessageW(hEdit, AEM_GETINDEX, AEGI_CARETCHAR, (LPARAM)&ci)) return;
    line = ci.nLine + 1;
    col = ci.nCharInLine + 1;
    if (line == nLastCaretLine && col == nLastCaretCol) return;
    nLastCaretLine = line;
    nLastCaretCol = col;

    idx = FindNodeAt(gDoc, line, col);
    if (idx > 0 && idx < gDoc->nNodes && gDoc->nodes[idx].hItem) {
        bSuppressSelect = TRUE;
        SendMessageW(hWndTree, TVM_SELECTITEM, TVGN_CARET, (LPARAM)gDoc->nodes[idx].hItem);
        SendMessageW(hWndTree, TVM_ENSUREVISIBLE, 0, (LPARAM)gDoc->nodes[idx].hItem);
        bSuppressSelect = FALSE;
    }
}

static LRESULT CALLBACK DockProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_SIZE) {
        int w = LOWORD(lParam) - XML_RESIZE_EDGE;
        int h = HIWORD(lParam);
        if (w < 0) w = 0;
        if (hWndTree) MoveWindow(hWndTree, 0, 0, w, h, TRUE);
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        int w;
        GetClientRect(hwnd, &rc);
        w = rc.right - rc.left;
        {
            HBRUSH br = CreateSolidBrush(RGB(238, 241, 245));
            FillRect(hdc, &rc, br);
            DeleteObject(br);
        }
        if (w > XML_RESIZE_EDGE) {
            RECT strip, dot;
            int cx, cy, k;
            HBRUSH br, dotBr;
            HPEN pen;
            HGDIOBJ oldPen;
            strip.left = w - XML_RESIZE_EDGE;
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
            cx = strip.left + XML_RESIZE_EDGE / 2 - 1;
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
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_TIMER) {
        if (wParam == XML_TIMER_ID) UpdateTree();
        return 0;
    }
    if (msg == WM_SETFOCUS) {
        if (hWndTree) SetFocus(hWndTree);
        return 0;
    }
    if (msg == WM_NOTIFY) {
        NMHDR *hdr = (NMHDR *)lParam;
        if (hdr && hdr->hwndFrom == hWndTree && hdr->code == TVN_SELCHANGEDW) {
            if (!bSuppressSelect) {
                NMTREEVIEWW *tv = (NMTREEVIEWW *)lParam;
                if (tv->itemNew.hItem) {
                    TVITEMW item;
                    ZeroMemory(&item, sizeof(item));
                    item.mask = TVIF_PARAM;
                    item.hItem = tv->itemNew.hItem;
                    if (SendMessageW(hWndTree, TVM_GETITEMW, 0, (LPARAM)&item)) {
                        JumpToNode((int)item.lParam);
                    }
                }
            }
            return 0;
        }
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(hwnd, XML_TIMER_ID);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static BOOL CreateDock(void)
{
    WNDCLASSEXW wc;
    DOCK dk;
    INITCOMMONCONTROLSEX icc;
    NONCLIENTMETRICSW ncm;

    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TREEVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DockProc;
    wc.hInstance = hInstanceDLL;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AkelPadXmlTreeDock";
    RegisterClassExW(&wc);

    ZeroMemory(&ncm, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        hFontTree = CreateFontIndirectW(&ncm.lfMessageFont);
    }

    {
        HWND hHost = (HWND)GetPropW(hMainWnd, L"AkelPadSidePanelHost");
        if (hHost) {
            bEmbedded = TRUE;
            hWndDock = CreateWindowExW(0, wc.lpszClassName, L"XML",
                                       WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                       0, 0, XML_DOCK_WIDTH, XML_DOCK_HEIGHT,
                                       hHost, NULL, hInstanceDLL, NULL);
            if (!hWndDock) { bEmbedded = FALSE; return FALSE; }
            hWndTree = CreateWindowExW(0, WC_TREEVIEWW, L"",
                                       WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP |
                                       TVS_HASLINES | TVS_LINESATROOT | TVS_HASBUTTONS |
                                       TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_DISABLEDRAGDROP,
                                       0, 0, XML_DOCK_WIDTH - XML_RESIZE_EDGE, XML_DOCK_HEIGHT,
                                       hWndDock, (HMENU)1, hInstanceDLL, NULL);
            if (hWndTree && hFontTree) SendMessageW(hWndTree, WM_SETFONT, (WPARAM)hFontTree, TRUE);
            bDockShown = TRUE;
            SetTimer(hWndDock, XML_TIMER_ID, 300, NULL);
            return TRUE;
        }
    }

    ZeroMemory(&dk, sizeof(dk));
    dk.dwFlags = 0;
    dk.nSide = DKS_LEFT;
    dk.rcSize.left = 0;
    dk.rcSize.top = 0;
    dk.rcSize.right = XML_DOCK_WIDTH;
    dk.rcSize.bottom = XML_DOCK_HEIGHT;

    lpDock = (DOCK *)SendMessageW(hMainWnd, AKD_DOCK, DK_ADD, (LPARAM)&dk);
    if (!lpDock) return FALSE;

    hWndDock = CreateWindowExW(0, wc.lpszClassName, L"XML",
                               WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                               0, 0, XML_DOCK_WIDTH, XML_DOCK_HEIGHT,
                               hMainWnd, NULL, hInstanceDLL, NULL);
    if (!hWndDock) {
        SendMessageW(hMainWnd, AKD_DOCK, DK_DELETE, (LPARAM)lpDock);
        lpDock = NULL;
        return FALSE;
    }
    if (!lpDock->rcSize.right || !lpDock->rcSize.bottom) {
        lpDock->rcSize.left = 0;
        lpDock->rcSize.top = 0;
        lpDock->rcSize.right = XML_DOCK_WIDTH;
        lpDock->rcSize.bottom = XML_DOCK_HEIGHT;
    }

    hWndTree = CreateWindowExW(0, WC_TREEVIEWW, L"",
                               WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP |
                               TVS_HASLINES | TVS_LINESATROOT | TVS_HASBUTTONS |
                               TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_DISABLEDRAGDROP,
                               0, 0, XML_DOCK_WIDTH - XML_RESIZE_EDGE, XML_DOCK_HEIGHT,
                               hWndDock, (HMENU)1, hInstanceDLL, NULL);
    if (hWndTree && hFontTree) SendMessageW(hWndTree, WM_SETFONT, (WPARAM)hFontTree, TRUE);

    lpDock->hWnd = hWndDock;
    SendMessageW(hMainWnd, AKD_DOCK, DK_SUBCLASS, (LPARAM)lpDock);
    lpDock->dwFlags |= DKF_HIDDEN;
    bDockShown = FALSE;
    SetTimer(hWndDock, XML_TIMER_ID, 300, NULL);
    return TRUE;
}

static void ShowDock(void)
{
    if (bEmbedded) { bDockShown = TRUE; return; }
    if (!lpDock) return;
    if (!bDockShown) {
        SendMessageW(hMainWnd, AKD_DOCK, DK_SHOW, (LPARAM)lpDock);
        bDockShown = TRUE;
        SendMessageW(hMainWnd, AKD_RESIZE, 0, 0);
    }
}

static void HideDock(void)
{
    if (bEmbedded) {
        hLastEdit = NULL;
        hLastParsedEdit = NULL;
        nLastCaretLine = -1;
        nLastCaretCol = -1;
        return;
    }
    if (!lpDock) return;
    if (bDockShown) {
        SendMessageW(hMainWnd, AKD_DOCK, DK_HIDE, (LPARAM)lpDock);
        bDockShown = FALSE;
        SendMessageW(hMainWnd, AKD_RESIZE, 0, 0);
    }
    hLastEdit = NULL;
    hLastParsedEdit = NULL;
    nLastCaretLine = -1;
    nLastCaretCol = -1;
}

static void UpdateTree(void)
{
    HWND hEdit;
    const wchar_t *file;
    BOOL force = FALSE;
    DWORD hash;
    GETTEXTRANGE gtr;
    static const wchar_t emptyText[] = L"";
    const wchar_t *text = emptyText;
    INT_PTR textLen;
    int modified;

    if (!lpDock || !hMainWnd) return;

    if (!bTreeEnabled) {
        if (bDockShown) HideDock();
        hLastEdit = NULL;
        hLastParsedEdit = NULL;
        return;
    }

    hEdit = GetActiveEdit();
    file = (const wchar_t *)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_FILEW, 0);
    if (!hEdit || !file || !is_xml_file(file)) {
        if (bDockShown) HideDock();
        hLastEdit = NULL;
        hLastParsedEdit = NULL;
        return;
    }

    if (!bDockShown) {
        ShowDock();
        force = TRUE;
        nLastCaretLine = -1;
        nLastCaretCol = -1;
    }
    if (hEdit != hLastEdit) {
        hLastEdit = hEdit;
        force = TRUE;
        nLastCaretLine = -1;
        nLastCaretCol = -1;
    }
    if (force) hLastParsedEdit = NULL;

    if (!force && hEdit == hLastParsedEdit) {
        modified = (int)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_MODIFIED, 0);
        if (!modified) {
            SyncSelectionToCaret();
            return;
        }
    }

    ZeroMemory(&gtr, sizeof(gtr));
    gtr.cpMin = 0;
    gtr.cpMax = -1;
    textLen = (INT_PTR)SendMessageW(hMainWnd, AKD_GETTEXTLENGTH, (WPARAM)hEdit, 0);
    if (textLen > 0 && SendMessageW(hMainWnd, AKD_GETTEXTRANGEW, (WPARAM)hEdit, (LPARAM)&gtr) && gtr.pText) {
        text = (const wchar_t *)gtr.pText;
    } else {
        text = emptyText;
    }

    hash = 2166136261u;
    {
        int i;
        int len = (int)wcslen(text);
        for (i = 0; i < len; i++) {
            hash ^= (DWORD)text[i];
            hash *= 16777619u;
        }
        hash ^= (DWORD)(UINT_PTR)hEdit;
    }

    if (!force && hEdit == hLastParsedEdit && hash == dwLastHash) {
        if (gtr.pText) SendMessageW(hMainWnd, AKD_FREETEXT, 0, (LPARAM)gtr.pText);
        SyncSelectionToCaret();
        return;
    }

    if (gDoc) {
        doc_free(gDoc);
        gDoc = NULL;
    }
    gDoc = parse_xml(text);
    if (gtr.pText) SendMessageW(hMainWnd, AKD_FREETEXT, 0, (LPARAM)gtr.pText);

    RebuildTreeView(hWndTree, gDoc);
    dwLastHash = hash;
    hLastParsedEdit = hEdit;
    nLastCaretLine = -1;
    nLastCaretCol = -1;
    SyncSelectionToCaret();
}

static void InitMain(void)
{
    CreateDock();
    bInitMain = TRUE;
    UpdateTree();
}

static void UninitMain(void)
{
    if (gDoc) { doc_free(gDoc); gDoc = NULL; }
    if (hWndDock) KillTimer(hWndDock, XML_TIMER_ID);
    if (lpDock) {
        SendMessageW(hMainWnd, AKD_DOCK, DK_DELETE, (LPARAM)lpDock);
        lpDock = NULL;
    }
    if (hWndDock) {
        DestroyWindow(hWndDock);
        hWndDock = NULL;
    }
    hWndTree = NULL;
    if (hFontTree) { DeleteObject(hFontTree); hFontTree = NULL; }
    bDockShown = FALSE;
    hLastEdit = NULL;
    hLastParsedEdit = NULL;
    nLastCaretLine = -1;
    nLastCaretCol = -1;
    if (hMainWnd) SendMessageW(hMainWnd, AKD_RESIZE, 0, 0);
    bInitMain = FALSE;
}

/* ---------- plugin entry ---------- */

void __declspec(dllexport) DllAkelPadID(PLUGINVERSION *pv)
{
    pv->dwAkelDllVersion = AKELDLL;
    pv->dwExeMinVersion3x = MAKE_IDENTIFIER(-1, -1, -1, -1);
    pv->dwExeMinVersion4x = MAKE_IDENTIFIER(4, 9, 7, 0);
    pv->pPluginName = "XmlTree";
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
        if (nAction == DLLA_XML_TREE_TOGGLE) {
            bTreeEnabled = !bTreeEnabled;
            if (bTreeEnabled) {
                UpdateTree();
            } else {
                HideDock();
            }
        }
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
