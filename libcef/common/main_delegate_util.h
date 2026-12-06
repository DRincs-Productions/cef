// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_COMMON_MAIN_DELEGATE_UTIL_H_
#define CEF_LIBCEF_COMMON_MAIN_DELEGATE_UTIL_H_

#include <string>
#include <vector>

#include "cef/include/cef_app.h"

namespace base {
class CommandLine;
}

// Startup steps shared by the Chrome bootstrap (ChromeMainDelegateCef) and
// the Roves content-layer bootstrap (RovesMainDelegate).
namespace main_delegate_util {

// Browser process only: copies CefSettings to the global command line and
// disables the features that break CEF APIs, plus |extra_disable_features|
// (names of features enabled by default that the caller needs off).
void ApplySettings(const CefSettings* settings,
                   base::CommandLine* command_line,
                   const std::vector<std::string>& extra_disable_features);

// All processes: lets the client view and modify the command line.
void CallOnBeforeCommandLineProcessing(CefRefPtr<CefApp> application,
                                       const std::string& process_type,
                                       base::CommandLine* command_line);

// All processes: log severity and log items from the command line.
void InitLogging(const base::CommandLine* command_line);

// Name of |feature| if it is enabled by default (so it must be disabled
// explicitly), empty otherwise.
template <typename FeatureType>
std::string NameIfEnabledByDefault(const FeatureType& feature);

}  // namespace main_delegate_util

#endif  // CEF_LIBCEF_COMMON_MAIN_DELEGATE_UTIL_H_
