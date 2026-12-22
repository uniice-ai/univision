#include <iostream>
#include <string_view>

#include "univision/univision.h"
#include "univision/version/version.h"

int main(int argc, char** argv) {
  // 1. 版本查询无需初始化配置、日志或设备。
  const std::string_view arg = argc > 1 ? argv[1] : "";
  if (argc == 2 && (arg == "-v" || arg == "--version")) {
    std::cout << Version::PrintText();
    return 0;
  }

  // 2. 保留原有位置参数，显式指定 --config 时路径不能为空。
  const char* path = "";
  if (argc == 3 && arg == "--config" && argv[2][0] != '\0') {
    path = argv[2];
  } else if (argc == 2 && arg != "--config") {
    path = argv[1];
  } else if (argc > 1) {
    std::cerr << "Usage: univision [-v | --version | [--config] PATH]\n";
    return 2;
  }
  uniice::vision::UniVision app;
  return app.Run(path);
}
