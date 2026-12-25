#ifndef MD_RENDER_H
#define MD_RENDER_H

#include <wchar.h>

wchar_t *md_render_document(const wchar_t *src, int len);
void md_free(void *ptr);

#endif
