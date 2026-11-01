// The stripper has to know the difference between a comment and the same
// characters inside a string. These are the cases where a naive
// pattern-matching stripper goes wrong.
//
// Each case is a snippet whose CORRECT stripped form is given. The
// snippet is written to a temp file, stripped, and compared.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>
#include <windows.h>

static bool g_allOk = true;

static void expect(const char* what, const std::string& src,
                   const std::string& want) {
    const char* inPath = "_strip_case_in.hpp";
    const char* outPath = "_strip_case_out.hpp";
    {
        std::ofstream f(inPath, std::ios::binary);
        f << src;
    }
    const std::string cmd =
        std::string("tools\\strip_comments.exe \"") + inPath + "\" \"" +
        outPath + "\" > nul 2>&1";
    if (std::system(cmd.c_str()) != 0) {
        std::printf("  [FAIL] %-34s (the stripper itself failed)\n", what);
        g_allOk = false;
        return;
    }
    std::ifstream f(outPath, std::ios::binary);
    std::string got((std::istreambuf_iterator<char>(f)),
                    std::istreambuf_iterator<char>());
    std::remove(inPath);
    std::remove(outPath);
    // std::remove does not clear the read-only bit on Windows, and the
    // stripper's output can inherit it. Make sure the file is really gone
    // so the next run starts clean.
    ::SetFileAttributesA(inPath, FILE_ATTRIBUTE_NORMAL);
    ::SetFileAttributesA(outPath, FILE_ATTRIBUTE_NORMAL);
    std::remove(inPath);
    std::remove(outPath);

    // The stripper drops trailing whitespace and blank lines, so compare
    // against the expected text the same way.
    auto norm = [](std::string s) {
        std::string out;
        std::istringstream in(s);
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t'))
                line.pop_back();
            if (!line.empty()) { out += line; out += '\n'; }
        }
        return out;
    };
    const std::string g = norm(got), w = norm(want);
    if (g == w) {
        std::printf("  [ ok ] %-34s\n", what);
    } else {
        std::printf("  [FAIL] %-34s\n", what);
        std::printf("         want: %s\n", w.c_str());
        std::printf("         got : %s\n", g.c_str());
        g_allOk = false;
    }
}

int main() {
    std::printf("strip_comments edge cases\n");

    expect("a // inside a string literal",
           "const char* u = L\"http://example.com\";\n",
           "const char* u = L\"http://example.com\";\n");

    expect("a /* inside a string literal",
           "const char* s = \"a /* b */ c\";\n",
           "const char* s = \"a /* b */ c\";\n");

    expect("a // inside a char literal",
           "char q = '/';  // a real comment\n",
           "char q = '/';\n");

    expect("a raw string holding a comment",
           "const char* r = R\"delim(a // b /* c */ d)delim\";\n",
           "const char* r = R\"delim(a // b /* c */ d)delim\";\n");

    expect("a raw string spanning lines",
           "const char* r = R\"(one\ntwo // three)xyz\";\nint after = 1;\n",
           "const char* r = R\"(one\ntwo // three)xyz\";\nint after = 1;\n");

    expect("an escaped quote inside a string",
           "const char* s = \"a\\\"b // c\";\n",
           "const char* s = \"a\\\"b // c\";\n");

    expect("a division is not a comment",
           "int half = total / 2;\n",
           "int half = total / 2;\n");

    expect("a trailing comment loses only the comment",
           "int x = 1; // set x\n",
           "int x = 1;\n");

    expect("a comment-only line disappears",
           "// nothing here\nint y = 2;\n",
           "int y = 2;\n");

    expect("a block comment on its own line disappears",
           "int a = 1;\n/* middle */\nint b = 2;\n",
           "int a = 1;\nint b = 2;\n");

    expect("a multi-line block comment disappears",
           "int a = 1;\n/* one\n   two\n   three */\nint b = 2;\n",
           "int a = 1;\nint b = 2;\n");

    expect("a preprocessor directive keeps its text",
           "#define X 1\n#if defined(X)\nint z = X;\n#endif\n",
           "#define X 1\n#if defined(X)\nint z = X;\n#endif\n");

    expect("a // after a preprocessor directive",
           "#define X 1  // the value\nint y = X;\n",
           "#define X 1  // the value\nint y = X;\n");

    expect("a // inside a disabled #if block",
           "#if 0\n// this is not a comment to the preprocessor\n#endif\n",
           "#if 0\n#endif\n");

    expect("nested #if nesting survives",
           "#if A\n#if B\nint q = 1;\n#endif\n#endif\n",
           "#if A\n#if B\nint q = 1;\n#endif\n#endif\n");

    expect("a // inside a macro body",
           "#define LOG(x) do { print(x); } // log it\n",
           "#define LOG(x) do { print(x); } // log it\n");

    expect("an empty line disappears",
           "int a = 1;\n\n\nint b = 2;\n",
           "int a = 1;\nint b = 2;\n");

    expect("a line with only whitespace disappears",
           "int a = 1;\n   \n\t\nint b = 2;\n",
           "int a = 1;\nint b = 2;\n");

    std::printf("\n%s\n", g_allOk ? "all cases pass" : "SOME CASES FAILED");
    return g_allOk ? 0 : 1;
}
