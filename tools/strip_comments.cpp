// Strip comments and blank lines from a C++ header, keeping the result
// equivalent in behaviour (i.e. still compiles and runs the same).
//
// What it does, in order:
//
//   1. Tokenizes the source, tracking string literals, character literals,
//      raw strings and comments. Only real comments are removed; a "//"
//      inside a string literal stays.
//
//   2. Removes `//` line comments and `/* */` block comments. A block
//      comment that is the ONLY thing on a line leaves the line empty
//      (the line is dropped later as a blank).
//
//   3. Removes trailing whitespace from every line.
//
//   4. Drops lines that are empty after all of the above.
//
//   5. Keeps the preprocessor's view intact: a `#if`/`#else`/`#endif`
//      block keeps its directives verbatim, so the nesting survives.
//
// A `//` comment that follows a code line on the SAME line is dropped
// together with the line's tail, but the code before it stays.
//
// ---------------------------------------------------------------------------
// Why this is a lexer and not a regexp
// ---------------------------------------------------------------------------
//
// The naive way to strip comments is to look for `//` and `/*`. That breaks
// on every construct where those two characters are not a comment:
//
//     const char* url = L"http://example.com";   // the `//` is a URL
//     const char* s   = "a /* b */ c";           // the `/*` is text
//     int half = total / 2;                      // the `/` is a division
//     const char* r  = R"(a // b)";               // the `//` is text
//
// Each of those would eat real code, and the result would either fail to
// compile or -- worse -- compile into something that behaves differently.
//
// So the scanner tracks four states: in a string, in a character literal,
// in a raw string, in a block comment. Only the last one is a comment.
//
// ---------------------------------------------------------------------------
// Why the scanner runs over the WHOLE FILE, not line by line
// ---------------------------------------------------------------------------
//
// A raw string literal may span lines:
//
//     const char* r = R"(one
//     two // three)xyz";
//
// A line-by-line scanner cannot find the terminator `)xyz"` on the first
// line, so it would treat the rest of the file as raw-string content and
// silently drop it. The scanner therefore runs over the whole text and
// only *reports* where the lines are.
//
// ---------------------------------------------------------------------------
// Why the preprocessor directives are copied verbatim
// ---------------------------------------------------------------------------
//
// The preprocessor does not understand `//`. A `#define X 1 // note` has
// the `// note` as part of the macro's replacement list, and a `//` inside
// an `#if 0` block is not a comment to the preprocessor at all.
//
// Worse: commenting out a directive would unbalance the `#if`/`#endif`
// nesting and break the whole file.
//
// So a line whose first non-blank character is `#` is copied exactly as it
// is -- including its indentation, which is the only thing that keeps an
// `#if`/`#else`/`#endif` block readable.
//
// ---------------------------------------------------------------------------
// Usage
// ---------------------------------------------------------------------------
//
//     strip_comments <input.hpp> <output.hpp>
//
// The output is the stripped header. `build_min_header.bat` drives this
// and then checks that the result still compiles.

#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

// One piece of the scan.
enum class State {
    Code,        // ordinary code
    InBlock,     // inside a /* ... */ comment
    InString,    // inside a "..." literal
    InChar,      // inside a '...' literal
    InRawString, // inside a R"delim( ... )delim" literal
};

// The scanner's carried state.
struct Scanner {
    State state = State::Code;
    // The terminator of the raw string being scanned, e.g. `)xyz"`.
    std::string rawTerminator;
};

// Find the end of a raw string literal starting at `i` (which points at the
// `R`). Returns the index just past the literal's closing quote, or
// std::string::npos if the literal is not terminated.
//
// The delimiter is up to 16 characters and may not contain a quote, a
// paren, or a backslash.
size_t scanRawString(const std::string& s, size_t i, std::string& terminator) {
    size_t d = i + 2;
    std::string delim;
    while (d < s.size() && s[d] != '(' && delim.size() < 16 &&
           s[d] != '"' && s[d] != '\\') {
        delim.push_back(s[d]);
        ++d;
    }
    if (d >= s.size() || s[d] != '(') return std::string::npos;
    terminator = ")" + delim + "\"";
    const size_t end = s.find(terminator, d + 1);
    if (end == std::string::npos) return std::string::npos;
    return end + terminator.size();
}

