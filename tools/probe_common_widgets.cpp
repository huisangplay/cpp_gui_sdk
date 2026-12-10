#include "../gui.hpp"
#include <cstdio>
using namespace gui;
static int failed=0;
static void check(bool ok,const char* text) { std::printf("[%s] %s\n",ok?"PASS":"FAIL",text); if(!ok)++failed; }
static void CALLBACK chooseMenu(HWND,UINT,UINT_PTR,DWORD) {
    ::EndMenu();
}
int main() {
    Application app;
    VStack original;
    original.Add(Button{});
    VStack moved(std::move(original));
    moved.visible=false;
    check(moved.children[0]->parentWidget_ == &moved && !moved.children[0]->IsEffectivelyVisible(),
          "moving a container repairs child parent pointers");
    Observable<std::wstring> dateValue{L"2026-12-09"};
    auto root=std::make_unique<VStack>();
    auto group=std::make_unique<CollapsibleGroup>(CollapsibleGroup::Options{.title=L"Details"});
    auto* g=group.get();
    group->Body().Add(Edit{Edit::Options{.text=L"retained"}});
    auto tail=std::make_unique<Button>(); auto* t=tail.get(); tail->text=L"Tail";
    root->Add(std::move(group),std::move(tail));
    auto date=std::make_unique<DateTimePicker>(DateTimePicker::Options{.customFormat=L"yyyy-MM-dd",.bindValue=&dateValue});
    auto* d=date.get();
    auto text=std::make_unique<Edit>(Edit::Options{.readOnly=true,.bindText=&dateValue});
    auto* dt=text.get();
    root->Add(std::move(date),std::move(text));
    Window window; window.size={600,400}; auto scroll=std::make_unique<ScrollView_>(); scroll->body=std::move(root);
    window.content=std::move(scroll); window.show(app);
    NMDATETIMECHANGE change{};
    change.nmhdr.hwndFrom=d->hwnd; change.nmhdr.code=DTN_DATETIMECHANGE;
    change.dwFlags=GDT_VALID; change.st.wYear=2027; change.st.wMonth=3; change.st.wDay=15;
    ::SendMessageW(d->hwnd,DTM_SETSYSTEMTIME,GDT_VALID,(LPARAM)&change.st);
    ::SendMessageW(::GetParent(d->hwnd),WM_NOTIFY,0,(LPARAM)&change);
    check(dateValue.get()==L"2027-03-15" && dt->text==L"2027-03-15", "date selection notification updates model and readonly edit");
    HWND edit=g->Body().children[0]->hwnd;
    double before=t->bounds_.y;
    ::SendMessageW(g->children[0]->hwnd, BM_CLICK, 0, 0);
    check(!::IsWindowVisible(edit),"collapse hides native descendants");
    check(static_cast<Button&>(*g->children[0]).text.find(L"▶ ") == 0,
          "collapsed arrow indicates expand action");
    check((::GetWindowLongPtrW(g->children[0]->hwnd,GWL_STYLE) & BS_CENTER) == BS_LEFT,
          "group header uses native left alignment");
    check(t->bounds_.y<before,"collapse releases layout space");
    ::SendMessageW(g->children[0]->hwnd, BM_CLICK, 0, 0);
    check(::IsWindowVisible(edit),"expand restores native descendants");
    check(static_cast<Edit&>(*g->Body().children[0]).text==L"retained","collapse preserves input");
    g->Body().children[0]->visible=false;
    g->SetExpanded(false); g->SetExpanded(true);
    check(!::IsWindowVisible(edit),"expansion preserves individually hidden child");
    // Tab visibility must preserve hidden layout ancestors and native children.
    auto tabs=std::make_unique<TabControl_>();
    auto* tab=tabs.get();
    auto tabGroup=std::make_unique<CollapsibleGroup>(CollapsibleGroup::Options{.title=L"Nested"});
    auto* nested=tabGroup.get();
    auto nestedScroll=std::make_unique<ScrollView_>();
    auto* sc=nestedScroll.get();
    nestedScroll->body=std::make_unique<Edit>(Edit::Options{.text=L"nested"});
    auto* nestedEdit=nestedScroll->body.get();
    tabGroup->Body().Add(std::move(nestedScroll));
    tab->tabs.push_back({L"Page",std::move(tabGroup)});
    Window tabWindow; tabWindow.size={500,400}; tabWindow.content=std::move(tabs);
    tabWindow.show(app);
    nested->SetExpanded(false);
    check(!::IsWindowVisible(nestedEdit->hwnd),"tab final pass preserves collapsed ancestors");
    check(!::IsWindowVisible(sc->viewport),"collapsed group hides scroll viewport");
    nested->SetExpanded(true);
    check(::IsWindowVisible(nestedEdit->hwnd),"tab group restores descendants on expand");
    nestedEdit->visible=false;
    app.syncAll(*app.windows.back());
    check(!::IsWindowVisible(nestedEdit->hwnd),"tab native-child pass preserves individual visibility");
    HWND trayWindow=nullptr;
    {
        TrayIcon tray;
        check(tray.Show(nullptr,L"Incremental SDK tray test",app.windows.back()->hwnd),"tray icon added");
        trayWindow=tray.NativeHandle();
        check(tray.Show(nullptr,L"Updated tooltip"),"tray icon modified");
        int clicks=0; tray.onClick.connect([&](const ClickEvent&){++clicks;});
        ::SendMessageW(trayWindow,WM_APP+71,1,WM_LBUTTONUP);
        check(clicks==1,"tray click event dispatched");
        tray.menu.emplace_back(L"Show",[](const ClickEvent&){});
        MenuItem disabled{L"Disabled"}; disabled.disabled=true; tray.menu.push_back(std::move(disabled));
        UINT_PTR timer=::SetTimer(nullptr,0,150,chooseMenu);
        if(timer) { check(tray.ShowMenu()==-1,"native tray menu displays and dismisses"); ::KillTimer(nullptr,timer); }
        else check(false,"menu driver timer");
        tray.Remove(); tray.Remove(); check(!tray.IsVisible(),"tray removal idempotent");
    }
    check(!::IsWindow(trayWindow),"tray host destroyed with object");
    return failed?1:0;
}
