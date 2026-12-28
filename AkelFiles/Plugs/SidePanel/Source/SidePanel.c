#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wchar.h>
#include "../../Coder/Source/AkelEdit.h"
#include "../../Coder/Source/AkelDLL.h"

#define SIDEPANEL_PROP L"AkelPadSidePanelHost"
#define SIDEPANEL_NOTIFY L"AkelPadSidePanelNotify"
#define SP_EVENT_YAML 1

#define SP_EDGE 6
#define SP_TABH 28
#define SP_DOCK_WIDTH 390
#define SP_DOCK_HEIGHT 600
#define SP_TIMER 1

#define VIEW_FILES 0
#define VIEW_PREVIEW 1
#define VIEW_XML 2
#define VIEW_YAML 3
#define VIEW_STRUCT 4
#define VIEW_COUNT 5

typedef struct {
    wchar_t path[MAX_PATH];
    int isDir;
} FileNode;

static HINSTANCE hInstanceDLL = NULL;
static HWND hMainWnd = NULL;
static wchar_t gAkelDir[MAX_PATH] = L"";
static BOOL bInitCommon = FALSE, bInitMain = FALSE;
static HWND hWndDock = NULL;
static DOCK *lpDock = NULL;
static BOOL bShown = FALSE, bShownOnce = FALSE;
static HWND hTreeFiles = NULL, hTreeStruct = NULL;
static HWND hPreview = NULL, hXml = NULL, hYaml = NULL;
static HFONT hFontUi = NULL, hFontBold = NULL;
static HIMAGELIST hImg = NULL;
static int nIconFolder = 0, nIconFile = 1, nIconUnlinked = 1;
static int nActiveView = VIEW_FILES;
static UINT gNotifyMsg = 0;

static wchar_t gRoot[MAX_PATH] = L"";
static BOOL gProjectMode = FALSE;
static BOOL bEverShown = FALSE;
static HWND gLastEdit = NULL;
static wchar_t gLastFile[MAX_PATH] = L"";
static FileNode *gFiles = NULL;
static int gNFiles = 0, gCapFiles = 0;
static wchar_t (*gLinks)[MAX_PATH] = NULL;
static int gNLinks = 0, gCapLinks = 0;
static int gHasIndex = 0;

static HWND hStructEdit = NULL;
static DWORD dwStructHash = 0;
static BOOL bStructSuppress = FALSE;

static void UpdateStructure(BOOL force);
static void RefreshFiles(void);
static void OpenProject(void);
static void OpenProjectFolder(const wchar_t *folder);
static void SetActiveView(int view);
static void ShowPanel(BOOL show);
static void UpdateContext(void);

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

static int is_sp(wchar_t c) { return c == L' ' || c == L'\t'; }

static int tail_equals_ci(const wchar_t *path, const wchar_t *suffix)
{
    size_t pl = wcslen(path), sl = wcslen(suffix), i;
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

static int is_md_file(const wchar_t *path)
{
    return tail_equals_ci(path, L".md") || tail_equals_ci(path, L".markdown") ||
           tail_equals_ci(path, L".mdown") || tail_equals_ci(path, L".mkdn");
}

static HWND GetActiveEdit(void)
{
    if (!hMainWnd) return NULL;
    return (HWND)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_WNDEDIT, 0);
}

static void OpenFileInAkel(const wchar_t *path)
{
    OPENDOCUMENTW od;
    ZeroMemory(&od, sizeof(od));
    od.pFile = path;
    od.dwFlags = OD_ADT_BINARYERROR | OD_ADT_REGCODEPAGE;
    SendMessageW(hMainWnd, AKD_OPENDOCUMENTW, (WPARAM)NULL, (LPARAM)&od);
}

static int is_xml_name(const wchar_t *path)
{
    static const wchar_t *exts[] = { L".xml", L".xsl", L".xslt", L".svg", L".xhtml", L".config",
        L".csproj", L".vbproj", L".props", L".targets", L".resx", L".manifest", L".plist",
        L".xsd", L".wsdl", L".rss", L".atom", L".xaml", L".nuspec", NULL };
    int i;
    for (i = 0; exts[i]; i++) if (tail_equals_ci(path, exts[i])) return 1;
    return 0;
}

static void ShowPanel(BOOL show)
{
    if (!lpDock) return;
    if (show) {
        if (lpDock->dwFlags & DKF_HIDDEN) {
            SendMessageW(hMainWnd, AKD_DOCK, DK_SHOW, (LPARAM)lpDock);
            bShown = TRUE;
            SendMessageW(hMainWnd, AKD_RESIZE, 0, 0);
        }
    } else {
        if (!(lpDock->dwFlags & DKF_HIDDEN)) {
            SendMessageW(hMainWnd, AKD_DOCK, DK_HIDE, (LPARAM)lpDock);
            bShown = FALSE;
            SendMessageW(hMainWnd, AKD_RESIZE, 0, 0);
        }
    }
}

