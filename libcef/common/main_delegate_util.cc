// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cef/libcef/common/main_delegate_util.h"

#include <algorithm>
#include <tuple>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/threading/threading_features.h"
#include "build/build_config.h"
#include "cef/libcef/common/cef_switches.h"
#include "cef/libcef/common/command_line_impl.h"
#include "components/embedder_support/switches.h"
#include "components/variations/service/buildflags.h"
#include "content/common/features.h"
#include "content/public/common/content_switches.h"
#include "net/base/features.h"
#include "sandbox/policy/switches.h"
#include "third_party/blink/public/common/switches.h"
#include "ui/base/ui_base_switches.h"

namespace main_delegate_util {

namespace {

template <typename FeatureType>
bool IsFeatureEnabledByDefault(const FeatureType& feature) {
#if BUILDFLAG(FIELDTRIAL_TESTING_ENABLED)
  // May be enabled via the experiments platform in non-Official builds.
  return true;
#else
  return feature.default_state == base::FEATURE_ENABLED_BY_DEFAULT;
#endif
}

template <typename FeatureType>
void DisableFeatureByDefault(const FeatureType& feature,
                             std::vector<std::string>& disable_features) {
  if (IsFeatureEnabledByDefault(feature)) {
    disable_features.push_back(feature.name);
  }
}

void InitLoggingImpl(const base::CommandLine* command_line) {
  logging::LogSeverity log_severity = logging::LOGGING_INFO;

  std::string log_severity_str =
      command_line->GetSwitchValueASCII(switches::kLogSeverity);
  if (!log_severity_str.empty()) {
    if (base::EqualsCaseInsensitiveASCII(log_severity_str,
                                         switches::kLogSeverity_Verbose)) {
      log_severity = logging::LOGGING_VERBOSE;
    } else if (base::EqualsCaseInsensitiveASCII(
                   log_severity_str, switches::kLogSeverity_Warning)) {
      log_severity = logging::LOGGING_WARNING;
    } else if (base::EqualsCaseInsensitiveASCII(log_severity_str,
                                                switches::kLogSeverity_Error)) {
      log_severity = logging::LOGGING_ERROR;
    } else if (base::EqualsCaseInsensitiveASCII(log_severity_str,
                                                switches::kLogSeverity_Fatal)) {
      log_severity = logging::LOGGING_FATAL;
    } else if (base::EqualsCaseInsensitiveASCII(
                   log_severity_str, switches::kLogSeverity_Disable)) {
      log_severity = LOGSEVERITY_DISABLE;
    }
  }

  if (log_severity == LOGSEVERITY_DISABLE) {
    // By default, ERROR and FATAL messages will always be output to stderr due
    // to the kAlwaysPrintErrorLevel value in base/logging.cc. We change the log
    // level here so that only FATAL messages are output.
    logging::SetMinLogLevel(logging::LOGGING_FATAL);
  } else {
    logging::SetMinLogLevel(log_severity);
  }

  // Customization of items automatically prepended to log lines.
  std::string log_items_str =
      command_line->GetSwitchValueASCII(switches::kLogItems);
  if (!log_items_str.empty()) {
    bool enable_log_of_process_id, enable_log_of_thread_id,
        enable_log_of_time_stamp, enable_log_of_tick_count;
    enable_log_of_process_id = enable_log_of_thread_id =
        enable_log_of_time_stamp = enable_log_of_tick_count = false;

    for (const auto& cur_item_to_log :
         base::SplitStringPiece(log_items_str, ",", base::TRIM_WHITESPACE,
                                base::SPLIT_WANT_NONEMPTY)) {
      // if "none" mode is present, all items are disabled.
      if (base::EqualsCaseInsensitiveASCII(cur_item_to_log,
                                           switches::kLogItems_None)) {
        enable_log_of_process_id = enable_log_of_thread_id =
            enable_log_of_time_stamp = enable_log_of_tick_count = false;
        break;
      } else if (base::EqualsCaseInsensitiveASCII(cur_item_to_log,
                                                  switches::kLogItems_PId)) {
        enable_log_of_process_id = true;
      } else if (base::EqualsCaseInsensitiveASCII(cur_item_to_log,
                                                  switches::kLogItems_TId)) {
        enable_log_of_thread_id = true;
      } else if (base::EqualsCaseInsensitiveASCII(
                     cur_item_to_log, switches::kLogItems_TimeStamp)) {
        enable_log_of_time_stamp = true;
      } else if (base::EqualsCaseInsensitiveASCII(
                     cur_item_to_log, switches::kLogItems_TickCount)) {
        enable_log_of_tick_count = true;
      }
    }
    logging::SetLogItems(enable_log_of_process_id, enable_log_of_thread_id,
                         enable_log_of_time_stamp, enable_log_of_tick_count);
  }
}

}  // namespace

template <typename FeatureType>
std::string NameIfEnabledByDefault(const FeatureType& feature) {
  return IsFeatureEnabledByDefault(feature) ? std::string(feature.name)
                                            : std::string();
}
template std::string NameIfEnabledByDefault(const base::Feature&);

void ApplySettings(const CefSettings* settings,
                   base::CommandLine* command_line,
                   const std::vector<std::string>& extra_disable_features) {
  if (settings->command_line_args_disabled) {
    // Remove any existing command-line arguments.
    base::CommandLine::StringVector argv;
    argv.push_back(command_line->GetProgram().value());
    command_line->InitFromArgv(argv);

    const base::CommandLine::SwitchMap& map = command_line->GetSwitches();
    const_cast<base::CommandLine::SwitchMap*>(&map)->clear();
  }

  bool no_sandbox = settings->no_sandbox ? true : false;

  if (settings->browser_subprocess_path.length > 0) {
    base::FilePath file_path =
        base::FilePath(CefString(&settings->browser_subprocess_path));
    if (!file_path.empty()) {
      command_line->AppendSwitchPath(switches::kBrowserSubprocessPath,
                                     file_path);

#if BUILDFLAG(IS_WIN)
      // The sandbox is not supported when using a separate subprocess
      // executable on Windows.
      no_sandbox = true;
#endif
    }
  }

#if BUILDFLAG(IS_MAC)
  if (settings->framework_dir_path.length > 0) {
    base::FilePath file_path =
        base::FilePath(CefString(&settings->framework_dir_path));
    if (!file_path.empty()) {
      command_line->AppendSwitchPath(switches::kFrameworkDirPath, file_path);
    }
  }

  if (settings->main_bundle_path.length > 0) {
    base::FilePath file_path =
        base::FilePath(CefString(&settings->main_bundle_path));
    if (!file_path.empty()) {
      command_line->AppendSwitchPath(switches::kMainBundlePath, file_path);
    }
  }
#endif

  if (no_sandbox) {
    command_line->AppendSwitch(sandbox::policy::switches::kNoSandbox);
  }

  if (settings->user_agent.length > 0) {
    command_line->AppendSwitchASCII(
        embedder_support::kUserAgent,
        CefString(&settings->user_agent).ToString());
  } else if (settings->user_agent_product.length > 0) {
    command_line->AppendSwitchASCII(
        switches::kUserAgentProductAndVersion,
        CefString(&settings->user_agent_product).ToString());
  }

  if (settings->locale.length > 0) {
    command_line->AppendSwitchASCII(switches::kLang,
                                    CefString(&settings->locale).ToString());
  } else if (!command_line->HasSwitch(switches::kLang)) {
    command_line->AppendSwitchASCII(switches::kLang, "en-US");
  }

  if (!command_line->HasSwitch(switches::kLogFile) &&
      settings->log_file.length > 0) {
    auto log_file = base::FilePath(CefString(&settings->log_file));
    command_line->AppendSwitchPath(switches::kLogFile, log_file);
  }

  if (!command_line->HasSwitch(switches::kLogSeverity) &&
      settings->log_severity != LOGSEVERITY_DEFAULT) {
    std::string log_severity;
    switch (settings->log_severity) {
      case LOGSEVERITY_VERBOSE:
        log_severity = switches::kLogSeverity_Verbose;
        break;
      case LOGSEVERITY_INFO:
        log_severity = switches::kLogSeverity_Info;
        break;
      case LOGSEVERITY_WARNING:
        log_severity = switches::kLogSeverity_Warning;
        break;
      case LOGSEVERITY_ERROR:
        log_severity = switches::kLogSeverity_Error;
        break;
      case LOGSEVERITY_FATAL:
        log_severity = switches::kLogSeverity_Fatal;
        break;
      case LOGSEVERITY_DISABLE:
        log_severity = switches::kLogSeverity_Disable;
        break;
      default:
        break;
    }
    if (!log_severity.empty()) {
      command_line->AppendSwitchASCII(switches::kLogSeverity, log_severity);
    }
  }

  if (!command_line->HasSwitch(switches::kLogItems) &&
      settings->log_items != LOG_ITEMS_DEFAULT) {
    std::string log_items_str;
    if (settings->log_items == LOG_ITEMS_NONE) {
      log_items_str = std::string(switches::kLogItems_None);
    } else {
      std::vector<std::string_view> added_items;
      if (settings->log_items & LOG_ITEMS_FLAG_PROCESS_ID) {
        added_items.emplace_back(switches::kLogItems_PId);
      }
      if (settings->log_items & LOG_ITEMS_FLAG_THREAD_ID) {
        added_items.emplace_back(switches::kLogItems_TId);
      }
      if (settings->log_items & LOG_ITEMS_FLAG_TIME_STAMP) {
        added_items.emplace_back(switches::kLogItems_TimeStamp);
      }
      if (settings->log_items & LOG_ITEMS_FLAG_TICK_COUNT) {
        added_items.emplace_back(switches::kLogItems_TickCount);
      }
      if (!added_items.empty()) {
        log_items_str = base::JoinString(added_items, ",");
      }
    }
    if (!log_items_str.empty()) {
      command_line->AppendSwitchASCII(switches::kLogItems, log_items_str);
    }
  }

  if (settings->javascript_flags.length > 0) {
    command_line->AppendSwitchASCII(
        blink::switches::kJavaScriptFlags,
        CefString(&settings->javascript_flags).ToString());
  }

  if (settings->resources_dir_path.length > 0) {
    base::FilePath file_path =
        base::FilePath(CefString(&settings->resources_dir_path));
    if (!file_path.empty()) {
      command_line->AppendSwitchPath(switches::kResourcesDirPath, file_path);
    }
  }

  if (settings->locales_dir_path.length > 0) {
    base::FilePath file_path =
        base::FilePath(CefString(&settings->locales_dir_path));
    if (!file_path.empty()) {
      command_line->AppendSwitchPath(switches::kLocalesDirPath, file_path);
    }
  }

  if (settings->remote_debugging_port >= 1024 &&
      settings->remote_debugging_port <= 65535) {
    command_line->AppendSwitchASCII(
        switches::kRemoteDebuggingPort,
        base::NumberToString(settings->remote_debugging_port));
  }

  if (settings->uncaught_exception_stack_size > 0) {
    command_line->AppendSwitchASCII(
        switches::kUncaughtExceptionStackSize,
        base::NumberToString(settings->uncaught_exception_stack_size));
  }

  std::vector<std::string> disable_features;

  if (!!settings->multi_threaded_message_loop) {
    // Disable EnableHangWatcher when running with multi-threaded-message-loop
    // to avoid shutdown crashes (see issue #3403).
    DisableFeatureByDefault(base::kEnableHangWatcher, disable_features);
  }

#if BUILDFLAG(IS_WIN)
  // Disable TcpSocketIoCompletionPortWin which breaks embedded test servers.
  // See https://crbug.com/40287434#comment36
  DisableFeatureByDefault(net::features::kTcpSocketIoCompletionPortWin,
                          disable_features);
#endif  // BUILDFLAG(IS_WIN)

  for (const auto& name : extra_disable_features) {
    if (!name.empty()) {
      disable_features.push_back(name);
    }
  }

  // Disable features that break CEF APIs.
  // -- KillOnInvalidNavigationHeaders kills the renderer when a navigation
  //    request carries headers outside the browser allowlist (Origin,
  //    Content-Type, User-Agent, Upgrade-Insecure-Requests, Sec-Purpose,
  //    DNT). CefRequest::SetHeaderMap + CefFrame::LoadRequest legitimately
  //    attaches arbitrary client-supplied headers, so the check kills the
  //    renderer on any such navigation. Disabling restores prior behavior
  //    pending a proper fix. See issue #4177.
  DisableFeatureByDefault(features::kKillOnInvalidNavigationHeaders,
                          disable_features);

  if (!disable_features.empty()) {
    DCHECK(!base::FeatureList::GetInstance());
    std::string disable_features_str =
        command_line->GetSwitchValueASCII(switches::kDisableFeatures);
    if (!disable_features_str.empty()) {
      for (std::string_view feature_name :
           base::FeatureList::SplitFeatureListString(disable_features_str)) {
        if (!std::ranges::contains(disable_features, feature_name)) {
          disable_features.emplace_back(feature_name);
        }
      }
    }
    command_line->RemoveSwitch(switches::kDisableFeatures);
    command_line->AppendSwitchASCII(switches::kDisableFeatures,
                                    base::JoinString(disable_features, ","));
  }
}

void CallOnBeforeCommandLineProcessing(CefRefPtr<CefApp> application,
                                       const std::string& process_type,
                                       base::CommandLine* command_line) {
  if (!application) {
    return;
  }
  // Give the application a chance to view/modify the command line.
  CefRefPtr<CefCommandLineImpl> command_line_ptr(
      new CefCommandLineImpl(command_line, false, false));
  application->OnBeforeCommandLineProcessing(process_type,
                                             command_line_ptr.get());
  std::ignore = command_line_ptr->Detach(nullptr);
}

void InitLogging(const base::CommandLine* command_line) {
  InitLoggingImpl(command_line);
}

}  // namespace main_delegate_util
