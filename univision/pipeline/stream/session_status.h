#pragma once

#include <gst/gst.h>

namespace uniice::vision::pipeline::internal {

// 仅在推流线程检查总线。部分版本在控制连接收到 EOF 时只上报读警告。
inline bool SessionEnded(GstMessage* message, GstElement* publisher) {
  const auto type = GST_MESSAGE_TYPE(message);
  if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) return true;
  if (type != GST_MESSAGE_WARNING ||
      GST_MESSAGE_SRC(message) != GST_OBJECT(publisher)) {
    return false;
  }
  // 忽略编码器及其他组件的普通警告，避免无关消息触发重连。
  GError* error = nullptr;
  gst_message_parse_warning(message, &error, nullptr);
  const bool disconnected =
      g_error_matches(error, GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_READ);
  g_clear_error(&error);
  return disconnected;
}

}  // namespace uniice::vision::pipeline::internal
