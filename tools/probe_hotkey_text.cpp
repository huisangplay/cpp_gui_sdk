// Bug-hunt probe #5: hotkey text parsing and formatting.
//
// The hotkey model is a TEXT string ("Ctrl+Shift+A"). Two functions
// have to agree on that text:
//
//   * `FormatHotkey` turns a (modifiers, vkey) pair into text.
//   * `ParseHotkey` turns text back into a (modifiers, vkey) pair.
//
// If they disagree, a bound hotkey round-trips to a DIFFERENT string
// than it started with — the model silently rewrites itself the first
// time the control syncs.
//
// The suspects:
//
//   Y. `ParseHotkey` uses `_wtoi` on the F-key suffix, so "F1abc"
//      parses as F1 instead of being rejected.
//   Z. `ParseHotkey` accepts only F1..F18, but `FormatHotkey` can
//      EMIT F19..F24 (the whole 0x70..0x87 range), so a hotkey that
//      arrives as "F20" cannot be parsed back — and one that starts as
//      a raw vkey gets rewritten to something the parser rejects.
//   AA. A key like "+" (the plus sign) cannot be expressed: it is the
//      separator.
#include "gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-70s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

// printf has no %ls on the MinGW runtime this probe builds with, so the
// wide strings are converted explicitly.
std::string Narrow(const std::wstring& s) {
    if (s.empty()) return "(empty)";
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(),
                                        (int)s.size(), nullptr, 0,
                                        nullptr, nullptr);
    std::string out((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(),
                          out.data(), n, nullptr, nullptr);
    return out;
}
} // namespace

int main() {
    std::printf("=== Y. a malformed F-key is rejected ===\n");
    {
        WORD m = 0xFFFF, v = 0xFFFF;
        bool ok = detail::ParseHotkey(L"F1abc", m, v);
        std::printf("  ParseHotkey(\"F1abc\") -> %d (m=%u v=%u)\n", (int)ok, m, v);
        check(!ok, "\"F1abc\" is rejected");
    }
    {
        WORD m = 0xFFFF, v = 0xFFFF;
        bool ok = detail::ParseHotkey(L"F1", m, v);
        std::printf("  ParseHotkey(\"F1\") -> %d (m=%u v=%u)\n", (int)ok, m, v);
        check(ok, "\"F1\" parses");
        check(v == 0x70, "\"F1\" is VK_F1");
    }
    {
        // The same looseness for a numeric suffix.
        WORD m = 0xFFFF, v = 0xFFFF;
        bool ok = detail::ParseHotkey(L"12", m, v);
        std::printf("  ParseHotkey(\"12\") -> %d\n", (int)ok);
        // "12" is two characters, so it is not a single char; it is not
        // a named key and not an F-key — it must be rejected.
        check(!ok, "\"12\" is rejected");
    }

    std::printf("\n=== Z. every key FormatHotkey emits can be parsed back ===\n");
    {
        // Walk the whole range FormatHotkey can spell and check the
        // round trip.
        int bad = 0;
        for (WORD v = 1; v < 256; ++v) {
            const std::wstring text = detail::FormatHotkey(0, v);
            if (text.empty()) continue;
            WORD m2 = 0xFFFF, v2 = 0xFFFF;
            if (!detail::ParseHotkey(text, m2, v2) || v2 != v) {
                if (bad < 12) {
                    std::printf("  vkey=%u -> \"%s\" -> %s (v=%u)\n",
                                v, Narrow(text).c_str(),
                                detail::ParseHotkey(text, m2, v2) ? "parsed" : "REJECTED",
                                v2);
                }
                ++bad;
            }
        }
        std::printf("  %d keys did not round-trip\n", bad);
        check(bad == 0, "every spelled key parses back to itself");
    }

    std::printf("\n=== Z2. F19..F24 are accepted (FormatHotkey can emit them) ===\n");
    {
        WORD m = 0, v = 0;
        bool ok = detail::ParseHotkey(L"F20", m, v);
        std::printf("  ParseHotkey(\"F20\") -> %d (v=0x%X)\n", (int)ok, v);
        check(ok, "\"F20\" parses");
        check(v == 0x70 + 19, "\"F20\" is VK_F20");
    }

    std::printf("\n=== AA. the plus key cannot be a key part ===\n");
    {
        // "+" is the separator, so it cannot be the key itself.
        // This is a DOCUMENTED limitation, not a bug — the check just
        // pins the behaviour so a change to it is noticed.
        WORD m = 0, v = 0;
        bool ok = detail::ParseHotkey(L"+", m, v);
        std::printf("  ParseHotkey(\"+\") -> %d\n", (int)ok);
        check(!ok, "\"+\" alone is rejected");
    }

    std::printf("\n=== AB. modifiers survive a round trip ===\n");
    {
        const wchar_t* texts[] = {
            L"Ctrl+A", L"Ctrl+Alt+Shift+Win+F5", L"Alt+Del", L"Ctrl+Shift+Z",
        };
        for (const wchar_t* t : texts) {
            WORD m = 0, v = 0;
            bool ok = detail::ParseHotkey(t, m, v);
            const std::wstring back = detail::FormatHotkey(m, v);
            std::printf("  \"%s\" -> m=%u v=0x%X -> \"%s\"\n", Narrow(t).c_str(),
                        m, v, Narrow(back).c_str());
            check(ok && back == t, "the modifier string round-trips");
        }
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}

