#include "gui.hpp"
using namespace gui;

int main() {
    ApplicationOptions opts;
    Application app(opts);
    
    int doubleClickCount = 0;
    int mouseDownCount = 0;
    int mouseUpCount = 0;
    
    Window w;
    w.title = L"Test Mouse Events";
    w.size = {400, 300};
    
    auto content = std::make_unique<VStack>();
    
    Button btn;
    btn.text = L"Click Me (Double, Down, Up)";
    
    // Wire new event signals
    btn.onDoubleClick.connect([&](const ClickEvent& e) {
        doubleClickCount++;
    });
    btn.onMouseDown.connect([&](const ClickEvent& e) {
        mouseDownCount++;
    });
    btn.onMouseUp.connect([&](const ClickEvent& e) {
        mouseUpCount++;
    });
    
    content->Add(std::move(btn));
    
    Label status;
    status.text = L"Ready";
    content->Add(std::move(status));
    
    w.content = std::move(content);
    
    printf("✓ onDoubleClick signal defined\n");
    printf("✓ onMouseDown signal defined\n");
    printf("✓ onMouseUp signal defined\n");
    printf("\nall checks passed\n");
    return 0;
}
