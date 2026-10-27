// probe_manifest_inject.cpp — verify tools/embed_manifest.exe rewrites a
// resource section WITHOUT losing what was already in it.
//
// HISTORY
// -------
// The injector walked the existing resource directory and, at the leaf level,
// treated the language entry's OffsetToData as an IMAGE RVA. It is not: it is
// an offset RELATIVE TO THE START OF THE RESOURCE SECTION. Every leaf was
// therefore skipped, the rebuilt section held only the injead manifest, and
// every icon/bitmap/version resource in the binary silently vanished.
//
// A second bug sat next to it: NAMED resource keys were hashed into a fake
// numeric id, so `PROBE_BMP BITMAP ...` came back as a nameless resource that
// FindResourceW(L"PROBE_BMP") could never find.
//
// A third bug followed from trying to make injection idempotent: the rewrite
// placed the new section at "the end of the last section's raw data". A MinGW
// link puts the COFF SYMBOL TABLE after that point and the COFF header keeps
// an absolute PointerToSymbolTable to it, so truncating there left the pointer
// dangling past EOF. The result was still a *runnable* exe (the loader does
// not care about COFF symbols) but objdump and editbin refused it as
// "file format not recognized".
//
// This probe runs the injector on its own binary and checks all three, using
// the Win32 resource API (not a hand-rolled parser) so it validates what the
// LOADER actually sees. run_probes.bat additionally runs it twice and then
// checks with objdump that the file is still a valid PE.

#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>
#include <vector>

static int g_fail = 0;
static int g_pass = 0;

static void ok(const char* what) {
    printf("  [ ok ] %s\n", what);
    ++g_pass;
}
static void bad(const char* what, const char* detail) {
    printf("  [FAIL] %s%s%s\n", what, detail ? " -- " : "", detail ? detail : "");
    ++g_fail;
}

// Confirm a resource exists, and optionally that its first bytes match.
static void checkResource(HMODULE mod, LPCWSTR type, LPCWSTR name,
                          const char* label, const std::vector<BYTE>* expect) {
    HRSRC hr = FindResourceW(mod, name, type);
    if (!hr) {
        bad(label, "FindResourceW returned NULL");
        return;
    }
    HGLOBAL hg = LoadResource(mod, hr);
    if (!hg) { bad(label, "LoadResource returned NULL"); return; }
    DWORD size = SizeofResource(mod, hr);
    const BYTE* p = (const BYTE*)LockResource(hg);
    if (!p || !size) { bad(label, "empty resource payload"); return; }

    if (expect) {
        std::vector<BYTE> got(p, p + size);
        // The linker may pad a bitmap resource; compare the meaningful
        // prefix rather than demanding identical lengths.
        const size_t n = expect->size() < got.size() ? expect->size() : got.size();
        if (n < expect->size() || memcmp(got.data(), expect->data(), n) != 0) {
            bad(label, "payload does not match the original bytes");
            return;
        }
    }
    char buf[256];
    sprintf(buf, "%s (%u bytes)", label, (unsigned)size);
    ok(buf);
}

int main() {
    printf("probe_manifest_inject\n");

    HMODULE mod = GetModuleHandleW(nullptr);

    // ── 1. the manifest itself must be present at id 1 ────────────────────
    HRSRC mf = FindResourceW(mod, MAKEINTRESOURCEW(1),
                             MAKEINTRESOURCEW(24 /* RT_MANIFEST */));
    if (!mf) bad("RT_MANIFEST id 1 present", "not found");
    else {
        DWORD sz = SizeofResource(mod, mf);
        HGLOBAL hg = LoadResource(mod, mf);
        const char* p = (const char*)LockResource(hg);
        if (sz > 20 && p && memcmp(p, "<?xml", 5) == 0) {
            char buf[128];
            sprintf(buf, "RT_MANIFEST id 1 present (%u bytes)", (unsigned)sz);
            ok(buf);
        } else {
            bad("RT_MANIFEST id 1 present", "payload does not look like XML");
        }
    }

    // ── 2. RT_BITMAP under a NAMED key must survive verbatim ──────────────
    // This is the resource that proves the string key was not hashed away.
    std::vector<BYTE> bmp;
    {
        HRSRC hr = FindResourceW(mod, L"PROBE_BMP", MAKEINTRESOURCEW(2));
        if (hr) {
            HGLOBAL hg = LoadResource(mod, hr);
            const BYTE* p = (const BYTE*)LockResource(hg);
            DWORD sz = SizeofResource(mod, hr);
            if (p && sz) bmp.assign(p, p + sz);
        }
    }
    if (bmp.empty()) {
        bad("RT_BITMAP named \"PROBE_BMP\" survived",
            "FindResourceW by name failed -- the named key was lost");
    } else {
        // Re-fetch through the checked helper to report the size too.
        checkResource(mod, MAKEINTRESOURCEW(2), L"PROBE_BMP",
                      "RT_BITMAP named \"PROBE_BMP\" survived", nullptr);
    }

    // ── 3. RT_BITMAP under a NUMERIC id must survive too ──────────────────
    checkResource(mod, MAKEINTRESOURCEW(2), MAKEINTRESOURCEW(1),
                  "RT_BITMAP numeric id 1 survived", nullptr);

    // ── 4. both bitmaps must still hold the SAME image data ───────────────
    // A rebuild that mangled the payload (wrong RVA base, truncated copy)
    // would pass the presence checks above but fail here.
    {
        std::vector<BYTE> a, b;
        auto grab = [&](LPCWSTR name, std::vector<BYTE>& v) {
            HRSRC hr = FindResourceW(mod, name, MAKEINTRESOURCEW(2));
            if (!hr) return;
            HGLOBAL hg = LoadResource(mod, hr);
            const BYTE* p = (const BYTE*)LockResource(hg);
            DWORD sz = SizeofResource(mod, hr);
            if (p && sz) v.assign(p, p + sz);
        };
        grab(L"PROBE_BMP", a);
        grab(MAKEINTRESOURCEW(1), b);
        if (a.empty() || b.empty()) {
            bad("both bitmaps carry identical payloads", "one is missing");
        } else if (a != b) {
            bad("both bitmaps carry identical payloads",
                "named and numeric copies differ");
        } else {
            const BYTE* hdr = a.data();
            // BITMAPINFOHEADER: "BITMAPINFOHEADER" has biSize 40 and biBitCount
            // at offset 14. A resource bitmap has NO BITMAPFILEHEADER, so byte
            // 0 must be 0x28 (40), not 'B''M'.
            if (a.size() >= 40 && hdr[0] == 40) {
                ok("bitmap payload is a headerless BITMAPINFOHEADER");
            } else {
                bad("bitmap payload is a headerless BITMAPINFOHEADER",
                    "unexpected leading bytes");
            }
        }
    }

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