static void UpdateContext(void)
{
    HWND hEdit = GetActiveEdit();
    const wchar_t *file;
    wchar_t fileBuf[MAX_PATH] = L"";
    if (!hEdit) {
        if (gLastEdit != NULL) {
            gLastEdit = NULL;
            gLastFile[0] = 0;
            ShowPanel(FALSE);
        }
        return;
    }
    file = (const wchar_t *)SendMessageW(hMainWnd, AKD_GETFRAMEINFO, FI_FILEW, 0);
    if (file && *file) lstrcpynW(fileBuf, file, MAX_PATH);
    if (hEdit == gLastEdit && _wcsicmp(fileBuf, gLastFile) == 0) return;
    gLastEdit = hEdit;
    lstrcpynW(gLastFile, fileBuf, MAX_PATH);

    /* Without an explicit project, the file tree follows the current file's folder. */
    if (!gProjectMode) {
        wchar_t dir[MAX_PATH] = L"";
        if (fileBuf[0]) {
            int i, last = -1;
            for (i = 0; fileBuf[i]; i++) if (fileBuf[i] == L'\\' || fileBuf[i] == L'/') last = i;
            if (last > 0) {
                memcpy(dir, fileBuf, (size_t)last * sizeof(wchar_t));
                dir[last] = 0;
            } else if (last == 0) lstrcpynW(dir, L"\\", MAX_PATH);
        }
        if (_wcsicmp(dir, gRoot) != 0) {
            lstrcpynW(gRoot, dir, MAX_PATH);
            RefreshFiles();
        }
    }

    if (!fileBuf[0] || is_md_file(fileBuf)) {
        ShowPanel(TRUE);
        SetActiveView(VIEW_STRUCT);
    } else if (is_xml_name(fileBuf)) {
        ShowPanel(TRUE);
        SetActiveView(VIEW_XML);
    } else if (tail_equals_ci(fileBuf, L".yaml") || tail_equals_ci(fileBuf, L".yml")) {
        ShowPanel(TRUE);
        SetActiveView(VIEW_YAML);
    } else if (gProjectMode) {
        ShowPanel(TRUE);
    } else {
        ShowPanel(FALSE);
    }
}

static void JumpToLine(HWND hEdit, int line0)
{
    int lineCount;
    AECHARINDEX ci;
    if (!hEdit) return;
    if (line0 < 0) line0 = 0;
    lineCount = (int)SendMessageW(hEdit, AEM_GETLINENUMBER, (WPARAM)AEGL_LINECOUNT, 0);
    if (lineCount <= 0) return;
    if (line0 >= lineCount) line0 = lineCount - 1;
    ZeroMemory(&ci, sizeof(ci));
    if (!SendMessageW(hEdit, AEM_GETLINEINDEX, (WPARAM)line0, (LPARAM)&ci)) return;
    SetFocus(hEdit);
    SendMessageW(hEdit, AEM_EXSETSEL, (WPARAM)&ci, (LPARAM)&ci);
    SendMessageW(hEdit, EM_SCROLLCARET, 0, 0);
}

/* ---------- project / index links ---------- */

static void FreeLinks(void)
{
    free(gLinks); gLinks = NULL; gNLinks = 0; gCapLinks = 0;
}

static void AddLink(const wchar_t *full)
{
    int i;
    for (i = 0; i < gNLinks; i++) {
        if (_wcsicmp(gLinks[i], full) == 0) return;
    }
    if (gNLinks == gCapLinks) {
        int nc = gCapLinks ? gCapLinks * 2 : 32;
        void *nl = realloc(gLinks, (size_t)nc * MAX_PATH * sizeof(wchar_t));
        if (!nl) return;
        gLinks = (wchar_t (*)[MAX_PATH])nl;
        gCapLinks = nc;
    }
    lstrcpynW(gLinks[gNLinks], full, MAX_PATH);
    gNLinks++;
}

