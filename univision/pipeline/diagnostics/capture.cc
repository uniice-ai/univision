#include "univision/pipeline/diagnostics/capture.h"

#include <limits>

#define UNIVISION_LOG_MODULE "camera"
#include "univision/common/log/log.h"

namespace uniice::vision::pipeline {

void SequenceGaps::Observe(const core::FrameKey& key) {
  if (previous_ && key.camera_id == previous_->camera_id &&
      key.session_id == previous_->session_id) {
    if (key.sequence <= previous_->sequence) return;
    const auto gap = key.sequence - previous_->sequence - 1;
    if (gap) {
      const auto limit = std::numeric_limits<uint64_t>::max();
      missing_ = gap > limit - missing_ ? limit : missing_ + gap;
      UV_LOG_DEBUG("camera={} session={} seq={} missing_before={}",
                   key.camera_id, key.session_id, key.sequence, gap);
    }
  }
  previous_ = key;
}

void ReportCapture(uint32_t id, const camera::CameraStats& stats,
                   std::size_t depth, std::size_t peak, uint64_t evicted) {
  UV_LOG_INFO("camera={} session={} delivered={} invalid_frames={} "
              "invalid_sequence={} pool_exhausted={} disconnects={} "
              "reconnects={} last_recovery_ms={} queue_size={} "
              "queue_high_watermark={} queue_evicted={}",
              id, stats.session_id, stats.delivered, stats.invalid_frames,
              stats.invalid_sequence, stats.pool_exhausted, stats.disconnects,
              stats.reconnects, stats.last_recovery_ms, depth, peak, evicted);
}

}  // namespace uniice::vision::pipeline
