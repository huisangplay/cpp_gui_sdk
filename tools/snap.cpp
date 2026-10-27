// tools/snap.cpp — launch a windowed app and save a screenshot of its window.
//
// Usage: snap.exe <app.exe> <out.png> [wait_ms]
//
// The PNG is written by a small self-contained encoder (zlib "stored"
// blocks), so the tool has no dependency on GDI+ — whose ImageCodecInfo
// struct has a known field-order bug in MinGW's headers, which makes the
// encoder lookup return garbage.
#include <windows.h>
#include <windowsx.h>
#include <cstdio>
#include <cstdint>
#include <cwchar>
#include <vector>

// MSVC accepts `#pragma comment(lib, ...)`. GCC and Clang both warn about
// unknown pragmas, so the diagnostic is suppressed there.
#ifdef __GNUC__
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wunknown-pragmas"
#endif
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#ifdef __GNUC__
#  pragma GCC diagnostic pop
#endif

namespace {

// ── CRC32 (PNG chunk checksum) ──────────────────────────────────────────
uint32_t crcTable[256];
bool crcReady = false;

void initCrc() {
    if (crcReady) return;
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crcTable[n] = c;
    }
    crcReady = true;
}

uint32_t crc32(const uint8_t* buf, size_t len, uint32_t crc = 0xFFFFFFFFu) {
    initCrc();
    for (size_t i = 0; i < len; ++i)
        crc = crcTable[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

// ── Adler32 (zlib checksum) ─────────────────────────────────────────────
uint32_t adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

void put32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back((uint8_t)(x >> 24));
    v.push_back((uint8_t)(x >> 16));
    v.push_back((uint8_t)(x >> 8));
    v.push_back((uint8_t)x);
}

void chunk(std::vector<uint8_t>& out, const char* type,
           const std::vector<uint8_t>& data) {
    put32(out, (uint32_t)data.size());
    std::vector<uint8_t> body;
    body.insert(body.end(), type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    out.insert(out.end(), body.begin(), body.end());
    put32(out, crc32(body.data(), body.size()) ^ 0xFFFFFFFFu);
}

// Write a PNG from raw BGRA pixels.
bool writePng(const wchar_t* path, const uint8_t* bgra, int w, int h) {
    // PNG scanlines are RGB, each prefixed with a filter byte.
    std::vector<uint8_t> raw;
    raw.reserve((size_t)h * (1 + (size_t)w * 3));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);   // filter type 0 (None)
        const uint8_t* row = bgra + (size_t)y * w * 4;
        for (int x = 0; x < w; ++x) {
            raw.push_back(row[x * 4 + 0]);   // B
            raw.push_back(row[x * 4 + 1]);   // G
            raw.push_back(row[x * 4 + 2]);   // R
        }
    }

    // zlib stream with STORED (uncompressed) deflate blocks.
    std::vector<uint8_t> z;
    z.push_back(0x78);   // CMF: deflate, 32K window
    z.push_back(0x01);   // FLG: no dict, fastest
    const size_t MAX_BLOCK = 65535;
    size_t off = 0;
    while (off < raw.size()) {
        size_t n = raw.size() - off;
        if (n > MAX_BLOCK) n = MAX_BLOCK;
        const bool last = (off + n) >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back((uint8_t)(n & 0xFF));
        z.push_back((uint8_t)(n >> 8));
        z.push_back((uint8_t)(~n & 0xFF));
        z.push_back((uint8_t)((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
        off += n;
    }
    put32(z, adler32(raw.data(), raw.size()));

    std::vector<uint8_t> out;
    static const uint8_t sig[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
    out.insert(out.end(), sig, sig + 8);

    std::vector<uint8_t> ihdr;
    put32(ihdr, (uint32_t)w);
    put32(ihdr, (uint32_t)h);
    ihdr.push_back(8);   // bit depth
    ihdr.push_back(2);   // colour type: truecolour RGB
    ihdr.push_back(0);   // compression
    ihdr.push_back(0);   // filter
    ihdr.push_back(0);   // interlace
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});

    FILE* f = nullptr;
    _wfopen_s(&f, path, L"wb");
    if (!f) return false;
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    return true;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::fwprintf(stderr, L"usage: snap <app.exe> <out.png> [wait_ms]\n");
        return 2;
    }
    const wchar_t* app = argv[1];
    const wchar_t* out = argv[2];
    int waitMs = (argc > 3) ? _wtoi(argv[3]) : 1500;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(app, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::fwprintf(stderr, L"CreateProcess failed: %lu\n", GetLastError());
        return 1;
    }

    HWND hwnd = nullptr;
    for (int i = 0; i < 100 && !hwnd; ++i) {
        Sleep(50);
        hwnd = FindWindowW(L"GuiSdkWindow", nullptr);
    }
    Sleep(waitMs);
    if (!hwnd) {
        std::fwprintf(stderr, L"window not found\n");
        TerminateProcess(pi.hProcess, 1);
        return 1;
    }
    SetForegroundWindow(hwnd);
    Sleep(300);

    RECT rc{};
    GetWindowRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;

    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);

    // PW_RENDERFULLCONTENT (2) makes PrintWindow paint the window's own
    // children too.
    if (!PrintWindow(hwnd, mem, 2))
        BitBlt(mem, 0, 0, w, h, screen, rc.left, rc.top, SRCCOPY);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;   // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    std::vector<uint8_t> px((size_t)w * h * 4);
    bool ok = GetDIBits(mem, bmp, 0, h, px.data(), &bi, DIB_RGB_COLORS) != 0;

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);

    if (ok) ok = writePng(out, px.data(), w, h);
    std::fwprintf(stderr, L"saved %s (%dx%d)\n", ok ? L"ok" : L"FAILED", w, h);

    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    WaitForSingleObject(pi.hProcess, 2000);
    if (WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT)
        TerminateProcess(pi.hProcess, 0);
    return ok ? 0 : 1;
}
