// check_manifest.cpp -- read an EXE's RT_MANIFEST resource and report on it.
//
// This is a DATA-ONLY inspection: the image is opened with
// LOAD_LIBRARY_AS_DATAFILE, so no code in the target is ever executed.
//
//   check_manifest <exe> [exe ...]
//
// For each image it prints the manifest that the Windows loader would
// actually find (RT_MANIFEST, id 1 = CREATEPROCESS_MANIFEST_RESOURCE_ID)
// and flags the two properties that matter for this SDK:
//   * ComCtl32 v6 dependency  -> modern visual styles
//   * Per-Monitor-V2 DPI       -> per-monitor scaling

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

static std::wstring widen(const char* s) {
    if (!s) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}

static bool contains(const std::string& hay, const char* needle) {
    return hay.find(needle) != std::string::npos;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: check_manifest <exe> [exe ...]\n");
        return 2;
    }

    int bad = 0;
    for (int a = 1; a < argc; ++a) {
        std::wstring path = widen(argv[a]);

        HMODULE mod = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
        if (!mod) {
            printf("%-28s  CANNOT OPEN (error %lu)\n", argv[a], GetLastError());
            ++bad;
            continue;
        }

        HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(24));
        if (!res) {
            printf("%-28s  NO MANIFEST at id 1\n", argv[a]);
            ++bad;
            FreeLibrary(mod);
            continue;
        }

        DWORD size = SizeofResource(mod, res);
        HGLOBAL hmem = LoadResource(mod, res);
        const char* data = static_cast<const char*>(LockResource(hmem));
        std::string xml(data, size);

        bool v6  = contains(xml, "Common-Controls");
        bool dpi = contains(xml, "PerMonitorV2");
        // The first line of the manifest identifies whose it is.
        size_t p = xml.find("name=");
        std::string who = (p != std::string::npos) ? xml.substr(p, 60) : std::string("?");

        printf("%-28s  %5lu bytes  ComCtl32v6=%s  PerMonitorV2=%s\n",
               argv[a], size, v6 ? "yes" : "NO ", dpi ? "yes" : "NO ");
        if (!v6 || !dpi) {
            printf("    -> %s\n", who.c_str());
            ++bad;
        }

        FreeLibrary(mod);
    }

    if (bad) {
        printf("\n%d image(s) are missing a required manifest property.\n", bad);
        return 1;
    }
    printf("\nAll images carry the expected manifest.\n");
    return 0;
}
