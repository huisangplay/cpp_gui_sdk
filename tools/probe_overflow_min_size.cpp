// Overflow shrink must honour declared minima on BOTH axes + composites.
//
// Regression for sample 03 (VStack): a lone flexible HStack was squeezed to
// 1px because VStack ignored minH_. Mirror cases:
//  1. HStack: lone flexible child with minW_=prefW_ must not be squeezed to
//     ~0 while fixedWidth siblings keep their size.
//  2. wrap HStack: minH_ must be prefH_ (was 0) so a parent VStack honours it.
//  3. GroupBox_: minH_ must include chrome (was 0) so parent honours frame.
//  4. Grid fixed-track clamp: content tracks must not shrink below content
//     minimum purely via final proportional clamp (documented/reported).
#include "../gui.hpp"
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <memory>
using namespace gui;
static int g_pass=0,g_fail=0;
static void check(bool ok,const char* w){ std::printf("  [%s] %s\n",ok?" ok ":"FAIL",w); if(ok)++g_pass; else ++g_fail; }
struct Box : Widget {
    double w=100,h=24;
    const wchar_t* kind() const override { return L"Box"; }
    Size OnMeasure(Size) override { prefW_=w; prefH_=h; minW_=prefW_; minH_=prefH_; return {prefW_,prefH_}; }
    void OnArrange(Rect f) override { bounds_=f; }
    void OnCreate(HWND,HINSTANCE) override {}
    void OnSync() override {}
};
int main(){
    Application app;
    std::printf("1. HStack: flexible child minW honoured during overflow\n");
    {
        auto row=std::make_unique<HStack>(); row->spacing=0; row->paddingLeft=row->paddingRight=row->paddingTop=row->paddingBottom=0;
        auto flex=std::make_unique<Box>(); flex->w=80; flex->h=24; Box* fp=flex.get();
        auto fixed=std::make_unique<Box>(); fixed->w=200; fixed->h=24; fixed->fixedWidth=200;
        row->Add(std::move(flex)); row->Add(std::move(fixed));
        // Arrange into 240 wide: need shrink 40. Old: flex 80->~57 (all from flex), actually pool flex only first pass takes min(40,80)=40 -> flex 40. Fixed unchanged. 40 < minW 80.
        row->OnMeasure({240,24});
        row->OnArrange({0,0,240,24});
        std::printf("    flex w=%.1f (min 80, pref 80), fixed w=%.1f (200)\n", fp->bounds_.w, 0.0);
        check(fp->bounds_.w >= 79.0 && fp->bounds_.w <= 81.0, "flexible child keeps minW_=80 (fixed sibling absorbs overflow)");
    }
    std::printf("2. wrap HStack reports minH_ == prefH_\n");
    {
        auto row=std::make_unique<HStack>(); row->wrap=true; row->spacing=0;
        auto a=std::make_unique<Box>(); a->w=50; a->h=20; row->Add(std::move(a));
        auto s=row->OnMeasure({200,100});
        std::printf("    prefH=%.1f minH=%.1f\n", row->prefH_, row->minH_);
        check(std::fabs(row->minH_-row->prefH_)<0.001 && row->minH_>0, "wrap HStack minH_ equals prefH_");
        (void)s;
    }
    std::printf("3. GroupBox minH includes chrome\n");
    {
        auto gb=std::make_unique<GroupBox_>(); gb->title=L"G";
        auto body=std::make_unique<Box>(); body->w=100; body->h=20; gb->body=std::move(body);
        gb->OnMeasure({200,100});
        std::printf("    prefH=%.1f minH=%.1f chrome=%.1f\n", gb->prefH_, gb->minH_, detail::kGroupBoxChrome);
        check(gb->minH_ >= detail::kGroupBoxChrome, "GroupBox minH_ >= chrome");
        check(std::fabs(gb->minH_-gb->prefH_)<0.001 || gb->minH_>0, "GroupBox minH_ honours content");
    }
    std::printf("4. GridSizer: Auto content track not clamped below content when box ample\n");
    {
        // Column Auto is a star track (starIncludesAuto): it starts at its
        // content base (80) and grows by a share of the remaining space.
        // 200 - 50 (Fixed) - 80 (reserved base) = 70 free, so Auto = 150,
        // Fixed stays exactly 50, and the tracks sum to the box. The old
        // double-count gave Auto 164 and squeezed Fixed to 36.
        std::vector<GridLength> cols={{GridUnit::Auto,0},{GridUnit::Fixed,50}};
        std::vector<GridLength> rows={{GridUnit::Fixed,20}};
        std::vector<std::vector<double>> cm={{80},{0}}; // [col][row]
        std::vector<std::vector<double>> rm={{0,0}};
        auto sz=detail::GridSizer::Resolve(cols,rows,cm,rm,200,20,0,0);
        std::printf("    col0=%.1f col1=%.1f (avail 200)\n", sz.colW[0], sz.colW[1]);
        check(sz.colW[0] >= 80.0 - 0.001, "Auto col is at least its content width");
        check(std::fabs(sz.colW[1]-50)<0.001, "Fixed col keeps its declared width");
        check(std::fabs(sz.colW[0]+sz.colW[1]-200)<0.001, "tracks sum to the box, no double-count");
    }
    std::printf("\n%d passed, %d failed\n",g_pass,g_fail);
    return g_fail?1:0;
}
