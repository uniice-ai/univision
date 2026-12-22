#include "univision/pipeline/render.h"

#include <opencv2/imgproc.hpp>

#include "univision/inference/opencv.h"

namespace uniice::vision::pipeline {

cv::Mat Render(const core::ImageFrame& frame,
               const std::vector<analytics::Track>& tracks,
               const analytics::Regions& regions) {
  // 只在独立画布绘制，原帧可与其他读者共享。
  cv::Mat output = inference::CopyBgr(frame);
  for (const auto& region : regions) {
    std::vector<cv::Point> vertices;
    for (auto p : region) vertices.emplace_back(cvRound(p.x), cvRound(p.y));
    if (vertices.size() >= 3) {
      cv::polylines(output, vertices, true, cv::Scalar(250, 180, 80), 2);
    }
  }
  const cv::Scalar green(72, 220, 96);
  for (const auto& track : tracks) {
    if (track.state != analytics::State::kActive) continue;
    const auto& box = track.box;
    const cv::Point start(cvRound(box.x), cvRound(box.y));
    cv::rectangle(output, start,
                  {cvRound(box.x + box.width), cvRound(box.y + box.height)},
                  green, 2);
    const auto label = cv::format("%d #%llu %.2f", box.class_id,
                                  static_cast<unsigned long long>(track.id),
                                  box.score);
    cv::putText(output, label, {start.x, std::max(15, start.y - 4)},
                cv::FONT_HERSHEY_SIMPLEX, 0.5, green);
    std::vector<cv::Point> points;
    for (auto p : track.trajectory) points.emplace_back(cvRound(p.x), cvRound(p.y));
    if (points.size() > 1) cv::polylines(output, points, false, green);
  }
  return output;
}

}  // namespace uniice::vision::pipeline
