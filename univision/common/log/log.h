#pragma once

#include <fmt/format.h>

#include "univision/common/log/logger.h"

#ifndef UNIVISION_LOG_MODULE
#define UNIVISION_LOG_MODULE "core"
#endif

#define UV_LOG_DETAIL(level, ...)                                      \
  ::uniice::vision::core::Logger::Log(                                 \
      ::uniice::vision::core::LogLevel::level, UNIVISION_LOG_MODULE,    \
      [&]() { return ::fmt::format(__VA_ARGS__); })

#define UV_LOG_TRACE(...) UV_LOG_DETAIL(kTrace, __VA_ARGS__)
#define UV_LOG_DEBUG(...) UV_LOG_DETAIL(kDebug, __VA_ARGS__)
#define UV_LOG_INFO(...) UV_LOG_DETAIL(kInfo, __VA_ARGS__)
#define UV_LOG_WARN(...) UV_LOG_DETAIL(kWarn, __VA_ARGS__)
#define UV_LOG_ERROR(...) UV_LOG_DETAIL(kError, __VA_ARGS__)
#define UV_LOG_CRITICAL(...) UV_LOG_DETAIL(kCritical, __VA_ARGS__)

#ifndef UNIVISION_LOG_DISABLE_SHORT_MACROS
#if defined(LOG_TRACE) || defined(LOG_DEBUG) || defined(LOG_INFO) || \
    defined(LOG_WARN) || defined(LOG_ERROR) || defined(LOG_CRITICAL)
#error "Conflicting LOG_* macro. Define UNIVISION_LOG_DISABLE_SHORT_MACROS and use UV_LOG_*."
#else
#define LOG_TRACE(...) UV_LOG_TRACE(__VA_ARGS__)
#define LOG_DEBUG(...) UV_LOG_DEBUG(__VA_ARGS__)
#define LOG_INFO(...) UV_LOG_INFO(__VA_ARGS__)
#define LOG_WARN(...) UV_LOG_WARN(__VA_ARGS__)
#define LOG_ERROR(...) UV_LOG_ERROR(__VA_ARGS__)
#define LOG_CRITICAL(...) UV_LOG_CRITICAL(__VA_ARGS__)
#endif
#endif
