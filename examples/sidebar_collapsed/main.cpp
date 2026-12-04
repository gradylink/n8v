#include <n8v/ui.hpp>

using namespace n8v;

int main(int argc, char **argv) {
  if (!initialize(720, 480, "n8v collapsed sidebar")) {
    return 1;
  }

  const std::string image = argc > 1 ? argv[1] : "";
  int selected = 0;
  bool collapsed = argc > 2;

  while (pumpEvents()) {
    UI() {
      sidebar({.title = "Servers", .selected = &selected, .collapsed = &collapsed}) {
        page({.name = "Home", .icon = "user"}) { text("Home"); }
        sidebarDivider();
        if (!image.empty()) {
          page({.name = "One", .image = image, .notify = true}) { text("One"); }
          page({.name = "Two", .image = image}) { text("Two"); }
        }
        sidebarSection("Section");
        page({.name = "Three", .icon = "user", .badge = "3", .badgeColor = BadgeColor::Red}) { text("Three"); }
        sidebarDivider();
        page({.name = "Four", .icon = "user"}) { text("Four"); }
        for (int i = 0; i < (argc > 3 ? 12 : 0); ++i) {
          if (i == 5) sidebarDivider();
          page({.name = "More " + std::to_string(i), .image = image, .id = "more" + std::to_string(i)}) { text("More"); }
        }
      }
    }
  }

  shutdown();
  return 0;
}
