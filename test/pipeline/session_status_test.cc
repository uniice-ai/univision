#include "univision/pipeline/stream/session_status.h"

#include <gtest/gtest.h>

namespace uniice::vision::pipeline::internal {
namespace {

class SessionStatus : public testing::Test {
 protected:
  void SetUp() override {
    gst_init(nullptr, nullptr);
    publisher_ = gst_pipeline_new("publisher");
    encoder_ = gst_pipeline_new("encoder");
  }

  void TearDown() override {
    gst_object_unref(encoder_);
    gst_object_unref(publisher_);
  }

  bool EndsSession(GstMessage* message) {
    const bool ended = SessionEnded(message, publisher_);
    gst_message_unref(message);
    return ended;
  }

  GstElement* publisher_ = nullptr;
  GstElement* encoder_ = nullptr;
};

TEST_F(SessionStatus, ReadWarningOnlyEndsPublisherSession) {
  // 相同错误文本下，按消息来源、错误域及错误码分别判断。
  GError* read = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_READ, "test");
  GError* other = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_OPEN_READ, "test");
  GError* stream = g_error_new_literal(GST_STREAM_ERROR, GST_RESOURCE_ERROR_READ, "test");
  EXPECT_TRUE(EndsSession(gst_message_new_warning(GST_OBJECT(publisher_), read, nullptr)));
  EXPECT_FALSE(EndsSession(gst_message_new_warning(GST_OBJECT(encoder_), read, nullptr)));
  EXPECT_FALSE(EndsSession(gst_message_new_warning(GST_OBJECT(publisher_), other, nullptr)));
  EXPECT_FALSE(EndsSession(gst_message_new_warning(GST_OBJECT(publisher_), stream, nullptr)));
  g_error_free(stream);
  g_error_free(other);
  g_error_free(read);
}

TEST_F(SessionStatus, ErrorsAndEndOfStreamAlwaysEndSession) {
  GError* error = g_error_new_literal(GST_STREAM_ERROR, GST_STREAM_ERROR_FAILED, "test");
  EXPECT_TRUE(EndsSession(gst_message_new_error(GST_OBJECT(encoder_), error, nullptr)));
  EXPECT_TRUE(EndsSession(gst_message_new_eos(GST_OBJECT(publisher_))));
  EXPECT_FALSE(EndsSession(gst_message_new_latency(GST_OBJECT(encoder_))));
  g_error_free(error);
}

}  // namespace
}  // namespace uniice::vision::pipeline::internal
