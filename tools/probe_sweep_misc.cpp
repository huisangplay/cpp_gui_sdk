// Sweep 3: collection and remaining scalar fields — ListView items,
// Statusbar parts text, IpAddress octets, GroupBox title, RichEdit
// readOnly, Slider tick flags, Progress marquee flag.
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

    std::printf("ListView: items assigned directly after creation\n");
    {
        auto lv = std::make_unique<ListView_>();
        lv->columns.push_back(ListViewColumn{ L"Name", 150 });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(lv));
        Window w; w.title = L"lv-items"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<ListView_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "listview found"); }
        else {
            v->items = { ListViewRow{{ L"a" }}, ListViewRow{{ L"b" }} };
            app.syncAll(*app.windows.back());
            LRESULT n = ::SendMessageW(v->hwnd, LVM_GETITEMCOUNT, 0, 0);
            std::printf("    (LVM_GETITEMCOUNT -> %d)\n", (int)n);
            check(n == 2, "2 rows reach the control");
        }
    }

    std::printf("\nStatusbar: part text assigned directly after creation\n");
    {
        auto sb = std::make_unique<Statusbar_>();
        sb->parts.push_back(StatusbarPart{ L"left", 120 });
        sb->parts.push_back(StatusbarPart{ L"right", -1 });
        auto root = std::make_unique<VStack>();
        root->Add(std::move(sb));
        Window w; w.title = L"sb-text"; w.size = { 400, 300 };
        w.content = std::move(root);
        w.show(app);

        auto* s = dynamic_cast<Statusbar_*>(app.windows.back()->root->children[0].get());
        if (!s) { check(false, "statusbar found"); }
        else {
            s->parts[0].text = L"changed";
            app.syncAll(*app.windows.back());
            std::wstring got = s->GetPartText(0);
            std::printf("    (part 0 text=%ls)\n", got.c_str());
            check(got == L"changed", "part text reaches the control");
        }
    }

    std::printf("\nIpAddress: octets assigned directly after creation\n");
    {
        auto ip = std::make_unique<IpAddress_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(ip));
        Window w; w.title = L"ip-oct"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<IpAddress_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "ipaddress found"); }
        else {
            v->a = 10; v->b = 0; v->c = 0; v->d = 1;
            app.syncAll(*app.windows.back());
            std::printf("    (model=%d.%d.%d.%d)\n", v->a, v->b, v->c, v->d);
            // Read the first field's native text back.
            auto it = detail::ipCompositeFields.find(v);
            bool fieldsFound = (it != detail::ipCompositeFields.end());
            check(fieldsFound, "composite fields exist");
            if (fieldsFound) {
                std::wstring t0 = it->second[0] ? it->second[0]->text : L"?";
                std::printf("    (field0 text=%ls)\n", t0.c_str());
                check(t0 == L"10", "octet a reaches the field");
            }
        }
    }

    std::printf("\nGroupBox: title assigned directly after creation\n");
    {
        auto gb = std::make_unique<GroupBox_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(gb));
        Window w; w.title = L"gb-title"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* g = dynamic_cast<GroupBox_*>(app.windows.back()->root->children[0].get());
        if (!g) { check(false, "groupbox found"); }
        else {
            g->title = L"new title";
            app.syncAll(*app.windows.back());
            wchar_t buf[256]{};
            ::GetWindowTextW(g->hwnd, buf, 256);
            std::printf("    (caption=%ls)\n", buf);
            check(std::wstring(buf) == L"new title", "title reaches the control");
        }
    }

    std::printf("\nRichEdit: readOnly assigned directly after creation\n");
    {
        auto r = std::make_unique<RichEdit_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(r));
        Window w; w.title = L"re-ro"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<RichEdit_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "richedit found"); }
        else {
            v->readOnly = true;
            app.syncAll(*app.windows.back());
            LONG style = ::GetWindowLongW(v->hwnd, GWL_STYLE);
            check((style & ES_READONLY) != 0, "readOnly reaches the control");
        }
    }

    std::printf("\nRichEdit: text assigned directly after creation\n");
    {
        auto r = std::make_unique<RichEdit_>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(r));
        Window w; w.title = L"re-text"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<RichEdit_*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "richedit found"); }
        else {
            v->text = L"hello rich";
            app.syncAll(*app.windows.back());
            wchar_t buf[256]{};
            ::GetWindowTextW(v->hwnd, buf, 256);
            std::printf("    (model=%ls native=%ls)\n", v->text.c_str(), buf);
            check(std::wstring(buf) == L"hello rich", "text reaches the control");
        }
    }

    std::printf("\nSlider: tickFreq assigned directly after creation\n");
    {
        auto s = std::make_unique<Slider>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(s));
        Window w; w.title = L"sl-tick"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<Slider*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "slider found"); }
        else {
            // MinGW's headers lack TBM_GETTICFREQ, so the frequency is
            // observed through its EFFECT: fewer ticks on the track.
            // A 0..100 track with TBS_AUTOTICKS draws a tick every
            // `tickFreq` units — the count is (range / freq) + 1.
            int before = (int)::SendMessageW(v->hwnd, TBM_GETNUMTICS, 0, 0);
            v->tickFreq = 10;
            app.syncAll(*app.windows.back());
            int after = (int)::SendMessageW(v->hwnd, TBM_GETNUMTICS, 0, 0);
            std::printf("    (ticks before=%d after=%d)\n", before, after);
            check(after < before && after > 0,
                  "tickFreq reaches the control");
        }
    }

    std::printf("\nProgress: marquee assigned directly after creation\n");
    {
        auto p = std::make_unique<Progress>();
        auto root = std::make_unique<VStack>();
        root->Add(std::move(p));
        Window w; w.title = L"pg-marq"; w.size = { 300, 200 };
        w.content = std::move(root);
        w.show(app);

        auto* v = dynamic_cast<Progress*>(app.windows.back()->root->children[0].get());
        if (!v) { check(false, "progress found"); }
        else {
            v->marquee = true;
            v->marqueeMs = 50;
            app.syncAll(*app.windows.back());
            LONG style = ::GetWindowLongW(v->hwnd, GWL_STYLE);
            std::printf("    (PBS_MARQUEE bit: %d)\n",
                        (int)((style & PBS_MARQUEE) != 0));
            check((style & PBS_MARQUEE) != 0, "marquee reaches the control");
        }
    }

    if (g_fail == 0) std::printf("\nall checks passed\n");
    else std::printf("\n%d checks FAILED\n", g_fail);
    return g_fail ? 1 : 0;
}
