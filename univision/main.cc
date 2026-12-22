#include <iostream>
#include <string_view>

#include "univision/univision.h"
#include "univision/version/version.h"

int main(int argc, char** argv) {
  if (argc > 2) return 2;
  if (argc == 2) {
    const std::string_view arg(argv[1]);
    if (arg == "-v" || arg == "--version") {
      std::cout << Version::PrintText();
      return 0;
    }
  }
  uniice::vision::UniVision app;
  return app.Run(argc == 2 ? argv[1] : "");
}