// Scan the whole source, producing the code with the comments removed.
//
// The result keeps the original line structure: a newline is emitted for
// every newline in the input, so the line numbers of the code do not move.
// (Blank lines are dropped later, which DOES move them -- but only the
// blank ones.)
void stripAll(const std::string& src, std::string& out) {
    out.clear();
    out.reserve(src.size());
    Scanner sc;
    const size_t n = src.size();
    size_t i = 0;
    while (i < n) {
        const char c = src[i];
        switch (sc.state) {
        case State::InBlock:
            if (c == '*' && i + 1 < n && src[i + 1] == '/') {
                sc.state = State::Code;
                i += 2;
            } else {
                if (c == '\n') out.push_back('\n');
                ++i;
            }
            break;

        case State::InString:
        case State::InChar: {
            out.push_back(c);
            const char quote = (sc.state == State::InString) ? '"' : '\'';
            if (c == '\\' && i + 1 < n) {
                out.push_back(src[i + 1]);
                i += 2;
                continue;
            }
            if (c == quote) { sc.state = State::Code; ++i; continue; }
            ++i;
            break;
        }

        case State::InRawString: {
            // The terminator is matched verbatim; nothing inside a raw
            // string is special, not even a backslash.
            if (src.compare(i, sc.rawTerminator.size(), sc.rawTerminator) == 0) {
                out.append(sc.rawTerminator);
                i += sc.rawTerminator.size();
                sc.state = State::Code;
                continue;
            }
            if (c == '\n') out.push_back('\n');
            ++i;
            break;
        }

        case State::Code:
            if (c == '/' && i + 1 < n && src[i + 1] == '/') {
                // A line comment runs to the end of the line. The newline
                // itself is kept -- it is the line's terminator.
                while (i < n && src[i] != '\n') ++i;
                continue;
            }
            if (c == '/' && i + 1 < n && src[i + 1] == '*') {
                sc.state = State::InBlock;
                i += 2;
                continue;
            }
            if (c == '"') { sc.state = State::InString; out.push_back(c); ++i; continue; }
            if (c == '\'') { sc.state = State::InChar; out.push_back(c); ++i; continue; }
            if (c == 'R' && i + 1 < n && src[i + 1] == '"') {
                std::string term;
                const size_t end = scanRawString(src, i, term);
                if (end != std::string::npos) {
                    out.append(src, i, end - i);
                    i = end;
                    continue;
                }
                // Not a raw string after all -- fall through and treat the
                // `R` as ordinary code.
            }
            out.push_back(c);
            ++i;
            break;
        }
    }
    if (sc.state == State::InBlock) {
        std::fprintf(stderr, "warning: file ends inside a block comment\n");
    }
}

// Is this line a preprocessor directive?
//
// The preprocessor's own rule is that a directive is a `#` that is the
// first non-whitespace character on a line. A `#` in the middle of a line
// is not a directive (it is a stray character, or it is inside a macro
// body), and it must not be treated as one.
bool isDirective(const std::string& line) {
    const size_t ws = line.find_first_not_of(" \t");
    return ws != std::string::npos && line[ws] == '#';
}

// Trim the trailing whitespace of a line.
void trimTrailing(std::string& s) {
    while (!s.empty() &&
           std::isspace(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: strip_comments <in.hpp> <out.hpp>\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    if (!in) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
    const std::string src((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());

    std::string stripped;
    stripAll(src, stripped);

    // Split the stripped text into lines.
    std::vector<std::string> lines;
    {
        size_t pos = 0;
        while (pos <= stripped.size()) {
            const size_t eol = stripped.find('\n', pos);
            if (eol == std::string::npos) {
                if (pos < stripped.size()) lines.push_back(stripped.substr(pos));
                break;
            }
            lines.push_back(stripped.substr(pos, eol - pos));
            pos = eol + 1;
        }
    }

    // A preprocessor directive is copied verbatim. To do that, the
    // directive's line has to be matched back to the ORIGINAL text --
    // the stripped text may have had its indentation changed by the
    // removal of a preceding comment.
    std::vector<std::string> original;
    {
        size_t pos = 0;
        while (pos <= src.size()) {
            const size_t eol = src.find('\n', pos);
            if (eol == std::string::npos) {
                if (pos < src.size()) original.push_back(src.substr(pos));
                break;
            }
            original.push_back(src.substr(pos, eol - pos));
            pos = eol + 1;
        }
    }

    std::ofstream o(argv[2], std::ios::binary);
    if (!o) { std::fprintf(stderr, "cannot write %s\n", argv[2]); return 2; }

    size_t emitted = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string line = lines[i];
        // A directive keeps its original spelling -- including the
        // trailing comment, which the preprocessor treats as part of the
        // line.
        if (isDirective(line) && i < original.size()) {
            line = original[i];
        }
        trimTrailing(line);
        if (line.empty()) continue;          // blank (or comment-only)
        if (emitted) o << '\n';
        o << line;
        ++emitted;
    }

    std::fprintf(stderr, "%s: %zu lines -> %zu lines\n",
                 argv[1], original.size(), emitted);
    return 0;
}
