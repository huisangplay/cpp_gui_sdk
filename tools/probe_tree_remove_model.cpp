// Bug-hunt probe #9: removing a tree node does not leave the model
// naming a dead path.
//
// The tree view's bound value is the selected node's PATH — a string
// like "root/leaf". A path is stable across sibling insertions, which
// is why the model carries a path and not an index.
//
// But removing a node breaks the path: if "root/leaf" was selected and
// "leaf" is removed, the model still says "root/leaf" while no such
// node exists any more.
//
// The tree view suppresses the TVN_SELCHANGED that the deletion causes
// (it is the SDK's own edit, not a user action), so nothing corrects
// the model — and the next sync pushes the dead path back with
// SelectPath(), which clears the selection.
//
// The questions:
//
//   AN. Removing the SELECTED node clears the model.
//   AO. Removing a node ABOVE the selection keeps the model valid.
//   AP. The model and the widget agree after the removal.
#include "gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-72s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++failures;
}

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

void Pump(int ms) {
    MSG msg;
    for (int i = 0; i < ms / 10; ++i) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}
} // namespace

int main() {
    Application app;

    std::printf("=== AN. removing the selected node clears the model ===\n");
    {
        Window window;
        window.title = L"tree";
        window.size = { 400, 400 };
        auto root = std::make_unique<VStack>();

        Observable<std::wstring> obs;
        auto* tv = new TreeView_(TreeView_::Options{ .bindValue = &obs });
        tv->roots.push_back(TreeNode(L"root"));
        tv->roots[0].children.push_back(TreeNode(L"leaf"));
        root->Add(std::unique_ptr<TreeView_>(tv));
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        // Select the leaf.
        tv->SelectPath(L"root/leaf");
        Pump(200);
        check(obs.get() == L"root/leaf", "the model names the leaf");

        // Remove the leaf.
        HTREEITEM h = tv->GetRoot();
        HTREEITEM leaf = tv->GetChild(h);
        tv->RemoveNode(leaf);
        Pump(300);

        std::printf("  model=%s\n", Narrow(obs.get()).c_str());
        // The node is gone, so the path names nothing — the model must
        // not keep pointing at it.
        check(obs.get() != L"root/leaf",
              "the model does not name the removed node");    }

    std::printf("\n=== AO. removing a SIBLING keeps the selection ===\n");
    {
        Window window;
        window.title = L"tree2";
        window.size = { 400, 400 };
        auto root = std::make_unique<VStack>();

        Observable<std::wstring> obs;
        auto* tv = new TreeView_(TreeView_::Options{ .bindValue = &obs });
        tv->roots.push_back(TreeNode(L"root"));
        tv->roots[0].children.push_back(TreeNode(L"a"));
        tv->roots[0].children.push_back(TreeNode(L"b"));
        root->Add(std::unique_ptr<TreeView_>(tv));
        window.content = std::move(root);
        window.show(app);
        Pump(500);

        tv->SelectPath(L"root/b");
        Pump(200);
        check(obs.get() == L"root/b", "the model names \"root/b\"");

        // Remove the sibling "a" — "b" is untouched.
        HTREEITEM rootH = tv->GetRoot();
        HTREEITEM a = tv->GetChild(rootH);
        tv->RemoveNode(a);
        Pump(300);

        std::printf("  model=%s\n", Narrow(obs.get()).c_str());
        check(obs.get() == L"root/b",
              "the model still names \"root/b\"");
    }

    std::printf("\n=== AP. a model path that names nothing clears the selection ===\n");
    {
        // A path that names no node cannot be selected. Binding the
        // tree view applies the model's value straight away, and
        // SelectPath clears the model when the path names nothing — so
        // the model ends up saying "nothing selected", which is what
        // the screen shows.
        Observable<std::wstring> obs(L"root/ghost");
        TreeView_ tv(TreeView_::Options{ .bindValue = &obs });
        tv.roots.push_back(TreeNode(L"root"));
        std::printf("  model=%s\n", Narrow(obs.get()).c_str());
        check(obs.get().empty(),
              "the model is cleared when the path names no node");
    }

    std::printf("\n%s (%d failures)\n",
                failures == 0 ? "ALL OK" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
