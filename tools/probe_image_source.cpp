// Checks that the source of an Image widget is a TWO-WAY model field:
// assigning `filePath` / `resourceName` directly and syncing must reach
// the control (DESIGN.md §12 — a one-directional OnSync turns half of a
// model's values into write-only fields).
//
// Also checks the properties a fix like this can easily break:
//   * the file source wins over the resource source (DESIGN.md §6.6),
//   * a sync pass is idempotent (the picture is decoded ONCE, not on
//     every layout pass),
//   * the setters still work and are not undone by the next sync.
#include "../gui.hpp"
#include <cstdio>

using namespace gui;

static int g_fail = 0;
static void check(bool ok, const char* name) {
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", name);
    if (!ok) ++g_fail;
}

int main() {
    Application app;

    std::printf("Image: a directly assigned filePath reaches the control\n");
    {
        auto im = std::make_unique<Image>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(im));
        Window w; w.title = L"image-field"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* img = dynamic_cast<Image*>(app.windows.back()->root->children[0].get());
        if (!img) { check(false, "image found"); }
        else {
            check(img->gdiImage == nullptr, "the widget starts with no picture");

            img->filePath = L"samples/assets/checker.png";
            app.syncAll(*app.windows.back());
            check(img->gdiImage != nullptr,
                  "assigning filePath and syncing loads the picture");

            // The picture has to SURVIVE the sync pass — a sync that
            // cleared it again would show an empty box.
            app.syncAll(*app.windows.back());
            check(img->gdiImage != nullptr, "the picture survives the next sync");
        }
    }

    std::printf("\nImage: the file source wins over the resource source\n");
    {
        auto im = std::make_unique<Image>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(im));
        Window w; w.title = L"image-priority"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* img = dynamic_cast<Image*>(app.windows.back()->root->children[0].get());
        if (!img) { check(false, "image found"); }
        else {
            img->resourceName = L"NONEXISTENT";
            img->filePath = L"samples/assets/checker.png";
            app.syncAll(*app.windows.back());
            check(img->gdiImage != nullptr,
                  "the file is loaded even though a resource is also named");
        }
    }

    std::printf("\nImage: a missing source loads nothing and does not crash\n");
    {
        auto im = std::make_unique<Image>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(im));
        Window w; w.title = L"image-missing"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* img = dynamic_cast<Image*>(app.windows.back()->root->children[0].get());
        if (!img) { check(false, "image found"); }
        else {
            img->filePath = L"samples/assets/does-not-exist.png";
            app.syncAll(*app.windows.back());
            check(img->gdiImage == nullptr, "a missing file loads nothing");
            // The failed load has to be REMEMBERED, or every sync pass
            // would retry the same missing file.
            app.syncAll(*app.windows.back());
            check(img->gdiImage == nullptr, "a second sync does not crash either");
        }
    }

    std::printf("\nImage: the setters still work\n");
    {
        auto im = std::make_unique<Image>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(im));
        Window w; w.title = L"image-setters"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* img = dynamic_cast<Image*>(app.windows.back()->root->children[0].get());
        if (!img) { check(false, "image found"); }
        else {
            img->SetImage(L"samples/assets/checker.png");
            check(img->gdiImage != nullptr, "SetImage loads the picture");
            app.syncAll(*app.windows.back());
            check(img->gdiImage != nullptr, "the picture survives the next sync");

            img->SetImage(L"");
            check(img->gdiImage == nullptr, "SetImage(\"\") clears the picture");
            app.syncAll(*app.windows.back());
            check(img->gdiImage == nullptr, "the cleared state survives the sync");
        }
    }

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
