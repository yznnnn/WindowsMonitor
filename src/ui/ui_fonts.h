#pragma once

#include <objidl.h>
#include <gdiplus.h>

namespace wm {

// Loads the embedded Inter (Latin/numbers) and Noto Sans SC (CJK/UI text)
// subsets into a GDI+ private font collection. Call after GdiplusStartup and
// before the application or taskbar draws its first frame. If a resource is
// missing the accessors transparently fall back to Segoe UI / Microsoft YaHei
// UI, so development builds without the font resource still work.
bool LoadBrandFonts();
void UnloadBrandFonts();

const Gdiplus::FontFamily& BrandUiFontFamily();
const Gdiplus::FontFamily& BrandNumberFontFamily();

// Face names and availability for the native GDI ClearType path. They resolve
// to the same embedded families (or the same Windows fallbacks).
const wchar_t* BrandUiGdiFace();
const wchar_t* BrandNumberGdiFace();
bool BrandGdiFontsAvailable();

}  // namespace wm
