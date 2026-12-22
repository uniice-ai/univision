#include "univision/univision.h"

int main(int argc, char** argv) {
  if (argc > 2) return 2;
  uniice::vision::UniVision app;
  return app.Run(argc == 2 ? argv[1] : "");
}
