// Functional probe: Image must be able to show an RT_BITMAP RESOURCE.
//
// `Image::Options::resourceName` and `Image::SetImageResource()` are both
// documented, public API — and neither ever loaded anything. OnCreate only
// handled `filePath`, and the setter just recorded the name and dropped
// whatever was on screen, so a resource-backed Image was always blank.
//
// The render path is exercised here through a real bitmap compiled into the
// probe, which is the arrangement the documented API promises:
//
//   * a resource bitmap is a bare BITMAPINFOHEADER + pixels, NOT a .bmp
//     file (no BITMAPFILEHEADER), so GDI+ cannot open it directly;
//   * it must therefore be reassembled and go through a bitmap handle;
//   * a numeric resource id must resolve the same as a named one.
//
// The probe loads the resource via the SDK helper (white-box — the helper is
// in `detail`, and testing it directly is the only way to observe the
// decoding) and checks the decoded PIXELS, not merely that a handle exists.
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
} // namespace

// A 2x2 24-bit bitmap resource with four known colours:
//
//   (0,0) red   (1,0) green
//   (0,1) blue  (1,1) white
//
// Declared as a resource so FindResourceW can find it. The raw data is a
// BITMAPINFOHEADER followed by bottom-up rows padded to 4 bytes.
#pragma pack(push, 1)
struct ProbeBitmap {
    BITMAPINFOHEADER hdr;
    BYTE             pixels[16];   // 2 rows x 8 bytes (6 used + 2 padding)
};
#pragma pack(pop)

static const ProbeBitmap kProbeBmp = {
    /* biSize          */ sizeof(BITMAPINFOHEADER),
    /* biWidth         */ 2,
    /* biHeight        */ 2,
    /* biPlanes        */ 1,
    /* biBitCount      */ 24,
    /* biCompression   */ BI_RGB,
    /* biSizeImage     */ 16,
    /* biXPelsPerMeter */ 0,
    /* biYPelsPerMeter */ 0,
    /* biClrUsed       */ 0,
    /* biClrImportant  */ 0,
    {
        // Bottom row first: blue, white
        0xFF, 0x00, 0x00,  0xFF, 0xFF, 0xFF,  0x00, 0x00,
        // Top row: red, green
        0x00, 0x00, 0xFF,  0x00, 0xFF, 0x00,  0x00, 0x00
    }
};

int main() {
    Application app;

    // Hand the SDK a real resource. This is the stand-in for a .rc file:
    // the bytes above are exactly what the resource compiler emits for a
    // BITMAP statement.
    HRSRC hrsrc = ::FindResourceW(nullptr, L"PROBE_BMP", RT_BITMAP);
    if (!hrsrc) {
        std::printf("resource not embedded — see the .rc note below\n");
        return 77;   // skip
    }

    HINSTANCE hi = ::GetModuleHandleW(nullptr);
    auto img = detail::LoadBitmapResource(hi, L"PROBE_BMP");
    check(img != nullptr, "named RT_BITMAP resource loads");
    if (!img) { std::printf("\nDEFECT STILL PRESENT\n"); return 1; }

    check((int)img->GetWidth() == 2, "decoded width is the resource's 2 px");
    check((int)img->GetHeight() == 2, "decoded height is the resource's 2 px");

    // Verify the actual pixels. A loader that got the file header wrong
    // would still report the right size for some inputs, so reading a
    // colour back is what proves the decode.
    Gdiplus::Bitmap* bmp = static_cast<Gdiplus::Bitmap*>(img.get());
    Gdiplus::Color c;
    bool gotRed = bmp->GetPixel(0, 0, &c) == Gdiplus::Ok;
    check(gotRed && c.GetR() > 200 && c.GetG() < 60 && c.GetB() < 60,
          "top-left pixel decodes as red");
    Gdiplus::Color c2;
    bool gotGrn = bmp->GetPixel(1, 0, &c2) == Gdiplus::Ok;
    check(gotGrn && c2.GetG() > 200 && c2.GetR() < 60 && c2.GetB() < 60,
          "top-right pixel decodes as green");
    Gdiplus::Color c3;
    bool gotBlu = bmp->GetPixel(0, 1, &c3) == Gdiplus::Ok;
    check(gotBlu && c3.GetB() > 200 && c3.GetR() < 60 && c3.GetG() < 60,
          "bottom-left pixel decodes as blue (bottom-up row order)");

    // A numeric resource name must resolve the same way a named one does.
    // FindResourceW distinguishes the two by POINTER TYPE, so the loader has
    // to convert a digit string to MAKEINTRESOURCEW itself — a plain string
    // pointer would be looked up as the literal name "1" and miss.
    auto numeric = detail::LoadBitmapResource(hi, L"1");
    check(numeric != nullptr, "numeric resource id resolves");
    check(numeric && (int)numeric->GetWidth() == 2,
          "numeric-id image decodes to the right size");

    // A name that does not exist must return null, not a half-built image.
    auto missing = detail::LoadBitmapResource(hi, L"NO_SUCH_BITMAP_XYZ");
    check(missing == nullptr, "a missing resource yields no image");

    // ---- end to end: a live Image widget, driven only through public API --
    //
    // This is the part that was fully dead before: OnCreate ignored the
    // resource name, and SetImageResource() recorded the name without ever
    // loading it.
    auto imgW = std::make_unique<Image>(Image::Options{ .resourceName = L"PROBE_BMP" });
    Image* widget = imgW.get();
    auto root = std::make_unique<VStack>();
    root->Add(std::move(imgW));

    Window window;
    window.title = L"probe_image_resource";
    window.size = { 300, 300 };
    window.content = std::move(root);
    window.show(app);

    check(widget->gdiImage != nullptr, "Image built with Options{resourceName} has an image");

    // Swap to a DIFFERENT resource on a live widget.
    widget->SetImageResource(L"1");
    check(widget->gdiImage != nullptr, "SetImageResource() loads on a live widget");
    check(widget->resourceName == L"1" && widget->filePath.empty(),
          "SetImageResource() updates the model and clears filePath");

    // Clearing must actually clear.
    widget->SetImageResource(L"");
    check(widget->gdiImage == nullptr, "SetImageResource(L\"\") drops the image");

    std::printf("\n%s\n", failures ? "DEFECT STILL PRESENT" : "all checks passed");
    return failures ? 1 : 0;
}
