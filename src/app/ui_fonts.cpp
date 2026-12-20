#include "app/ui_fonts.h"

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

namespace wm {
namespace {

struct FontAsset {
    int resourceId;
    const wchar_t* fileName;
};

constexpr FontAsset kFontAssets[] = {
    {201, L"Inter-Regular.ttf"},
    {202, L"Inter-Bold.ttf"},
    {203, L"NotoSansSC-Regular.ttf"},
    {204, L"NotoSansSC-Bold.ttf"},
};

struct BrandFontStore {
    // Single collection with both families. With memory-backed fonts this
    // Windows GDI+ build mis-enumerates families, so the embedded subsets are
    // materialised once as files and loaded with AddFontFile.
    Gdiplus::PrivateFontCollection collection;
    std::unique_ptr<Gdiplus::FontFamily> number;
    std::unique_ptr<Gdiplus::FontFamily> ui;
    std::wstring directory;
};

BrandFontStore* g_store = nullptr;

bool GetResourceData(int resourceId, const void*& data, DWORD& size) {
    HMODULE module = GetModuleHandleW(nullptr);
    if (module == nullptr) {
        return false;
    }
    const HRSRC resource =
        FindResourceW(module, MAKEINTRESOURCEW(resourceId), MAKEINTRESOURCEW(10));
    if (resource == nullptr) {
        return false;
    }
    size = SizeofResource(module, resource);
    const HGLOBAL loaded = LoadResource(module, resource);
    data = loaded != nullptr ? LockResource(loaded) : nullptr;
    return data != nullptr && size > 0;
}

std::wstring EnvironmentValue(const wchar_t* name) {
    wchar_t buffer[1024]{};
    const DWORD length = GetEnvironmentVariableW(name, buffer, _countof(buffer));
    if (length == 0 || length >= _countof(buffer)) {
        return {};
    }
    return std::wstring(buffer, length);
}

std::wstring JoinPath(const std::wstring& left, const std::wstring& right) {
    if (left.empty()) {
        return right;
    }
    if (left.back() == L'\\' || left.back() == L'/') {
        return left + right;
    }
    return left + L"\\" + right;
}

bool EnsureFontFile(int resourceId, const std::wstring& path) {
    const void* data = nullptr;
    DWORD size = 0;
    if (!GetResourceData(resourceId, data, size)) {
        return false;
    }
    WIN32_FILE_ATTRIBUTE_DATA existing{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &existing) != FALSE &&
        existing.nFileSizeHigh == 0 && existing.nFileSizeLow == size) {
        return true;
    }
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const BOOL ok = WriteFile(file, data, size, &written, nullptr);
    CloseHandle(file);
    return ok != FALSE && written == size;
}

std::wstring PrepareFontDirectory() {
    std::vector<std::wstring> roots;
    const std::wstring localAppData = EnvironmentValue(L"LOCALAPPDATA");
    if (!localAppData.empty()) {
        const std::wstring appDirectory = JoinPath(localAppData, L"WindowsMonitor");
        CreateDirectoryW(appDirectory.c_str(), nullptr);
        roots.push_back(JoinPath(appDirectory, L"fonts"));
    }
    const std::wstring temp = EnvironmentValue(L"TEMP");
    if (!temp.empty()) {
        roots.push_back(JoinPath(temp, L"WindowsMonitor-fonts"));
    }
    for (const std::wstring& directory : roots) {
        CreateDirectoryW(directory.c_str(), nullptr);
        bool ready = true;
        for (const FontAsset& asset : kFontAssets) {
            const std::wstring path = JoinPath(directory, asset.fileName);
            if (!EnsureFontFile(asset.resourceId, path)) {
                ready = false;
                break;
            }
        }
        if (ready) {
            return directory;
        }
    }
    return {};
}

std::unique_ptr<Gdiplus::FontFamily> MakeFamily(const wchar_t* name,
                                                Gdiplus::PrivateFontCollection& collection) {
    auto family = std::make_unique<Gdiplus::FontFamily>(name, &collection);
    if (family->GetLastStatus() != Gdiplus::Ok ||
        !family->IsStyleAvailable(Gdiplus::FontStyleRegular) ||
        !family->IsStyleAvailable(Gdiplus::FontStyleBold)) {
        return nullptr;
    }
    return family;
}

void EnsureLoaded() {
    if (g_store == nullptr) {
        LoadBrandFonts();
    }
}

}  // namespace

bool LoadBrandFonts() {
    if (g_store != nullptr) {
        return g_store->number != nullptr && g_store->ui != nullptr;
    }
    auto* store = new BrandFontStore();
    store->directory = PrepareFontDirectory();
    bool interLoaded = false;
    bool notoLoaded = false;
    if (!store->directory.empty()) {
        for (int i = 0; i < 4; ++i) {
            const std::wstring path = JoinPath(store->directory, kFontAssets[i].fileName);
            const Gdiplus::Status status = store->collection.AddFontFile(path.c_str());
            if (i < 2) {
                interLoaded = interLoaded || status == Gdiplus::Ok;
            } else {
                notoLoaded = notoLoaded || status == Gdiplus::Ok;
            }
        }
    }
    if (interLoaded) {
        // The opsz=14 Text instance is the family GDI+ exposes as "Inter Text".
        store->number = MakeFamily(L"Inter Text", store->collection);
        if (store->number == nullptr) {
            store->number = MakeFamily(L"Inter", store->collection);
        }
    }
    if (notoLoaded) {
        store->ui = MakeFamily(L"Noto Sans SC", store->collection);
    }
    if (store->number == nullptr) {
        store->number = std::make_unique<Gdiplus::FontFamily>(L"Segoe UI");
    }
    if (store->ui == nullptr) {
        store->ui = std::make_unique<Gdiplus::FontFamily>(L"Microsoft YaHei UI");
    }
    g_store = store;
    return interLoaded && notoLoaded && store->number != nullptr && store->ui != nullptr;
}

void UnloadBrandFonts() {
    delete g_store;
    g_store = nullptr;
}

const Gdiplus::FontFamily& BrandUiFontFamily() {
    EnsureLoaded();
    return *g_store->ui;
}

const Gdiplus::FontFamily& BrandNumberFontFamily() {
    EnsureLoaded();
    return *g_store->number;
}

}  // namespace wm
