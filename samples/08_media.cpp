// ============================================================================
//  08_media — raster images and animations.
//
//  Purpose: exercise the two media widgets and the two size semantics the
//  SDK offers.
//
//  (1) Image
//      Renders a PNG / JPEG / BMP through GDI+, scaled to the widget's box
//      with high-quality bicubic filtering. The size is expressed in DIPs by
//      default, so the image scales with the monitor.
//
//  (2) Animate
//      The Win32 ANIMATE_CLASS control. It can only play UNCOMPRESSED
//      (BI_RGB) AVI files — a compressed AVI is refused silently, so the
//      sample ships an uncompressed one.
//
//  (3) physicalSize
//      A widget whose size should be read as raw PHYSICAL pixels instead of
//      DIPs. A raster asset that must not be upscaled is the canonical case:
//      a 64x64 icon stays 64x64 pixels on a 200%-DPI monitor.
//
//  What to look for:
//    * the checkerboard is drawn at the requested size and stays sharp
//    * the two 64-DIP images have the same size as the 64-physical-pixel
//      image on a 100%-DPI monitor, and differ on a scaled one
//    * the spinner animation loops
//    * "Swap the image" replaces the picture at runtime
// ============================================================================

#include "gui.hpp"

#include <cstdarg>
#include <cstdio>

namespace {

// The directory the executable lives in, so the sample finds its assets
// no matter what the current working directory is.
std::wstring ExeDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring path(buf, n);
    size_t slash = path.find_last_of(L'\\');
    if (slash == std::wstring::npos) slash = path.find_last_of(L'/');
    return (slash == std::wstring::npos) ? L"." : path.substr(0, slash);
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    using namespace gui;

    Application app{ ApplicationOptions{ .density = Density::Comfortable } };

    const std::wstring assets = ExeDir() + L"\\assets\\";
    const std::wstring pngPath = assets + L"checker.png";
    const std::wstring aviPath = assets + L"spinner.avi";

    // ── Status bar ────────────────────────────────────────────────────────
    auto status = std::make_unique<Statusbar>(Statusbar::Options{
        .parts = {
            { L"Media", 460.0 },
            { L"",      -1.0  },
        },
    });
    Statusbar* statusPtr = status.get();
    auto report = [statusPtr](const std::wstring& what) {
        statusPtr->SetPartText(0, what);
    };

    // ══════════════════════════════════════════════════════════════════════
    //  Part 1 — images at three different sizes
    // ══════════════════════════════════════════════════════════════════════
    auto root = std::make_unique<VStack>();
    root->spacing     = 10;
    root->paddingLeft = root->paddingRight = 12;
    root->paddingTop  = root->paddingBottom = 12;

    root->Add(Label{ Label::Options{
        .text = L"Images: the left two are sized in DIPs, the right one in physical pixels.",
    } });

    auto imageRow = std::make_unique<HStack>();
    imageRow->spacing = 12;

    // A 128-DIP image: it scales with the monitor's DPI.
    auto imgDip = std::make_unique<Image>(Image::Options{
        .filePath = pngPath,
    });
    imgDip->fixedWidth  = 128;
    imgDip->fixedHeight = 128;
    imageRow->Add(std::move(imgDip));

    // A second DIP-sized image, this time with a tooltip.
    auto imgTip = std::make_unique<Image>(Image::Options{
        .common = { .tooltip = L"a 96-DIP image with a tooltip" },
        .filePath = pngPath,
    });
    imgTip->fixedWidth  = 96;
    imgTip->fixedHeight = 96;
    imageRow->Add(std::move(imgTip));

    // The SAME picture, but sized in PHYSICAL pixels: 64x64 real pixels,
    // whatever the monitor's scale factor is.
    auto imgPhys = std::make_unique<Image>(Image::Options{
        .filePath = pngPath,
    });
    imgPhys->fixedWidth  = 64;
    imgPhys->fixedHeight = 64;
    imgPhys->physicalSize = true;
    imageRow->Add(std::move(imgPhys));

    root->Add(std::move(imageRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 2 — swapping the image at runtime
    // ══════════════════════════════════════════════════════════════════════
    //
    // SetImage() reloads the file through GDI+ and invalidates the control.
    // The widget keeps its layout box, so the surrounding layout does not
    // move.
    auto swapTarget = std::make_unique<Image>(Image::Options{
        .filePath = pngPath,
    });
    swapTarget->fixedWidth  = 120;
    swapTarget->fixedHeight = 120;
    Image* swapPtr = swapTarget.get();

    auto swapBtn = std::make_unique<Button>(Button::Options{ .text = L"Reload the image" });
    swapBtn->onClick.connect([swapPtr, pngPath, report](const ClickEvent&) {
        swapPtr->SetImage(pngPath);
        report(L"Image: reloaded from disk");
    });

    // Clearing the source leaves the widget blank: SetImage("") drops the
    // decoded image and repaints the widget as an empty box on the window
    // background.
    auto clearBtn = std::make_unique<Button>(Button::Options{ .text = L"Clear the image" });
    clearBtn->onClick.connect([swapPtr, report](const ClickEvent&) {
        swapPtr->SetImage(L"");
        report(L"Image: cleared");
    });

    auto swapRow = std::make_unique<HStack>();
    swapRow->spacing = 10;
    swapRow->Add(std::move(swapTarget));
    swapRow->Add(std::move(swapBtn));
    swapRow->Add(std::move(clearBtn));
    root->Add(std::move(swapRow));

    // ══════════════════════════════════════════════════════════════════════
    //  Part 3 — the animation
    // ══════════════════════════════════════════════════════════════════════
    //
    // `autoPlay` is a CREATION-time flag: it becomes the ACS_AUTOPLAY style
    // on the native control. Changing the field afterwards has no effect,
    // because the style is already baked into the window.
    root->Add(Label{ Label::Options{
        .text = L"Animate: an uncompressed (BI_RGB) AVI played by the Win32 animation control.",
    } });

    auto anim = std::make_unique<Animate>(Animate::Options{
        .filePath = aviPath,
        .autoPlay = true,
    });
    anim->fixedWidth  = 96;
    anim->fixedHeight = 96;
    root->Add(std::move(anim));

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"08 — Media";
    window.size    = { 860, 620 };
    window.minWidth  = 560;
    window.minHeight = 460;
    window.content = std::move(root);
    window.overlays.push_back(std::move(status));

    window.show(app);
    return app.Run();
}
