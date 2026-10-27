// Probe: Edit::GetLine must agree with the control's own EM_GETLINE.
//
// GetLine used to read into a FIXED 1024-wchar buffer with the limit
// written as 1023:
//
//     wchar_t buf[1024]{};
//     int lineLimit = 1023;
//     memcpy(buf, &lineLimit, sizeof(lineLimit));
//     n = SendMessageW(hwnd, EM_GETLINE, line, buf);
//
// EM_GETLINE copies at most `limit` characters. So a line the control
// reports as 1024 characters long came back as 1023 — the LAST character
// was silently dropped, and the caller had no way to tell.
//
// The limit is now derived from the line's real length (EM_LINELENGTH), so
// the buffer is always big enough.
//
// NOTE on what is and is not an SDK defect: a multiline EDIT control caps
// a single line at 1024 characters — verified against a RAW Win32 edit
// with no SDK involved, which wraps a 3000-character line into 1024/1024/956
// chunks exactly the same way. That is the CONTROL's line model, not
// something the SDK imposes, and no buffer size can work around it.
//
// What this probe pins down is the SDK's own contract: GetLine returns
// exactly what EM_GETLINE returns, with nothing added and nothing lost.
#include "gui.hpp"
#include <cstdio>
#include <vector>

using namespace gui;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// The control's own answer, read with a generous buffer.
std::wstring RawGetLine(HWND h, int line) {
    std::vector<wchar_t> buf(8192, L'\0');
    int limit = (int)buf.size() - 1;
    std::memcpy(buf.data(), &limit, sizeof(limit));
    const int n = (int)::SendMessageW(h, EM_GETLINE, (WPARAM)line, (LPARAM)buf.data());
    if (n < 0) return {};
    return std::wstring(buf.data(), (size_t)n);
}
} // namespace

int main() {
    Application app;

    // Lines of increasing length, each well under the control's own limit,
    // plus one that lands exactly on it.
    std::wstring content;
    const int lens[] = { 1, 10, 100, 511, 512, 1000, 1023, 1024 };
    for (int i = 0; i < (int)(sizeof(lens) / sizeof(lens[0])); ++i) {
        content += std::wstring((size_t)lens[i], (wchar_t)('A' + i));
        content += L"\r\n";
    }

    auto edit = std::make_unique<Edit>(Edit::Options{ .text = content, .multiline = true });
    Edit* e = edit.get();

    auto root = std::make_unique<VStack>();
    root->Add(std::move(edit));

    Window window;
    window.title = L"probe_edit_getline";
    window.size = { 900, 500 };
    window.content = std::move(root);
    window.show(app);

    if (!e->hwnd) { std::printf("no edit\n"); return 1; }
    check(e->LineCount() > 0, "the edit has lines");

    // Every line must come back EXACTLY as the control reports it.
    bool allAgree = true;
    for (int i = 0; i < e->LineCount(); ++i) {
        const std::wstring raw = RawGetLine(e->hwnd, i);
        const std::wstring got = e->GetLine(i);
        if (raw != got) {
            std::printf("  line %d: raw=%d chars, GetLine=%d chars  MISMATCH\n",
                        i, (int)raw.size(), (int)got.size());
            allAgree = false;
        }
    }
    check(allAgree, "GetLine returns exactly what EM_GETLINE returns");

    // The line the control reports as 1024 characters long must come back
    // with all 1024 characters. The old fixed buffer lost the last one.
    const std::wstring full = e->GetLine(7);
    std::printf("  the 1024-char line came back as %d chars\n", (int)full.size());
    check(full.size() == 1024, "a full-length line keeps its last character");

    // And the model still holds the text that was set.
    int len = (int)::SendMessageW(e->hwnd, WM_GETTEXTLENGTH, 0, 0);
    std::vector<wchar_t> buf((size_t)len + 1, L'\0');
    ::SendMessageW(e->hwnd, WM_GETTEXT, (WPARAM)buf.size(), (LPARAM)buf.data());
    const std::wstring back(buf.data(), (size_t)len);
    check(back == e->text, "the edit's text round-trips unchanged");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
