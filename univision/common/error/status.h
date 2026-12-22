#pragma once

#include <string>

namespace uniice::vision::core {

enum class ErrorCode { kOk, kInvalidConfig, kIoError };

struct Status {
  ErrorCode code = ErrorCode::kOk;
  std::string message;
  bool ok() const { return code == ErrorCode::kOk; }
};

}  // namespace uniice::vision::core
