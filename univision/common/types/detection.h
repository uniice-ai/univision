#pragma once

namespace uniice::vision::core {

// 原图左上角为原点，宽高和坐标均以像素表示，置信度范围为 [0, 1]。
struct Detection {
  float x, y, width, height, score;
  int class_id;
};

}  // namespace uniice::vision::core
