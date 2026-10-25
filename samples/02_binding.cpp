// ============================================================================
//  02_binding — Observable models driving the UI, and the UI writing back.
//
//  Purpose: verify the model/view round-trip. Type into the name field and
//  the greeting updates; tick the checkbox and the model follows; move the
//  slider and the progress bar follows; pick an item in the list and the
//  details line below updates.
//
//  What to look for:
//    * the greeting label updates as you type (model -> view)
//    * the mirror label shows the same value (a second view of one model)
//    * the progress bar tracks the slider
//    * nothing ever enters a feedback loop (no flicker / runaway updates)
//
//  Two ways to attach a view to a model, both used below:
//    * widget->bind(&obs)  — the typed one-liner, for the built-in widgets
//    * widget->watch(&obs, fn) — the general form, when the view needs a
//      custom update (formatting, a derived value, a non-trivial widget)
// ============================================================================

#include "gui.hpp"

#include <cstdarg>
#include <cstdio>

namespace {

std::wstring Format(const wchar_t* fmt, ...) {
    wchar_t buf[512]{};
    va_list args;
    va_start(args, fmt);
    vswprintf(buf, 512, fmt, args);
    va_end(args);
    return buf;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    using namespace gui;

    Application app{ ApplicationOptions{ .density = Density::Comfortable } };

    // ── The model ─────────────────────────────────────────────────────────
    // Everything the UI shows lives in an Observable. The widgets attach to
    // these, so a change to the model reaches every view, and a change made
    // in a view reaches the model.
    Observable<std::wstring> userName{ L"World" };
    Observable<bool>          subscribed{ true };
    Observable<int>           volume{ 30 };
    Observable<std::wstring>  selected{ L"(nothing selected)" };

    // A derived value: recomputed from the model, then watched by the view.
    Observable<std::wstring> greeting{ L"Hello, World!" };

    // ---- Root layout ------------------------------------------------------
    auto root = std::make_unique<VStack>();
    root->spacing     = 10;
    root->paddingLeft = root->paddingRight = 12;
    root->paddingTop  = root->paddingBottom = 12;

    // ---- Greeting: derived model -> view ----------------------------------
    auto greetingLabel = std::make_unique<Label>();
    Label* greetingPtr = greetingLabel.get();
    greetingPtr->watch(&greeting, [greetingPtr](const std::wstring& s) {
        greetingPtr->SetText(s);
    });
    root->Add(std::move(greetingLabel));

    // Recompute the greeting whenever the name changes.
    auto recomputeGreeting = [&userName, &greeting]() {
        greeting.set(L"Hello, " + userName.get() + L"!");
    };

    // ---- Name field: view -> model -> view --------------------------------
    auto nameRow = std::make_unique<HStack>();
    nameRow->spacing = 8;

    nameRow->Add(Label{ Label::Options{ .text = L"Name:" } });

    auto nameEdit = std::make_unique<Edit>(Edit::Options{ .text = userName.get() });
    Edit* nameEditPtr = nameEdit.get();

    // view -> model: the Edit writes the typed text into the Observable.
    nameEditPtr->bindText = &userName;

    // model -> view: when the model changes, push the text back into the
    // Edit. The Edit's own write-back is suppressed while it is the source
    // of the change, so this does not loop.
    nameEditPtr->watch(&userName, [nameEditPtr](const std::wstring& s) {
        nameEditPtr->SetText(s);
    });

    // Recompute the greeting whenever the name changes. `set_if_different`
    // is used so the greeting only notifies when it really changed.
    nameEditPtr->watch(&userName, [&recomputeGreeting](const std::wstring&) {
        recomputeGreeting();
    });

    nameRow->Add(std::move(nameEdit));

    // A read-only mirror of the same model, on a different widget.
    auto mirror = std::make_unique<Label>();
    Label* mirrorPtr = mirror.get();
    mirrorPtr->watch(&userName, [mirrorPtr](const std::wstring& s) {
        mirrorPtr->SetText(L"model says: " + s);
    });
    nameRow->Add(std::move(mirror));
    root->Add(std::move(nameRow));

    // ---- Checkbox: view -> model -----------------------------------------
    auto subRow = std::make_unique<HStack>();
    subRow->spacing = 8;

    auto sub = std::make_unique<Checkbox>(Checkbox::Options{
        .text    = L"Subscribed",
        .checked = subscribed.get(),
    });
    Checkbox* subPtr = sub.get();

    // view -> model: the Checkbox pushes its state into the Observable.
    subPtr->bindValue = &subscribed;

    // model -> view: `bind` is the typed one-liner — it wires both
    // directions for a bool Observable.
    auto subMirror = std::make_unique<Checkbox>(Checkbox::Options{
        .text = L"Mirror (read-only demo)",
    });
    subMirror->bind(&subscribed);

    subRow->Add(std::move(sub));
    subRow->Add(std::move(subMirror));
    root->Add(std::move(subRow));

    // ---- Slider + progress: view -> model -> view -------------------------
    auto volRow = std::make_unique<HStack>();
    volRow->spacing = 8;

    auto slider = std::make_unique<Slider>(Slider::Options{
        .minValue = 0,
        .maxValue = 100,
        .value    = volume.get(),
    });
    slider->fixedWidth = 260;

    // view -> model: the Slider pushes its value into the Observable.
    slider->bindValue = &volume;

    auto progress = std::make_unique<Progress>(Progress::Options{
        .minValue = 0,
        .maxValue = 100,
        .value    = volume.get(),
    });
    progress->fixedWidth = 260;

    // model -> view: `bind` is the typed one-liner for an int Observable.
    progress->bind(&volume);

    auto volLabel = std::make_unique<Label>();
    Label* volLabelPtr = volLabel.get();
    volLabelPtr->watch(&volume, [volLabelPtr](const int& v) {
        volLabelPtr->SetText(Format(L"volume = %d%%", v));
    });

    volRow->Add(std::move(slider));
    volRow->Add(std::move(progress));
    volRow->Add(std::move(volLabel));
    root->Add(std::move(volRow));

    // ---- List selection: view -> model -> details line --------------------
    auto listRow = std::make_unique<HStack>();
    listRow->spacing = 8;

    auto list = std::make_unique<ListBox>(ListBox::Options{
        .items = { L"Alpha", L"Beta", L"Gamma", L"Delta" },
    });
    list->fixedWidth = 160;
    ListBox* listPtr = list.get();

    listPtr->onSelect.connect([&selected, listPtr](const SelectEvent& e) {
        if (e.index >= 0 && e.index < (int)listPtr->items.size())
            selected.set(listPtr->items[e.index]);
        else
            selected.set(L"(nothing selected)");
    });

    auto details = std::make_unique<Label>();
    Label* detailsPtr = details.get();
    detailsPtr->watch(&selected, [detailsPtr](const std::wstring& s) {
        detailsPtr->SetText(L"selected: " + s);
    });

    listRow->Add(std::move(list));
    listRow->Add(std::move(details));
    root->Add(std::move(listRow));

    // ---- Buttons that mutate the model directly ---------------------------
    auto actions = std::make_unique<HStack>();
    actions->spacing = 8;

    auto rename = std::make_unique<Button>(Button::Options{ .text = L"Rename to Ada" });
    rename->onClick.connect([&userName, recomputeGreeting](const ClickEvent&) {
        userName.set(L"Ada");
        recomputeGreeting();
    });

    auto clear = std::make_unique<Button>(Button::Options{ .text = L"Clear" });
    clear->onClick.connect([&userName, recomputeGreeting](const ClickEvent&) {
        userName.set(L"");
        recomputeGreeting();
    });

    auto toggle = std::make_unique<Button>(Button::Options{ .text = L"Toggle subscribe" });
    toggle->onClick.connect([&subscribed](const ClickEvent&) {
        subscribed.set(!subscribed.get());
    });

    actions->Add(std::move(rename));
    actions->Add(std::move(clear));
    actions->Add(std::move(toggle));
    root->Add(std::move(actions));

    // Bring the greeting in line with the initial model value.
    recomputeGreeting();

    // ---- Window ------------------------------------------------------------
    Window window;
    window.title   = L"02 — Binding";
    window.size    = { 760, 480 };
    window.content = std::move(root);

    window.show(app);
    return app.Run();
}
