#pragma once
// Logging for the Android build: goes to logcat (tag "CB2").
#include <android/log.h>
#define CB2_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "CB2", __VA_ARGS__)
#define CB2_LOGW(...) __android_log_print(ANDROID_LOG_WARN, "CB2", __VA_ARGS__)
#define CB2_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "CB2", __VA_ARGS__)
