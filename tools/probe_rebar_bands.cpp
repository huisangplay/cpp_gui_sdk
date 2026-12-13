// Rebar_::bands — the model must reach the native rebar.
//
// `bands` is a PUBLIC vector, so a caller can replace it wholesale. It used
// to be a write-only field: the "how many bands have been inserted" counter
// only ever counted FORWARD, so a replaced band list left the native rebar
// showing the OLD bands and the new ones were never inserted at all.
//
// Measured before the fix:
//
//     initial band count = 1
//     after replacing bands: native band count = 1 (model has 2)
//     after removing a band:  native band count = 1 (model has 1)

#include "../gui.hpp"
#include <cstdio>
#include <string>

using namespace gui;

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what) {
    if (ok) { ++g_pass; std::printf("  ok      %s\n", what); }
    else    { ++g_fail; std::printf("  FAILED  %s\n", what); }
}

static int BandCount(HWND rb) {
    return (int)::SendMessageW(rb, RB_GETBANDCOUNT, 0, 0);
}

// How many child windows the rebar has.
//
// A band's child is parented to the rebar, not to the band, so
// RB_DELETEBAND does NOT destroy it — the window survives the band's
// removal as an orphan.
static int ChildCount(HWND parent) {
    int n = 0;
    ::EnumChildWindows(parent, [](HWND, LPARAM lp) -> BOOL {
        ++*reinterpret_cast<int*>(lp);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&n));
    return n;
}

// A band with a labelled child, so the native band has something to host.
static RebarBand MakeBand(const std::wstring& title, const std::wstring& label) {
    RebarBand b;
    b.title = title;
    auto lbl = std::make_unique<Label>();
    lbl->text = label;
    b.child = std::move(lbl);
    b.initialCx = 150;
    return b;
}

int main() {
    Application app;

    auto rb = std::make_unique<Rebar_>();
    rb->bands.push_back(MakeBand(L"One", L"first"));

    auto root = std::make_unique<VStack>();
    root->Add(std::move(rb));
    Window w; w.title = L"rb"; w.size = { 600, 300 }; w.content = std::move(root);
    w.show(app);
    auto* v = dynamic_cast<Rebar_*>(app.windows.back()->root->children[0].get());

    check(BandCount(v->hwnd) == 1,
          "the rebar starts with the one band from the model");

    // Replace the bands wholesale: two instead of one.
    {
        std::vector<RebarBand> fresh;
        fresh.push_back(MakeBand(L"Band0", L"band 0"));
        fresh.push_back(MakeBand(L"Band1", L"band 1"));
        v->bands = std::move(fresh);
    }
    app.syncAll(*app.windows.back());
    check(BandCount(v->hwnd) == 2,
          "assigning `bands` reaches the native rebar (RB_GETBANDCOUNT == 2)");

    // Remove one band.
    v->bands.pop_back();
    app.syncAll(*app.windows.back());
    check(BandCount(v->hwnd) == 1,
          "removing a band removes its native band too");

    // Add a band back.
    v->bands.push_back(MakeBand(L"Band2", L"band 2"));
    app.syncAll(*app.windows.back());
    check(BandCount(v->hwnd) == 2,
          "adding a band adds its native band");

    // The native band must carry the model's CHILD.
    //
    // The band's TITLE cannot be read back: RB_GETBANDINFO does not copy
    // the text into the caller's buffer (verified against a RAW Win32
    // rebar built with the same RB_INSERTBAND sequence and no SDK
    // involved at all — the buffer comes back empty). The child window
    // CAN be read back, and it is the part that matters: it is what the
    // band shows.
    {
        REBARBANDINFO bandInfo{};
        bandInfo.cbSize = sizeof(bandInfo);
        bandInfo.fMask = RBBIM_CHILD;
        const bool got = ::SendMessageW(v->hwnd, RB_GETBANDINFO, 0, (LPARAM)&bandInfo) != 0;
        check(got && bandInfo.hwndChild && IsWindow(bandInfo.hwndChild),
              "the first native band carries a live child window");
        if (got && bandInfo.hwndChild) {
            // The child must be the widget the model points at.
            Widget* modelChild = v->bands[0].child.get();
            check(modelChild && modelChild->hwnd == bandInfo.hwndChild,
                  "the native band's child is the model's child");
        }
    }

    // A band added at runtime must get its native band immediately.
    {
        const int before = BandCount(v->hwnd);
        RebarBand nb = MakeBand(L"Runtime", L"runtime");
        v->AddBand(std::move(nb.child), L"Runtime");
        check(BandCount(v->hwnd) == before + 1,
              "AddBand inserts the native band right away");
    }

    // The removed band's CHILD WINDOW must not be orphaned.
    //
    // RB_DELETEBAND removes the band but leaves its child window alone —
    // the child is parented to the rebar, not to the band. Without an
    // explicit destroy the window survives: still in the window tree,
    // still on screen, floating over whatever replaced the band.
    //
    // Measured before the fix: replacing a rebar's two bands left THREE
    // child windows under the rebar (one orphan), and replacing them
    // again left five.
    {
        const int before = ChildCount(v->hwnd);
        std::vector<RebarBand> fresh;
        fresh.push_back(MakeBand(L"X0", L"x 0"));
        fresh.push_back(MakeBand(L"X1", L"x 1"));
        v->bands = std::move(fresh);
        app.syncAll(*app.windows.back());
        const int after = ChildCount(v->hwnd);
        std::printf("      rebar children: %d -> %d\n", before, after);
        check(after == 2,
              "replacing the bands leaves no orphaned child window");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
