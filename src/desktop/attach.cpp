#include "attach.h"

#include <shellapi.h>

#include <fstream>

#include "include/core/SkPixmap.h"
#include "include/core/SkStream.h"
#include "include/encode/SkPngEncoder.h"

namespace attach {
namespace {

namespace fs = std::filesystem;
constexpr uintmax_t kMostBytes = 20 * 1024 * 1024;

std::string utf8(const fs::path& path) {
    const std::u8string s = path.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

// A new folder for one file, so files keep their names without overwriting each other.
fs::path slot(const fs::path& data) {
    static int count = 0;
    const fs::path folder = data / "attachments" /
                            (std::to_wstring(GetTickCount64()) + L"-" +
                             std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++count));
    std::error_code error;
    fs::create_directories(folder, error);
    return folder;
}

// No spaces or quotes: the name ends up on command lines and in terminals.
std::wstring safe(std::wstring name) {
    for (wchar_t& c : name)
        if (c < 128 && !iswalnum(c) && c != L'.' && c != L'-' && c != L'_') c = L'_';
    return name;
}

// The clipboard's picture as a PNG file.
std::string savePicture(const fs::path& data) {
    const fs::path file = slot(data) / "pasted.png";
    const UINT png = RegisterClipboardFormatW(L"PNG");  // Browsers and snipping tools give this.
    if (const HANDLE handle = GetClipboardData(png)) {
        const void* bytes = GlobalLock(handle);
        std::ofstream(file, std::ios::binary)
            .write(static_cast<const char*>(bytes), static_cast<std::streamsize>(GlobalSize(handle)));
        GlobalUnlock(handle);
        return utf8(file);
    }
    const auto bitmap = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
    BITMAP size{};
    if (!bitmap || !GetObjectW(bitmap, sizeof(size), &size) || size.bmWidth <= 0 ||
        size.bmHeight <= 0 || static_cast<long long>(size.bmWidth) * size.bmHeight > 40'000'000)
        return {};
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), size.bmWidth, -size.bmHeight, 1, 32, BI_RGB};
    std::vector<uint32_t> pixels(static_cast<size_t>(size.bmWidth) * size.bmHeight);
    const HDC screen = GetDC(nullptr);
    const int rows =
        GetDIBits(screen, bitmap, 0, size.bmHeight, pixels.data(), &info, DIB_RGB_COLORS);
    ReleaseDC(nullptr, screen);
    if (rows != size.bmHeight) return {};
    for (uint32_t& p : pixels) p |= 0xFF000000;  // Screenshots carry no transparency.
    const SkPixmap map(SkImageInfo::Make(size.bmWidth, size.bmHeight, kBGRA_8888_SkColorType,
                                         kOpaque_SkAlphaType),
                       pixels.data(), size.bmWidth * 4);
    SkFILEWStream out(utf8(file).c_str());
    return out.isValid() && SkPngEncoder::Encode(&out, map, {}) ? utf8(file) : std::string();
}

}  // namespace

std::string add(const fs::path& data, const fs::path& file) {
    std::error_code error;
    if (!fs::is_regular_file(file, error) || fs::file_size(file, error) > kMostBytes || error)
        return {};
    const fs::path copy = slot(data) / safe(file.filename().wstring());
    fs::copy_file(file, copy, error);
    return error ? std::string() : utf8(copy);
}

bool clipboardHasFiles() {
    return IsClipboardFormatAvailable(CF_HDROP) ||
           (!IsClipboardFormatAvailable(CF_UNICODETEXT) &&
            (IsClipboardFormatAvailable(CF_BITMAP) ||
             IsClipboardFormatAvailable(RegisterClipboardFormatW(L"PNG"))));
}

std::vector<std::string> fromClipboard(HWND window, const fs::path& data) {
    std::vector<std::string> added;
    if (!clipboardHasFiles() || !OpenClipboard(window)) return added;
    if (const auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP))) {
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count && i < 20; ++i) {
            wchar_t path[MAX_PATH];
            if (DragQueryFileW(drop, i, path, MAX_PATH))
                if (std::string copy = add(data, path); !copy.empty()) added.push_back(copy);
        }
    } else if (std::string picture = savePicture(data); !picture.empty()) {
        added.push_back(picture);
    }
    CloseClipboard();
    return added;
}

}  // namespace attach
