#include "univision/pipeline/render.h"

#include <algorithm>
#include <stdexcept>

#include <opencv2/imgproc.hpp>

#include "univision/inference/opencv.h"

namespace uniice::vision::pipeline {
namespace {

const cv::Scalar kGreen(72, 220, 96);
const cv::Scalar kOrange(0, 160, 255);

void DrawPath(cv::Mat& image, const std::vector<analytics::Point>& path,
              bool closed, cv::Scalar color, int width) {
  if (path.size() < 2) return;
  std::vector<cv::Point> points;
  points.reserve(path.size());
  for (auto p : path) points.emplace_back(cvRound(p.x), cvRound(p.y));
  cv::polylines(image, points, closed, color, width);
}

std::string Label(const analytics::Track& track, const RenderOptions& options) {
  std::string text;
  if (options.class_name) {
    const int id = track.box.class_id;
    const auto it = options.classes.find(id);
    text = it == options.classes.end() ? std::to_string(id) : it->second;
  }
  if (options.track_id) text += " #" + std::to_string(track.id);
  if (options.confidence) text += cv::format(" %.2f", track.box.score);
  return text;
}

}  // namespace

cv::Mat Render(const core::ImageFrame& frame,
               const std::vector<analytics::Track>& tracks,
               const analytics::Regions& regions,
               const RenderOptions& options, const Overlay& overlay) {
  // 1. 只在独立画布绘制，原帧可与其他读者共享。
  cv::Mat output = inference::CopyBgr(frame);
  if (!options.enabled) return output;
  if (!options.ValidStyle()) {
    throw std::invalid_argument("invalid overlay style");
  }
  if (options.roi) {
    for (const auto& region : regions) {
      // 两点表示越线规则，三点及以上表示闭合区域。
      DrawPath(output, region, region.size() >= 3, cv::Scalar(250, 180, 80),
               options.line_width);
    }
  }
  // 2. 跟踪丢失期间不绘制预测框。
  for (const auto& track : tracks) {
    if (track.state != analytics::State::kActive) continue;
    const auto& box = track.box;
    const cv::Point start(cvRound(box.x), cvRound(box.y));
    if (options.bounding_box) {
      cv::rectangle(output, start,
                    {cvRound(box.x + box.width), cvRound(box.y + box.height)},
                    kGreen, options.line_width);
    }
    const auto label = Label(track, options);
    if (!label.empty()) {
      cv::putText(output, label, {start.x, std::max(15, start.y - 4)},
                  cv::FONT_HERSHEY_SIMPLEX, options.font_scale, kGreen);
    }
    if (options.trajectory) DrawPath(output, track.trajectory, false, kGreen, 1);
  }
  // 3. 统计和本帧事件最后绘制，避免被轨迹覆盖。
  const int step = cvRound(30 * options.font_scale) + 4;
  int y = step;
  auto line = [&](const std::string& text) {
    cv::putText(output, text, {5, y}, cv::FONT_HERSHEY_SIMPLEX,
                options.font_scale, kOrange);
    y += step;
  };
  if (options.fps) line(cv::format("%.1f FPS", overlay.fps));
  if (options.latency) line(cv::format("%.1f ms", overlay.latency_ms));
  if (options.event) {
    for (const auto& event : overlay.events) {
      if (y >= output.rows) break;
      line(event.name + " #" + std::to_string(event.track_id));
    }
  }
  return output;
}

}  // namespace uniice::vision::pipeline
