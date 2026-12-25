/* Minimal safe Markdown -> HTML renderer (wide chars, UTF-16).
   Supports: headings, paragraphs, bold/italic/strike, inline code, fenced code,
   blockquotes, unordered/ordered lists (with task checkboxes), links, images, hr. */
#include "MdRender.h"
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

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
        else buf_putc(b, c);
    }
}

static int starts_with_ci(const wchar_t *s, int n, const wchar_t *prefix)
{
    int pl = (int)wcslen(prefix);
    int i;
    if (n < pl) return 0;
    for (i = 0; i < pl; i++) {
        if (towlower(s[i]) != towlower(prefix[i])) return 0;
    }
    return 1;
}

static void trim_range(const wchar_t *s, int n, const wchar_t **out, int *outlen)
{
    int a = 0, b = n;
    while (a < b && (s[a] == L' ' || s[a] == L'\t')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t')) b--;
    *out = s + a;
    *outlen = b - a;
}

typedef struct {
    const wchar_t *s;
    int len;
} Line;

static Line *split_lines(const wchar_t *src, int len, int *count)
{
    int cap = 16, n = 0;
    Line *lines = (Line *)malloc((size_t)cap * sizeof(Line));
    int i = 0;
    if (!lines) { *count = 0; return NULL; }
    while (i < len) {
        int start = i;
        while (i < len && src[i] != L'\r' && src[i] != L'\n') i++;
        if (n == cap) {
            Line *nl;
            cap *= 2;
            nl = (Line *)realloc(lines, (size_t)cap * sizeof(Line));
            if (!nl) break;
            lines = nl;
        }
        lines[n].s = src + start;
        lines[n].len = i - start;
        n++;
        if (i < len) {
            if (src[i] == L'\r') {
                i++;
                if (i < len && src[i] == L'\n') i++;
            } else if (src[i] == L'\n') {
                i++;
            }
        }
    }
    *count = n;
    return lines;
}

static int fence_info(const wchar_t *s, int n, wchar_t *ch, int *cnt)
{
    const wchar_t *t;
    int tl, i = 0;
    trim_range(s, n, &t, &tl);
    if (tl < 3 || (t[0] != L'`' && t[0] != L'~')) return 0;
    *ch = t[0];
    while (i < tl && t[i] == *ch) i++;
    if (i < 3) return 0;
    *cnt = i;
    return 1;
}

static int fence_close(const wchar_t *s, int n, wchar_t ch, int cnt)
{
    const wchar_t *t;
    int tl, i = 0;
    trim_range(s, n, &t, &tl);
    while (i < tl && t[i] == ch) i++;
    return i >= cnt && i == tl;
}

static int heading_info(const wchar_t *s, int n, int *level, const wchar_t **content, int *clen)
{
    const wchar_t *t;
    int tl, i = 0, lv = 0;
    trim_range(s, n, &t, &tl);
    while (i < tl && t[i] == L'#' && lv < 7) { i++; lv++; }
    if (lv < 1 || lv > 6) return 0;
    if (i < tl && t[i] != L' ' && t[i] != L'\t') return 0;
    while (i < tl && (t[i] == L' ' || t[i] == L'\t')) i++;
    *level = lv;
    *content = t + i;
    *clen = tl - i;
    while (*clen > 0 && (content[0][*clen - 1] == L'#')) (*clen)--;
    while (*clen > 0 && (content[0][*clen - 1] == L' ' || content[0][*clen - 1] == L'\t')) (*clen)--;
    return 1;
}

static int is_hr(const wchar_t *s, int n)
{
    const wchar_t *t;
    int tl, i, markers = 0;
    wchar_t ch;
    trim_range(s, n, &t, &tl);
    if (tl < 3) return 0;
    ch = t[0];
    if (ch != L'-' && ch != L'*' && ch != L'_') return 0;
    for (i = 0; i < tl; i++) {
        if (t[i] == ch) markers++;
        else if (t[i] != L' ' && t[i] != L'\t') return 0;
    }
    return markers >= 3;
}

static int quote_prefix(const wchar_t *s, int n, const wchar_t **content, int *clen)
{
    int i = 0;
    while (i < n && i < 3 && s[i] == L' ') i++;
    if (i >= n || s[i] != L'>') return 0;
    i++;
    if (i < n && s[i] == L' ') i++;
    *content = s + i;
    *clen = n - i;
    return 1;
}

static int ul_prefix(const wchar_t *s, int n, const wchar_t **content, int *clen, int *task)
{
    int i = 0;
    *task = 0;
    while (i < n && i < 3 && s[i] == L' ') i++;
    if (i + 1 >= n) return 0;
    if (s[i] != L'-' && s[i] != L'*' && s[i] != L'+') return 0;
    if (s[i + 1] != L' ' && s[i + 1] != L'\t') return 0;
    i += 2;
    while (i < n && (s[i] == L' ' || s[i] == L'\t')) i++;
    if (i + 3 <= n && s[i] == L'[' && s[i + 2] == L']' && (i + 3 == n || s[i + 3] == L' ' || s[i + 3] == L'\t')) {
        if (s[i + 1] == L' ') { *task = 1; i += 3; }
        else if (s[i + 1] == L'x' || s[i + 1] == L'X') { *task = 2; i += 3; }
        while (i < n && (s[i] == L' ' || s[i] == L'\t')) i++;
    }
    *content = s + i;
    *clen = n - i;
    return 1;
}

static int ol_prefix(const wchar_t *s, int n, const wchar_t **content, int *clen)
{
    int i = 0, digits = 0;
    while (i < n && i < 3 && s[i] == L' ') i++;
    while (i < n && s[i] >= L'0' && s[i] <= L'9') { i++; digits++; }
    if (!digits || i + 1 >= n) return 0;
    if (s[i] != L'.' && s[i] != L')') return 0;
    if (s[i + 1] != L' ' && s[i + 1] != L'\t') return 0;
    i += 2;
    while (i < n && (s[i] == L' ' || s[i] == L'\t')) i++;
    *content = s + i;
    *clen = n - i;
    return 1;
}

static int is_blank(const wchar_t *s, int n)
{
    const wchar_t *t;
    int tl;
    trim_range(s, n, &t, &tl);
    return tl == 0;
}

static int is_block_start(const wchar_t *s, int n)
{
    wchar_t ch;
    int cnt, level, clen, task;
    const wchar_t *c;
    if (is_blank(s, n)) return 1;
    if (fence_info(s, n, &ch, &cnt)) return 1;
    if (heading_info(s, n, &level, &c, &clen)) return 1;
    if (is_hr(s, n)) return 1;
    if (quote_prefix(s, n, &c, &clen)) return 1;
    if (ul_prefix(s, n, &c, &clen, &task)) return 1;
    if (ol_prefix(s, n, &c, &clen)) return 1;
    return 0;
}

static int find_delim(const wchar_t *s, int n, int from, const wchar_t *delim, int dl)
{
    int i;
    for (i = from; i + dl <= n; i++) {
        if (wcsncmp(s + i, delim, (size_t)dl) == 0) return i;
    }
    return -1;
}

static void render_inline(Buf *out, const wchar_t *s, int n);

static void render_inline(Buf *out, const wchar_t *s, int n)
{
    int i = 0;
    while (i < n) {
        wchar_t c = s[i];

        if (c == L'`') {
            int j = i + 1;
            while (j < n && s[j] != L'`') j++;
            if (j < n && j > i + 1) {
                buf_puts(out, L"<code>");
                escape_range(out, s + i + 1, j - i - 1);
                buf_puts(out, L"</code>");
                i = j + 1;
                continue;
            }
        }

        if (c == L'!' && i + 1 < n && s[i + 1] == L'[') {
            int j = i + 2;
            while (j < n && s[j] != L']') j++;
            if (j < n && j + 1 < n && s[j + 1] == L'(') {
                int k = j + 2;
                while (k < n && s[k] != L')') k++;
                if (k < n) {
                    const wchar_t *url = s + j + 2;
                    int ul = k - (j + 2);
                    if (starts_with_ci(url, ul, L"http://") || starts_with_ci(url, ul, L"https://")) {
                        buf_puts(out, L"<img src=\"");
                        escape_range(out, url, ul);
                        buf_puts(out, L"\" alt=\"");
                        escape_range(out, s + i + 2, j - (i + 2));
                        buf_puts(out, L"\" loading=\"lazy\">");
                        i = k + 1;
                        continue;
                    }
                }
            }
        }

        if (c == L'[') {
            int j = i + 1;
            while (j < n && s[j] != L']') j++;
            if (j < n && j + 1 < n && s[j + 1] == L'(') {
                int k = j + 2;
                while (k < n && s[k] != L')') k++;
                if (k < n) {
                    const wchar_t *url = s + j + 2;
                    int ul = k - (j + 2);
                    if (starts_with_ci(url, ul, L"http://") || starts_with_ci(url, ul, L"https://") ||
                        starts_with_ci(url, ul, L"mailto:") || (ul > 0 && url[0] == L'#')) {
                        buf_puts(out, L"<a href=\"");
                        escape_range(out, url, ul);
                        buf_puts(out, L"\" target=\"_blank\" rel=\"noopener\">");
                        render_inline(out, s + i + 1, j - (i + 1));
                        buf_puts(out, L"</a>");
                        i = k + 1;
                        continue;
                    }
                }
            }
        }

        if (c == L'*' || c == L'_' || c == L'~') {
            if (c == L'~') {
                int j = find_delim(s, n, i + 2, L"~~", 2);
                if (i + 1 < n && s[i + 1] == L'~' && j > i + 2) {
                    buf_puts(out, L"<del>");
                    render_inline(out, s + i + 2, j - (i + 2));
                    buf_puts(out, L"</del>");
                    i = j + 2;
                    continue;
                }
            } else {
                int triple = (i + 2 < n && s[i + 1] == c && s[i + 2] == c);
                int dbl = (!triple && i + 1 < n && s[i + 1] == c);
                if (triple) {
                    wchar_t delim[3] = {c, c, c};
                    int j = find_delim(s, n, i + 3, delim, 3);
                    if (j > i + 3) {
                        buf_puts(out, L"<strong><em>");
                        render_inline(out, s + i + 3, j - (i + 3));
                        buf_puts(out, L"</em></strong>");
                        i = j + 3;
                        continue;
                    }
                } else if (dbl) {
                    wchar_t delim[2] = {c, c};
                    int j = find_delim(s, n, i + 2, delim, 2);
                    if (j > i + 2) {
                        buf_puts(out, L"<strong>");
                        render_inline(out, s + i + 2, j - (i + 2));
                        buf_puts(out, L"</strong>");
                        i = j + 2;
                        continue;
                    }
                } else {
                    int ok = 1;
                    if (c == L'_') {
                        if (i > 0 && iswalnum(s[i - 1])) ok = 0;
                    }
                    if (ok && i + 1 < n && s[i + 1] != L' ') {
                        wchar_t delim[1] = {c};
                        int j = find_delim(s, n, i + 1, delim, 1);
                        if (j > i + 1 && !(c == L'_' && j + 1 < n && iswalnum(s[j + 1]))) {
                            buf_puts(out, L"<em>");
                            render_inline(out, s + i + 1, j - (i + 1));
                            buf_puts(out, L"</em>");
                            i = j + 1;
                            continue;
                        }
                    }
                }
            }
        }

        if (c == L'&') { buf_puts(out, L"&amp;"); i++; continue; }
        if (c == L'<') { buf_puts(out, L"&lt;"); i++; continue; }
        if (c == L'>') { buf_puts(out, L"&gt;"); i++; continue; }
        if (c == L'"') { buf_puts(out, L"&quot;"); i++; continue; }
        buf_putc(out, c);
        i++;
    }
}

static void put_anchor(Buf *out, int line)
{
    buf_puts(out, L" id=\"mdl_");
    buf_put_int(out, line);
    buf_putc(out, L'"');
}

static void render_blocks(Buf *out, const wchar_t *src, int len, int lineBase)
{
    int count = 0, i = 0;
    Line *lines = split_lines(src, len, &count);
    if (!lines) return;

    while (i < count) {
        const wchar_t *s = lines[i].s;
        int n = lines[i].len;
        const wchar_t *c;
        int clen, task;

        if (is_blank(s, n)) { i++; continue; }

        {
            wchar_t fch;
            int fcnt;
            if (fence_info(s, n, &fch, &fcnt)) {
                int first = 1;
                buf_puts(out, L"<pre");
                put_anchor(out, lineBase + i);
                buf_puts(out, L"><code>");
                i++;
                while (i < count) {
                    if (fence_close(lines[i].s, lines[i].len, fch, fcnt)) { i++; break; }
                    if (!first) buf_putc(out, L'\n');
                    buf_puts(out, L"<span");
                    put_anchor(out, lineBase + i);
                    buf_puts(out, L">");
                    escape_range(out, lines[i].s, lines[i].len);
                    buf_puts(out, L"</span>");
                    first = 0;
                    i++;
                }
                buf_puts(out, L"</code></pre>\n");
                continue;
            }
        }

        {
            int level;
            if (heading_info(s, n, &level, &c, &clen)) {
                buf_puts(out, L"<h");
                buf_putc(out, (wchar_t)(L'0' + level));
                put_anchor(out, lineBase + i);
                buf_putc(out, L'>');
                render_inline(out, c, clen);
                buf_puts(out, L"</h");
                buf_putc(out, (wchar_t)(L'0' + level));
                buf_puts(out, L">\n");
                i++;
                continue;
            }
        }

        if (is_hr(s, n)) {
            buf_puts(out, L"<hr");
            put_anchor(out, lineBase + i);
            buf_puts(out, L">\n");
            i++;
            continue;
        }

        if (quote_prefix(s, n, &c, &clen)) {
            Buf qb = {0}, inner = {0};
            int quoteStart = i;
            while (i < count && quote_prefix(lines[i].s, lines[i].len, &c, &clen)) {
                buf_putn(&qb, c, (size_t)clen);
                buf_putc(&qb, L'\n');
                i++;
            }
            render_blocks(&inner, qb.p ? qb.p : L"", (int)qb.len, lineBase + quoteStart);
            buf_puts(out, L"<blockquote>");
            buf_putn(out, inner.p ? inner.p : L"", inner.len);
            buf_puts(out, L"</blockquote>\n");
            free(qb.p);
            free(inner.p);
            continue;
        }

        if (ul_prefix(s, n, &c, &clen, &task)) {
            buf_puts(out, L"<ul>\n");
            while (i < count && ul_prefix(lines[i].s, lines[i].len, &c, &clen, &task)) {
                if (task) {
                    buf_puts(out, L"<li class=\"task\"");
                    put_anchor(out, lineBase + i);
                    buf_puts(out, L"><input type=\"checkbox\" disabled");
                    if (task == 2) buf_puts(out, L" checked");
                    buf_puts(out, L"> ");
                } else {
                    buf_puts(out, L"<li");
                    put_anchor(out, lineBase + i);
                    buf_puts(out, L">");
                }
                render_inline(out, c, clen);
                buf_puts(out, L"</li>\n");
                i++;
            }
            buf_puts(out, L"</ul>\n");
            continue;
        }

        if (ol_prefix(s, n, &c, &clen)) {
            buf_puts(out, L"<ol>\n");
            while (i < count && ol_prefix(lines[i].s, lines[i].len, &c, &clen)) {
                buf_puts(out, L"<li");
                put_anchor(out, lineBase + i);
                buf_puts(out, L">");
                render_inline(out, c, clen);
                buf_puts(out, L"</li>\n");
                i++;
            }
            buf_puts(out, L"</ol>\n");
            continue;
        }

        /* Paragraph */
        {
            const wchar_t *t;
            int tl;
            buf_puts(out, L"<p>");
            trim_range(s, n, &t, &tl);
            buf_puts(out, L"<span");
            put_anchor(out, lineBase + i);
            buf_puts(out, L">");
            render_inline(out, t, tl);
            buf_puts(out, L"</span>");
            i++;
            while (i < count && !is_block_start(lines[i].s, lines[i].len)) {
                buf_puts(out, L"<br>");
                trim_range(lines[i].s, lines[i].len, &t, &tl);
                buf_puts(out, L"<span");
                put_anchor(out, lineBase + i);
                buf_puts(out, L">");
                render_inline(out, t, tl);
                buf_puts(out, L"</span>");
                i++;
            }
            buf_puts(out, L"</p>\n");
        }
    }
    free(lines);
}

static const wchar_t *CSS_HEAD =
    L"<html><head><meta charset=\"utf-8\"><style>"
    L"body{font-family:'Segoe UI',Tahoma,sans-serif;font-size:14px;line-height:1.55;color:#1f2328;"
    L"margin:0;padding:14px 16px;background:#fbfbfa;word-wrap:break-word;}"
    L"h1,h2,h3,h4,h5,h6{color:#1f3b57;line-height:1.25;margin:1.1em 0 .5em;font-weight:600;}"
    L"h1{font-size:1.7em;border-bottom:1px solid #d9dee4;padding-bottom:.2em;}"
    L"h2{font-size:1.35em;border-bottom:1px solid #e6e9ed;padding-bottom:.15em;}"
    L"h3{font-size:1.15em;}"
    L"p{margin:.55em 0;} a{color:#2f6feb;text-decoration:none;} a:hover{text-decoration:underline;}"
    L"code{font-family:Consolas,'Cascadia Mono',monospace;font-size:.92em;background:#eef1f4;border-radius:3px;padding:1px 4px;}"
    L"pre{background:#eef1f4;border:1px solid #e1e5ea;border-radius:5px;padding:10px 12px;overflow:auto;}"
    L"pre code{background:none;padding:0;}"
    L"blockquote{margin:.6em 0;padding:.1em 12px;border-left:4px solid #b9c6d4;color:#4b5563;background:#f2f5f8;}"
    L"ul,ol{padding-left:1.6em;margin:.5em 0;} li{margin:.2em 0;}"
    L"hr{border:0;border-top:1px solid #d9dee4;margin:1em 0;}"
    L"img{max-width:100%;}"
    L"li.task{list-style:none;margin-left:-1.3em;} input[type=checkbox]{margin-right:6px;}"
    L"</style></head><body>";

wchar_t *md_render_document(const wchar_t *src, int len)
{
    Buf out = {0};
    buf_puts(&out, CSS_HEAD);
    if (src && len > 0) render_blocks(&out, src, len, 0);
    buf_puts(&out, L"</body></html>");
    if (!out.p) {
        out.p = (wchar_t *)malloc(sizeof(wchar_t));
        if (out.p) out.p[0] = 0;
    }
    return out.p;
}

void md_free(void *ptr)
{
    free(ptr);
}