static void ParseIndexLinks(const wchar_t *indexPath)
{
    HANDLE hFile;
    DWORD size, read;
    char *buf;
    int wlen;
    wchar_t *wtxt;
    int i;

    hFile = CreateFileW(indexPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return;
    size = GetFileSize(hFile, NULL);
    if (size == 0 || size > 8 * 1024 * 1024) { CloseHandle(hFile); return; }
    buf = (char *)malloc(size + 1);
    if (!buf) { CloseHandle(hFile); return; }
    if (!ReadFile(hFile, buf, size, &read, NULL)) read = 0;
    buf[read] = 0;
    CloseHandle(hFile);
    wlen = MultiByteToWideChar(CP_UTF8, 0, buf, (int)read, NULL, 0);
    if (wlen <= 0) wlen = MultiByteToWideChar(CP_ACP, 0, buf, (int)read, NULL, 0);
    if (wlen <= 0) { free(buf); return; }
    wtxt = (wchar_t *)malloc((size_t)(wlen + 1) * sizeof(wchar_t));
    if (!wtxt) { free(buf); return; }
    if (MultiByteToWideChar(CP_UTF8, 0, buf, (int)read, wtxt, wlen) <= 0)
        MultiByteToWideChar(CP_ACP, 0, buf, (int)read, wtxt, wlen);
    wtxt[wlen] = 0;
    free(buf);

    for (i = 0; i < wlen - 1; i++) {
        if (wtxt[i] == L']' && wtxt[i + 1] == L'(') {
            wchar_t dest[MAX_PATH], decoded[MAX_PATH], full[MAX_PATH];
            int j = i + 2, k = 0;
            while (j < wlen && is_sp(wtxt[j])) j++;
            if (j < wlen && wtxt[j] == L'<') {
                j++;
                while (j < wlen && wtxt[j] != L'>' && wtxt[j] != L'\r' && wtxt[j] != L'\n' && k < MAX_PATH - 1)
                    dest[k++] = wtxt[j++];
            } else {
                while (j < wlen && !is_sp(wtxt[j]) && wtxt[j] != L')' && wtxt[j] != L'\r' && wtxt[j] != L'\n' && k < MAX_PATH - 1)
                    dest[k++] = wtxt[j++];
            }
            dest[k] = 0;
            /* strip anchor */
            {
                wchar_t *hash = wcschr(dest, L'#');
                if (hash) *hash = 0;
            }
            if (dest[0] && !(dest[0] == L'/' || (dest[0] && dest[1] == L':'))) {
                /* simple %20 decode */
                int a = 0, b = 0;
                while (dest[a] && b < MAX_PATH - 1) {
                    if (dest[a] == L'%' && dest[a + 1] == L'2' && dest[a + 2] == L'0') { decoded[b++] = L' '; a += 3; }
                    else decoded[b++] = dest[a++];
                }
                decoded[b] = 0;
                wsprintfW(full, L"%s\\%s", gRoot, decoded);
                {
                    wchar_t canon[MAX_PATH];
                    if (GetFullPathNameW(full, MAX_PATH, canon, NULL)) {
                        AddLink(canon);
                    } else AddLink(full);
                }
            }
        }
    }
    free(wtxt);
}

/* ---------- file tree ---------- */

static int AddFileNode(const wchar_t *path, int isDir)
{
    if (gNFiles == gCapFiles) {
        int nc = gCapFiles ? gCapFiles * 2 : 128;
        FileNode *nn = (FileNode *)realloc(gFiles, (size_t)nc * sizeof(FileNode));
        if (!nn) return -1;
        gFiles = nn;
        gCapFiles = nc;
    }
    lstrcpynW(gFiles[gNFiles].path, path, MAX_PATH);
    gFiles[gNFiles].isDir = isDir;
    return gNFiles++;
}

typedef struct {
    wchar_t name[MAX_PATH];
    int isDir;
} DirEntry;

static int dir_entry_cmp(const void *a, const void *b)
{
    const DirEntry *da = (const DirEntry *)a, *db = (const DirEntry *)b;
    if (da->isDir != db->isDir) return db->isDir - da->isDir;
    return _wcsicmp(da->name, db->name);
}

static BOOL IsRootIndex(const wchar_t *path)
{
    int rl = (int)wcslen(gRoot);
    if (_wcsnicmp(path, gRoot, rl) != 0) return FALSE;
    if (path[rl] != L'\\') return FALSE;
    return _wcsicmp(path + rl + 1, L"INDEX.md") == 0;
}

static void InsertDirRec(HWND hTree, HTREEITEM parentItem, const wchar_t *dir, int depth)
{
    wchar_t mask[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE hFind;
    DirEntry *entries = NULL;
    int n = 0, cap = 0, i;

    if (depth > 16) return;
    wsprintfW(mask, L"%s\\*", dir);
    hFind = FindFirstFileW(mask, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.') continue;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !is_md_file(fd.cFileName)) continue;
        if (n == cap) {
            int nc = cap ? cap * 2 : 32;
            DirEntry *ne = (DirEntry *)realloc(entries, (size_t)nc * sizeof(DirEntry));
            if (!ne) break;
            entries = ne; cap = nc;
        }
        lstrcpynW(entries[n].name, fd.cFileName, MAX_PATH);
        entries[n].isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        n++;
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
    if (n > 1) qsort(entries, (size_t)n, sizeof(DirEntry), dir_entry_cmp);

    for (i = 0; i < n; i++) {
        wchar_t full[MAX_PATH];
        TVINSERTSTRUCTW tvis;
        HTREEITEM hItem;
        int nodeIdx, icon;
        wsprintfW(full, L"%s\\%s", dir, entries[i].name);
        nodeIdx = AddFileNode(full, entries[i].isDir);
        if (nodeIdx < 0) continue;
        icon = entries[i].isDir ? nIconFolder : nIconFile;
        if (!entries[i].isDir && gHasIndex && !IsRootIndex(full)) {
            int linked = 0, j;
            for (j = 0; j < gNLinks; j++) {
                if (_wcsicmp(gLinks[j], full) == 0) { linked = 1; break; }
            }
            if (!linked) icon = nIconUnlinked;
        }
        ZeroMemory(&tvis, sizeof(tvis));
        tvis.hParent = parentItem;
        tvis.hInsertAfter = TVI_LAST;
        tvis.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
        tvis.item.pszText = entries[i].name;
        tvis.item.lParam = nodeIdx;
        tvis.item.iImage = icon;
        tvis.item.iSelectedImage = icon;
        hItem = (HTREEITEM)SendMessageW(hTree, TVM_INSERTITEMW, 0, (LPARAM)&tvis);
        if (hItem && entries[i].isDir && depth < 8) {
            InsertDirRec(hTree, hItem, full, depth + 1);
        }
    }
    free(entries);
}

static void RefreshFiles(void)
{
    HTREEITEM rootItem;
    wchar_t index[MAX_PATH];
    wchar_t rootName[MAX_PATH];

    if (!hTreeFiles) return;
    bStructSuppress = TRUE;
    SendMessageW(hTreeFiles, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    free(gFiles); gFiles = NULL; gNFiles = 0; gCapFiles = 0;
    FreeLinks();
    gHasIndex = 0;
    if (!gRoot[0]) {
        TVINSERTSTRUCTW tvis;
        ZeroMemory(&tvis, sizeof(tvis));
        tvis.hParent = TVI_ROOT;
        tvis.hInsertAfter = TVI_LAST;
        tvis.item.mask = TVIF_TEXT | TVIF_PARAM;
        tvis.item.pszText = L"Проект не открыт — Файл → Открыть проект…";
        tvis.item.lParam = -1;
        SendMessageW(hTreeFiles, TVM_INSERTITEMW, 0, (LPARAM)&tvis);
        bStructSuppress = FALSE;
        return;
    }
    wsprintfW(index, L"%s\\INDEX.md", gRoot);
    if (gProjectMode && GetFileAttributesW(index) != INVALID_FILE_ATTRIBUTES) {
        gHasIndex = 1;
        ParseIndexLinks(index);
    }
    lstrcpynW(rootName, gRoot, MAX_PATH);
    {
        TVINSERTSTRUCTW tvis;
        ZeroMemory(&tvis, sizeof(tvis));
        tvis.hParent = TVI_ROOT;
        tvis.hInsertAfter = TVI_LAST;
        tvis.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
        tvis.item.pszText = rootName;
        tvis.item.lParam = -1;
        tvis.item.iImage = nIconFolder;
        tvis.item.iSelectedImage = nIconFolder;
        rootItem = (HTREEITEM)SendMessageW(hTreeFiles, TVM_INSERTITEMW, 0, (LPARAM)&tvis);
    }
    InsertDirRec(hTreeFiles, rootItem, gRoot, 1);
    if (rootItem) SendMessageW(hTreeFiles, TVM_EXPAND, TVE_EXPAND, (LPARAM)rootItem);
    bStructSuppress = FALSE;
}

static void OpenFavoritePath(const wchar_t *path)
{
    PLUGINCALLSENDW pcs;
    INT_PTR params[4];
    params[0] = (INT_PTR)(4 * sizeof(INT_PTR));
    params[1] = 2;
    params[2] = 2;
    params[3] = (INT_PTR)path;
    ZeroMemory(&pcs, sizeof(pcs));
    pcs.pFunction = L"ContextMenu::Main";
    pcs.lParam = (LPARAM)params;
    SendMessageW(hMainWnd, AKD_DLLCALLW, 0, (LPARAM)&pcs);
}

static void FilesTreeContextMenu(HWND hwnd, int x, int y)
{
    HMENU hMenu = CreatePopupMenu();
    POINT pt;
    int cmd;
    FileNode *sel = NULL;
    if (!hMenu) return;
    {
        HTREEITEM item = (HTREEITEM)SendMessageW(hTreeFiles, TVM_GETNEXTITEM, TVGN_CARET, 0);
        if (item) {
            TVITEMW tvi;
            ZeroMemory(&tvi, sizeof(tvi));
            tvi.mask = TVIF_PARAM;
            tvi.hItem = item;
            if (SendMessageW(hTreeFiles, TVM_GETITEMW, 0, (LPARAM)&tvi) && tvi.lParam >= 0 && tvi.lParam < gNFiles)
                sel = &gFiles[tvi.lParam];
        }
    }
    if (sel && sel->isDir) {
        AppendMenuW(hMenu, MF_STRING, 4, L"Открыть как проект");
        AppendMenuW(hMenu, MF_STRING, 5, L"Добавить в избранное");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    } else if (sel) {
        AppendMenuW(hMenu, MF_STRING, 6, L"Открыть");
        AppendMenuW(hMenu, MF_STRING, 5, L"Добавить в избранное");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(hMenu, MF_STRING, 1, L"Обновить");
    if (gRoot[0]) {
        AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(hMenu, MF_STRING, 2, L"Открыть папку в Проводнике");
    }
    GetCursorPos(&pt);
    cmd = (int)TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hWndDock, NULL);
    DestroyMenu(hMenu);
    if (cmd == 1) RefreshFiles();
    else if (cmd == 2 && gRoot[0]) ShellExecuteW(hMainWnd, L"open", gRoot, NULL, NULL, SW_SHOWNORMAL);
    else if (cmd == 4 && sel && sel->isDir) OpenProjectFolder(sel->path);
    else if (cmd == 5 && sel) OpenFavoritePath(sel->path);
    else if (cmd == 6 && sel && !sel->isDir) OpenFileInAkel(sel->path);
}

/* ---------- structure (CodeFold stack) ---------- */

static void GetLinePreview(HWND hEdit, int line0, wchar_t *out, int outMax)
{
    wchar_t buf[512];
    int n, i, o = 0, sp = 0;
    if (!hEdit || outMax < 4) return;
    out[0] = 0;
    *(WORD *)buf = 510;
    n = (int)SendMessageW(hEdit, EM_GETLINEW, (WPARAM)line0, (LPARAM)buf);
    if (n < 0) n = 0;
    if (n > 510) n = 510;
    while (n > 0 && (buf[n - 1] == L'\r' || buf[n - 1] == L'\n')) n--;
    for (i = 0; i < n && o < outMax - 4; i++) {
        wchar_t c = buf[i];
        if (c == L'\t' || c == L' ' || c == L'\r' || c == L'\n') {
            if (o > 0 && !sp) { out[o++] = L' '; sp = 1; }
        } else { out[o++] = c; sp = 0; }
    }
    while (o > 0 && out[o - 1] == L' ') o--;
    if (o > 60) { o = 60; out[o++] = 0x2026; }
    out[o] = 0;
}

static void InsertFoldRec(HWND hTree, AEFOLD *fold, HTREEITEM parent, int depth)
{
    AEFOLD *f;
    if (depth > 64) return;
    for (f = fold; f; f = f->next) {
        int line0 = (f->lpMinPoint && f->lpMinPoint->ciPoint.lpLine) ? f->lpMinPoint->ciPoint.nLine : -1;
        if (line0 < 0) continue;
        {
            wchar_t text[120];
            TVINSERTSTRUCTW tvis;
            HTREEITEM item;
            GetLinePreview(hStructEdit, line0, text, 120);
            if (!text[0]) lstrcpynW(text, L"…", 120);
            ZeroMemory(&tvis, sizeof(tvis));
            tvis.hParent = parent;
            tvis.hInsertAfter = TVI_LAST;
            tvis.item.mask = TVIF_TEXT | TVIF_PARAM;
            tvis.item.pszText = text;
            tvis.item.lParam = (LPARAM)(line0 + 1);
            item = (HTREEITEM)SendMessageW(hTree, TVM_INSERTITEMW, 0, (LPARAM)&tvis);
            if (item) {
                InsertFoldRec(hTree, f->firstChild, item, depth + 1);
                SendMessageW(hTree, TVM_EXPAND, TVE_EXPAND, (LPARAM)item);
            }
        }
    }
}

static void UpdateStructure(BOOL force)
{
    HWND hEdit;
    DWORD hash = 2166136261u;
    HSTACK *stack;
    if (!hTreeStruct) return;
    hEdit = GetActiveEdit();
    if (!hEdit) {
        if (force || hStructEdit) {
            bStructSuppress = TRUE;
            SendMessageW(hTreeStruct, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
            bStructSuppress = FALSE;
            hStructEdit = NULL;
        }
        return;
    }
    {
        GETTEXTRANGE gtr;
        ZeroMemory(&gtr, sizeof(gtr));
        gtr.cpMin = 0; gtr.cpMax = -1;
        if (SendMessageW(hMainWnd, AKD_GETTEXTRANGEW, (WPARAM)hEdit, (LPARAM)&gtr) && gtr.pText) {
            const wchar_t *text = (const wchar_t *)gtr.pText;
            int i, len = (int)wcslen(text);
            for (i = 0; i < len; i++) { hash ^= (DWORD)text[i]; hash *= 16777619u; }
            SendMessageW(hMainWnd, AKD_FREETEXT, 0, (LPARAM)gtr.pText);
        }
    }
    hash ^= (DWORD)(UINT_PTR)hEdit;
    if (!force && hEdit == hStructEdit && hash == dwStructHash) return;
    hStructEdit = hEdit;
    dwStructHash = hash;
    bStructSuppress = TRUE;
    SendMessageW(hTreeStruct, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    stack = (HSTACK *)SendMessageW(hEdit, AEM_GETFOLDSTACK, 0, 0);
    if (stack && stack->first) {
        InsertFoldRec(hTreeStruct, (AEFOLD *)stack->first, TVI_ROOT, 0);
    }
    bStructSuppress = FALSE;
}

/* ---------- project creation ---------- */

static void CreateIndexMd(const wchar_t *folder)
{
    wchar_t path[MAX_PATH], heading[512], content[1200];
    const wchar_t *name = wcsrchr(folder, L'\\');
    char utf8[2400];
    int len, bytes;
    HANDLE hFile;
    DWORD written;

    name = name ? name + 1 : folder;
    wsprintfW(path, L"%s\\INDEX.md", folder);
    wsprintfW(heading, L"# %s\r\n\r\n", name);
    lstrcpynW(content, heading, 1200);
    len = (int)wcslen(content);
    bytes = WideCharToMultiByte(CP_UTF8, 0, content, len, utf8, sizeof(utf8), NULL, NULL);
    hFile = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE) {
        if (bytes > 0) WriteFile(hFile, utf8, (DWORD)bytes, &written, NULL);
        CloseHandle(hFile);
    }
    OpenFileInAkel(path);
    {
        HWND hEdit = GetActiveEdit();
        if (hEdit) JumpToLine(hEdit, 2); /* 3rd line, 0-based line 2 */
    }
    RefreshFiles();
}

static void OpenProjectFolder(const wchar_t *folder)
{
    wchar_t index[MAX_PATH];
    if (!folder || !*folder) return;
    lstrcpynW(gRoot, folder, MAX_PATH);
    {
        int l = (int)wcslen(gRoot);
        while (l > 3 && (gRoot[l - 1] == L'\\' || gRoot[l - 1] == L'/')) gRoot[--l] = 0;
    }
    gProjectMode = TRUE;
    ShowPanel(TRUE);
    RefreshFiles();
    SetActiveView(VIEW_FILES);
    wsprintfW(index, L"%s\\INDEX.md", gRoot);
    if (GetFileAttributesW(index) != INVALID_FILE_ATTRIBUTES) {
        OpenFileInAkel(index);
    } else {
        if (MessageBoxW(hMainWnd, L"В папке проекта нет INDEX.md.\nСоздать его?", L"Открыть проект",
                        MB_YESNO | MB_ICONQUESTION) == IDYES) {
            CreateIndexMd(gRoot);
        }
    }
}

static void OpenProject(void)
{
    BROWSEINFOW bi;
    PIDLIST_ABSOLUTE pidl;
    wchar_t folder[MAX_PATH] = L"";
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = hMainWnd;
    bi.lpszTitle = L"Выберите папку проекта";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    if (SHGetPathFromIDListW(pidl, folder)) OpenProjectFolder(folder);
    CoTaskMemFree(pidl);
}

/* ---------- UI ---------- */

static void EnsureEmbedded(void)
{
    if (!hWndDock) return;
    if (!hPreview) hPreview = FindWindowExW(hWndDock, NULL, L"AkelPadMdPreviewDock", NULL);
    if (!hXml) hXml = FindWindowExW(hWndDock, NULL, L"AkelPadXmlTreeDock", NULL);
    if (!hYaml) hYaml = FindWindowExW(hWndDock, NULL, L"AkelPadYamlCheckDock", NULL);
}

static void LayoutContent(void)
{
    RECT rc;
    int x, y, w, h;
    HWND views[VIEW_COUNT];
    int i;
    EnsureEmbedded();
    if (!hWndDock) return;
    GetClientRect(hWndDock, &rc);
    x = SP_EDGE; y = 0;
    w = rc.right - SP_EDGE; if (w < 0) w = 0;
    h = rc.bottom - SP_TABH; if (h < 0) h = 0;
    views[VIEW_FILES] = hTreeFiles;
    views[VIEW_PREVIEW] = hPreview;
    views[VIEW_XML] = hXml;
    views[VIEW_YAML] = hYaml;
    views[VIEW_STRUCT] = hTreeStruct;
    for (i = 0; i < VIEW_COUNT; i++) {
        if (!views[i]) continue;
        MoveWindow(views[i], x, y, w, h, FALSE);
        if (i == nActiveView) {
            ShowWindow(views[i], SW_SHOW);
            SetWindowPos(views[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            InvalidateRect(views[i], NULL, TRUE);
        } else {
            ShowWindow(views[i], SW_HIDE);
        }
    }
    RedrawWindow(hWndDock, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_ERASE);
}

static void SetActiveView(int view)
{
    if (view < 0 || view >= VIEW_COUNT) return;
    nActiveView = view;
    LayoutContent();
    if (view == VIEW_STRUCT) UpdateStructure(TRUE);
}

static int TabAtPoint(int x, int y, RECT *rcDock)
{
    int contentW = rcDock->right - rcDock->left - SP_EDGE;
    int tw, idx;
    (void)y;
    if (contentW <= 0) return -1;
    tw = contentW / VIEW_COUNT;
    if (x < SP_EDGE || x >= SP_EDGE + tw * VIEW_COUNT) return -1;
    idx = (x - SP_EDGE) / tw;
    return (idx >= 0 && idx < VIEW_COUNT) ? idx : -1;
}

static LRESULT CALLBACK DockProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_SIZE) { LayoutContent(); return 0; }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        int w, h;
        HBRUSH br;
        HPEN pen;
        HGDIOBJ oldPen, oldFont;
        static const wchar_t *names[VIEW_COUNT] = { L"Файлы", L"Просмотр", L"XML", L"YAML", L"Структура" };
        int usable, x0, i;
        GetClientRect(hwnd, &rc);
        w = rc.right - rc.left; h = rc.bottom - rc.top;
        br = CreateSolidBrush(RGB(246, 248, 250));
        FillRect(hdc, &rc, br);
        DeleteObject(br);
        /* left resize strip */
        if (w > SP_EDGE) {
            RECT strip = { 0, 0, SP_EDGE, h };
            br = CreateSolidBrush(RGB(238, 241, 245));
            FillRect(hdc, &strip, br);
            DeleteObject(br);
            pen = CreatePen(PS_SOLID, 1, RGB(203, 209, 217));
            oldPen = SelectObject(hdc, pen);
            MoveToEx(hdc, SP_EDGE - 1, 0, NULL); LineTo(hdc, SP_EDGE - 1, h);
            SelectObject(hdc, oldPen); DeleteObject(pen);
        }
        /* tab bar background */
        {
            RECT tr = { SP_EDGE, h - SP_TABH, w, h };
            br = CreateSolidBrush(RGB(238, 242, 247));
            FillRect(hdc, &tr, br);
            DeleteObject(br);
            pen = CreatePen(PS_SOLID, 1, RGB(203, 209, 217));
            oldPen = SelectObject(hdc, pen);
            MoveToEx(hdc, SP_EDGE, h - SP_TABH, NULL); LineTo(hdc, w, h - SP_TABH);
            SelectObject(hdc, oldPen); DeleteObject(pen);
        }
        /* tab labels */
        usable = w - SP_EDGE;
        if (usable < 0) usable = 0;
        x0 = SP_EDGE;
        {
            int tw = usable / VIEW_COUNT;
            SetBkMode(hdc, TRANSPARENT);
            for (i = 0; i < VIEW_COUNT; i++) {
                RECT tr = { x0, h - SP_TABH + 2, x0 + tw, h - 3 };
                if (i == nActiveView) {
                    HBRUSH ab = CreateSolidBrush(RGB(255, 255, 255));
                    FillRect(hdc, &tr, ab);
                    DeleteObject(ab);
                    pen = CreatePen(PS_SOLID, 2, RGB(5, 80, 174));
                    oldPen = SelectObject(hdc, pen);
                    MoveToEx(hdc, x0, h - SP_TABH + 1, NULL); LineTo(hdc, x0 + tw, h - SP_TABH + 1);
                    SelectObject(hdc, oldPen); DeleteObject(pen);
                }
                oldFont = SelectObject(hdc, i == nActiveView ? hFontBold : hFontUi);
                SetTextColor(hdc, i == nActiveView ? RGB(5, 80, 174) : RGB(60, 70, 82));
                DrawTextW(hdc, names[i], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(hdc, oldFont);
                x0 += tw;
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_TIMER) {
        EnsureEmbedded();
        if (!bEverShown && lpDock) {
            bEverShown = TRUE;
            UpdateContext();
            LayoutContent();
        } else {
            UpdateContext();
        }
        if (nActiveView == VIEW_STRUCT) UpdateStructure(FALSE);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        RECT rc;
        int x = (int)(short)LOWORD(lParam), y = (int)(short)HIWORD(lParam);
        GetClientRect(hwnd, &rc);
        if (y >= rc.bottom - SP_TABH) {
            int tab = TabAtPoint(x, y, &rc);
            if (tab >= 0) SetActiveView(tab);
        }
        return 0;
    }
    if (msg == gNotifyMsg && gNotifyMsg) {
        if (wParam == SP_EVENT_YAML) SetActiveView(VIEW_YAML);
        return 0;
    }
    if (msg == WM_NOTIFY) {
        NMHDR *hdr = (NMHDR *)lParam;
        if (hdr && hdr->hwndFrom == hTreeFiles) {
            if (hdr->code == NM_DBLCLK || (hdr->code == TVN_KEYDOWN && ((NMTVKEYDOWN *)lParam)->wVKey == VK_RETURN)) {
                HTREEITEM item = (HTREEITEM)SendMessageW(hTreeFiles, TVM_GETNEXTITEM, TVGN_CARET, 0);
                if (item) {
                    TVITEMW tvi;
                    ZeroMemory(&tvi, sizeof(tvi));
                    tvi.mask = TVIF_PARAM;
                    tvi.hItem = item;
                    if (SendMessageW(hTreeFiles, TVM_GETITEMW, 0, (LPARAM)&tvi) && tvi.lParam >= 0 && tvi.lParam < gNFiles) {
                        FileNode *fn = &gFiles[tvi.lParam];
                        if (fn->isDir) {
                            UINT st = (UINT)SendMessageW(hTreeFiles, TVM_GETITEMSTATE, (WPARAM)item, TVIS_EXPANDED);
                            SendMessageW(hTreeFiles, TVM_EXPAND, (st & TVIS_EXPANDED) ? TVE_COLLAPSE : TVE_EXPAND, (LPARAM)item);
                        } else OpenFileInAkel(fn->path);
                    }
                }
                return 0;
            }
            if (hdr->code == TVN_KEYDOWN && ((NMTVKEYDOWN *)lParam)->wVKey == VK_F5) {
                RefreshFiles();
                return 0;
            }
        }
        if (hdr && hdr->hwndFrom == hTreeStruct) {
            if (hdr->code == TVN_SELCHANGEDW && !bStructSuppress) {
                NMTREEVIEWW *tv = (NMTREEVIEWW *)lParam;
                if (tv->itemNew.hItem) {
                    TVITEMW tvi;
                    ZeroMemory(&tvi, sizeof(tvi));
                    tvi.mask = TVIF_PARAM;
                    tvi.hItem = tv->itemNew.hItem;
                    if (SendMessageW(hTreeStruct, TVM_GETITEMW, 0, (LPARAM)&tvi) && tvi.lParam > 0) {
                        JumpToLine(GetActiveEdit(), (int)tvi.lParam - 1);
                    }
                }
            }
            return 0;
        }
        return 0;
    }
    if (msg == WM_CONTEXTMENU && (HWND)wParam == hTreeFiles) {
        FilesTreeContextMenu(hwnd, (int)(short)LOWORD(lParam), (int)(short)HIWORD(lParam));
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(hwnd, SP_TIMER);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static BOOL CreateUi(void)
{
    WNDCLASSEXW wc;
    DOCK dk;
    INITCOMMONCONTROLSEX icc;
    NONCLIENTMETRICSW ncm;
    RECT rcDummy = {0, 0, 16, 16};

    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DockProc;
    wc.hInstance = hInstanceDLL;
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AkelPadSidePanelDock";
    RegisterClassExW(&wc);

    ZeroMemory(&ncm, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        hFontUi = CreateFontIndirectW(&ncm.lfMessageFont);
        ncm.lfMessageFont.lfWeight = FW_SEMIBOLD;
        hFontBold = CreateFontIndirectW(&ncm.lfMessageFont);
    }

    hImg = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 4, 1);
    if (hImg) {
        HICON hi;
        wchar_t path[MAX_PATH];
        SHFILEINFOW sfi;
        ZeroMemory(&sfi, sizeof(sfi));
        if (SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) && sfi.hIcon) {
            nIconFolder = ImageList_AddIcon(hImg, sfi.hIcon);
            DestroyIcon(sfi.hIcon);
        }
        ZeroMemory(&sfi, sizeof(sfi));
        if (SHGetFileInfoW(L"file.md", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) && sfi.hIcon) {
            nIconFile = ImageList_AddIcon(hImg, sfi.hIcon);
            DestroyIcon(sfi.hIcon);
        } else nIconFile = nIconFolder;
        nIconUnlinked = nIconFile;
        wsprintfW(path, L"%s\\AkelFiles\\ICO\\Tools\\unlinked.ico", gAkelDir);
        if ((hi = (HICON)LoadImageW(NULL, path, IMAGE_ICON, 16, 16, LR_LOADFROMFILE))) {
            nIconUnlinked = ImageList_AddIcon(hImg, hi);
            DestroyIcon(hi);
        }
    }

    ZeroMemory(&dk, sizeof(dk));
    dk.dwFlags = 0;
    dk.nSide = DKS_RIGHT;
    dk.rcSize.left = 0; dk.rcSize.top = 0;
    dk.rcSize.right = SP_DOCK_WIDTH; dk.rcSize.bottom = SP_DOCK_HEIGHT;
    lpDock = (DOCK *)SendMessageW(hMainWnd, AKD_DOCK, DK_ADD, (LPARAM)&dk);
    if (!lpDock) return FALSE;

    hWndDock = CreateWindowExW(0, wc.lpszClassName, L"Панель",
                               WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                               0, 0, SP_DOCK_WIDTH, SP_DOCK_HEIGHT,
                               hMainWnd, NULL, hInstanceDLL, NULL);
    if (!hWndDock) { SendMessageW(hMainWnd, AKD_DOCK, DK_DELETE, (LPARAM)lpDock); lpDock = NULL; return FALSE; }
    if (!lpDock->rcSize.right || !lpDock->rcSize.bottom) {
        lpDock->rcSize.left = 0; lpDock->rcSize.top = 0;
        lpDock->rcSize.right = SP_DOCK_WIDTH; lpDock->rcSize.bottom = SP_DOCK_HEIGHT;
    }
    lpDock->hWnd = hWndDock;
    SendMessageW(hMainWnd, AKD_DOCK, DK_SUBCLASS, (LPARAM)lpDock);
    lpDock->dwFlags |= DKF_HIDDEN;

    SetPropW(hMainWnd, SIDEPANEL_PROP, (HANDLE)hWndDock);

    hTreeFiles = CreateWindowExW(0, WC_TREEVIEWW, L"",
                                 WS_CHILD | WS_BORDER | TVS_HASLINES | TVS_LINESATROOT | TVS_HASBUTTONS |
                                 TVS_SHOWSELALWAYS | TVS_FULLROWSELECT,
                                 0, 0, SP_DOCK_WIDTH - SP_EDGE, SP_DOCK_HEIGHT - SP_TABH,
                                 hWndDock, (HMENU)101, hInstanceDLL, NULL);
    hTreeStruct = CreateWindowExW(0, WC_TREEVIEWW, L"",
                                  WS_CHILD | WS_BORDER | TVS_HASLINES | TVS_LINESATROOT | TVS_HASBUTTONS |
                                  TVS_SHOWSELALWAYS | TVS_FULLROWSELECT,
                                  0, 0, SP_DOCK_WIDTH - SP_EDGE, SP_DOCK_HEIGHT - SP_TABH,
                                  hWndDock, (HMENU)102, hInstanceDLL, NULL);
    if (hTreeFiles) {
        if (hFontUi) SendMessageW(hTreeFiles, WM_SETFONT, (WPARAM)hFontUi, TRUE);
        if (hImg) SendMessageW(hTreeFiles, TVM_SETIMAGELIST, (WPARAM)TVSIL_NORMAL, (LPARAM)hImg);
    }
    if (hTreeStruct) {
        if (hFontUi) SendMessageW(hTreeStruct, WM_SETFONT, (WPARAM)hFontUi, TRUE);
        if (hImg) SendMessageW(hTreeStruct, TVM_SETIMAGELIST, (WPARAM)TVSIL_NORMAL, (LPARAM)hImg);
    }
    SetTimer(hWndDock, SP_TIMER, 350, NULL);
    RefreshFiles();
    EnsureEmbedded();
    LayoutContent();
    (void)rcDummy;
    return TRUE;
}

static void DestroyUi(void)
{
    if (hWndDock) {
        RemovePropW(hMainWnd, SIDEPANEL_PROP);
        if (lpDock) { SendMessageW(hMainWnd, AKD_DOCK, DK_DELETE, (LPARAM)lpDock); lpDock = NULL; }
        DestroyWindow(hWndDock);
        hWndDock = NULL;
    }
    hTreeFiles = NULL; hTreeStruct = NULL; hPreview = NULL; hXml = NULL; hYaml = NULL;
    if (hImg) { ImageList_Destroy(hImg); hImg = NULL; }
    if (hFontUi) { DeleteObject(hFontUi); hFontUi = NULL; }
    if (hFontBold) { DeleteObject(hFontBold); hFontBold = NULL; }
    free(gFiles); gFiles = NULL; gNFiles = gCapFiles = 0;
    FreeLinks();
    if (hMainWnd) SendMessageW(hMainWnd, AKD_RESIZE, 0, 0);
    bShown = FALSE; bShownOnce = FALSE;
}

static void CallCheckYaml(void)
{
    PLUGINCALLSENDW pcs;
    INT_PTR params[2];
    params[0] = (INT_PTR)(2 * sizeof(INT_PTR));
    params[1] = 1;
    ZeroMemory(&pcs, sizeof(pcs));
    pcs.pFunction = L"YamlCheck::Main";
    pcs.lParam = (LPARAM)params;
    SendMessageW(hMainWnd, AKD_DLLCALLW, 0, (LPARAM)&pcs);
    SetActiveView(VIEW_YAML);
}

void __declspec(dllexport) DllAkelPadID(PLUGINVERSION *pv)
{
    pv->dwAkelDllVersion = AKELDLL;
    pv->dwExeMinVersion3x = MAKE_IDENTIFIER(-1, -1, -1, -1);
    pv->dwExeMinVersion4x = MAKE_IDENTIFIER(4, 9, 7, 0);
    pv->pPluginName = "SidePanel";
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
        if (pd->wszAkelDir) lstrcpynW(gAkelDir, pd->wszAkelDir, MAX_PATH);
        gNotifyMsg = RegisterWindowMessageW(SIDEPANEL_NOTIFY);
    }
    if (pd->lParam) {
        INT_PTR action = IsExtCallParamValid(pd->lParam, 1) ? GetExtCallParam(pd->lParam, 1) : 0;
        if (!bInitMain) { CreateUi(); bInitMain = TRUE; }
        if (action == 1) OpenProject();
        else if (action == 2) { ShowPanel(TRUE); SetActiveView(VIEW_FILES); }
        else if (action == 3) {
            if (lpDock && (lpDock->dwFlags & DKF_HIDDEN)) ShowPanel(TRUE);
            else ShowPanel(FALSE);
        }
        else if (action == 4) { ShowPanel(TRUE); SetActiveView(VIEW_XML); }
        else if (action == 5) { ShowPanel(TRUE); CallCheckYaml(); }
        else if (action == 6) { ShowPanel(TRUE); SetActiveView(VIEW_STRUCT); }
        else if (action == 7) {
            const wchar_t *path = NULL;
            if (IsExtCallParamValid(pd->lParam, 2)) path = (const wchar_t *)GetExtCallParam(pd->lParam, 2);
            if (path) OpenProjectFolder(path);
        }
        pd->nUnload = UD_NONUNLOAD_UNCHANGE;
        return;
    }
    if (bInitMain) {
        DestroyUi();
        bInitMain = FALSE;
    } else {
        CreateUi();
        bInitMain = TRUE;
        pd->nUnload = UD_NONUNLOAD_ACTIVE;
    }
}
