// Check that every OnWin32Message override obeys the SDK's contract.
//
// The contract, as the call sites use it:
//
//     if (sender && sender->OnWin32Message(h, m, w, l) == 0) return 0;
//     return DefWindowProcW(h, m, w, l);
//
// So 0 means "handled" and anything else means "not handled" (fall
// through to DefWindowProcW). The BASE class returns 1 for "not
// handled".
//
// A widget that returns 0 for a message it did NOT handle swallows the
// message: the control never gets its default processing, so it stops
// painting, stops reacting to the keyboard, or loses its default
// behaviour. That is invisible in a compile and obvious in a screenshot.
//
// This walks every override's body and reports the return values it can
// find. It is a source-level check, so it does not need a window.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

static std::string slurp(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
}

// Find "inline LRESULT <Class>::OnWin32Message" and collect the return
// statements inside that function's body (brace-matched).
static bool collectReturns(const std::string& src, const std::string& cls,
                           std::vector<std::string>* out) {
    const std::string sig = "inline LRESULT " + cls + "::OnWin32Message";
    const size_t at = src.find(sig);
    if (at == std::string::npos) return false;
    // The body starts at the first '{' after the signature.
    size_t brace = src.find('{', at);
    if (brace == std::string::npos) return false;
    int depth = 0;
    size_t i = brace;
    const size_t n = src.size();
    for (; i < n; ++i) {
        if (src[i] == '{') ++depth;
        else if (src[i] == '}') {
            --depth;
            if (depth == 0) { ++i; break; }
        } else if (depth == 1 && src.compare(i, 7, "return ") == 0) {
            size_t eol = src.find('\n', i);
            if (eol == std::string::npos) eol = n;
            std::string r = src.substr(i + 7, eol - i - 7);
            while (!r.empty() && (r.back() == '\r' || r.back() == ' ')) r.pop_back();
            out->push_back(r);
        }
    }
    return true;
}

int main(int argc, char** argv) {
    const char* path = (argc > 1) ? argv[1] : "gui.hpp";
    const std::string src = slurp(path);

    const char* classes[] = {
        "Widget", "ScrollView_", "Button", "Edit", "Label", "Checkbox", "Radio",
        "ComboBox_", "ListBox_", "ListView_", "TreeView_", "TabControl_",
        "Slider", "Scrollbar_", "Hotkey", "DateTimePicker", "IpAddress_",
        "MonthCalendar_", "Toolbar_", "RichEdit_", "Progress", "Statusbar_",
        "Rebar_", "Pager_", "Animate_", "MenuBar_",
    };

    std::printf("OnWin32Message return values (0 = handled, other = not handled)\n");

    int problems = 0;
    for (const char* c : classes) {
        std::vector<std::string> rets;
        if (!collectReturns(src, c, &rets)) {
            std::printf("  [ ?? ] %-16s (not found)\n", c);
            ++problems;
            continue;
        }
        // Every return value must be a constant 0 or a constant 1.
        // Anything else is a computed value the contract cannot vouch for.
        bool ok = true;
        std::string detail;
        for (const std::string& r : rets) {
            // Strip a leading "/* ... */" comment.
            std::string v = r;
            const size_t c0 = v.find("/*");
            if (c0 != std::string::npos) {
                const size_t c1 = v.find("*/", c0);
                v = (c1 == std::string::npos) ? v.substr(c0)
                                              : v.substr(c1 + 2);
            }
            // Keep only up to a ';' or a comment.
            const size_t sc = v.find(';');
            if (sc != std::string::npos) v = v.substr(0, sc);
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
            // Drop a trailing line comment.
            const size_t lc = v.find("//");
            if (lc != std::string::npos) v = v.substr(0, lc);
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
            // A return value may be a constant 0 (handled) or 1 (not
            // handled), or it may be a FORWARD to the base class:
            //
            //     return Widget::OnWin32Message(h, m, w, l);
            //
            // which is the correct way to say "I do not handle this, ask
            // my base class" — and the base returns 1, so the contract
            // holds.
            if (v == "0" || v == "1") continue;
            if (v.find("Widget::OnWin32Message") != std::string::npos) continue;
            ok = false;
            detail = v;
            break;
        }
        std::printf("  [%s] %-16s %zu return(s)", ok ? " ok " : "FAIL",
                    c, rets.size());
        if (!ok) { std::printf("  <- non-constant: %s", detail.c_str()); ++problems; }
        std::printf("\n");
    }

    std::printf("\n%s\n", problems ? "SOME OVERRIDES BREAK THE CONTRACT"
                                    : "every override obeys the contract");
    return problems ? 1 : 0;
}
