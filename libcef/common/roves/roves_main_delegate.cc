// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cef/libcef/common/roves/roves_main_delegate.h"

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/logging/logging_settings.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "cef/libcef/browser/main_runner.h"
#include "cef/libcef/browser/roves/roves_browser_context.h"
#include "cef/libcef/browser/roves/roves_content_browser_client.h"
#include "cef/libcef/common/cef_switches.h"
#include "cef/libcef/common/crash_reporting.h"
#include "cef/libcef/common/main_delegate_util.h"
#include "cef/libcef/common/resource_util.h"
#include "cef/libcef/renderer/roves/roves_content_renderer_client.h"
#include "chrome/common/chrome_paths.h"
#include "content/public/common/content_switches.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_paths.h"
#include "ui/base/ui_base_switches.h"

#if BUILDFLAG(IS_MAC)
#include "cef/libcef/common/util_mac.h"
#elif BUILDFLAG(IS_POSIX)
#include "cef/libcef/common/util_linux.h"
#endif

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/win/windows_handle_util.h"
#include "ui/base/resource/resource_bundle_win.h"
#endif

namespace {

// Replaces logging::InitChromeLogging, which //chrome/common/logging_chrome.cc
// provides in the Chrome bootstrap. Without it Chromium's default applies:
// every message, the page's console included, in debug.log next to the
// executable on Windows and on stderr elsewhere. A game wants neither, so
// nothing is written unless asked: --log-file=<path> (CefSettings.log_file)
// logs to that file, --enable-logging to stderr. Errors always reach stderr.
void InitLogDestination(const base::CommandLine& command_line,
                        const std::string& process_type) {
  logging::LoggingSettings settings;
  settings.logging_dest = logging::LOG_NONE;

  if (process_type.empty()) {
    const base::FilePath log_file =
        command_line.GetSwitchValuePath(switches::kLogFile);
    if (!log_file.empty()) {
      settings.logging_dest = logging::LOG_TO_FILE;
      settings.log_file_path = log_file.value();
      settings.delete_old = logging::DELETE_OLD_LOG_FILE;
    } else if (command_line.HasSwitch(switches::kEnableLogging)) {
      settings.logging_dest = logging::LOG_TO_STDERR;
    }
  } else if (command_line.HasSwitch(switches::kEnableLogging)) {
#if BUILDFLAG(IS_WIN)
    // Sandboxed processes cannot open files: the browser process passes them a
    // handle (ChildProcessLauncherHelper::PassLoggingSwitches). Duplicated as
    // InitChromeLogging does, the logging code closes the one it gets.
    uint32_t handle_value = 0;
    HANDLE log_handle = nullptr;
    if (command_line.GetSwitchValueASCII(switches::kEnableLogging) ==
            "handle" &&
        base::StringToUint(command_line.GetSwitchValueASCII(switches::kLogFile),
                           &handle_value) &&
        ::DuplicateHandle(::GetCurrentProcess(),
                          base::win::Uint32ToHandle(handle_value),
                          ::GetCurrentProcess(), &log_handle, 0,
                          /*bInheritHandle=*/FALSE, DUPLICATE_SAME_ACCESS)) {
      settings.logging_dest = logging::LOG_TO_FILE;
      settings.log_file = log_handle;
    }
#else
    settings.logging_dest = logging::LOG_TO_STDERR;
#endif
  }
  logging::InitLogging(settings);
}

}  // namespace

RovesMainDelegate::RovesMainDelegate(CefMainRunner* runner,
                                     CefSettings* settings,
                                     CefRefPtr<CefApp> application)
    : runner_(runner), settings_(settings), application_(application) {
#if BUILDFLAG(IS_LINUX)
  resource_util::OverrideAssetPath();
#endif
}

RovesMainDelegate::~RovesMainDelegate() = default;

void RovesMainDelegate::CleanupOnUIThread() {
  if (browser_client_) {
    browser_client_->CleanupOnUIThread();
  }
}

std::optional<int> RovesMainDelegate::BasicStartupComplete() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

#if BUILDFLAG(IS_POSIX)
  // Read the crash configuration file. On Windows this is done from chrome_elf.
  crash_reporting::BasicStartupComplete(command_line);
#endif

  // Chrome's paths (user data, crash dumps, resources) are still used by the
  // shared libcef code; register their provider as ChromeMainDelegate does.
  chrome::RegisterPathProvider();

  const std::string& process_type =
      command_line->GetSwitchValueASCII(switches::kProcessType);
  if (process_type.empty()) {
    main_delegate_util::ApplySettings(settings_, command_line, {});
  }

  main_delegate_util::CallOnBeforeCommandLineProcessing(
      application_, process_type, command_line);

  // Call as early as possible.
  InitLogDestination(*command_line, process_type);
  main_delegate_util::InitLogging(command_line);

#if BUILDFLAG(IS_MAC)
  util_mac::BasicStartupComplete();
#endif

  return std::nullopt;
}

void RovesMainDelegate::PreSandboxStartup() {
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  const std::string& process_type =
      command_line->GetSwitchValueASCII(switches::kProcessType);

  if (process_type.empty()) {
#if BUILDFLAG(IS_MAC)
    util_mac::PreSandboxStartup();
#elif BUILDFLAG(IS_POSIX)
    util_linux::PreSandboxStartup();
#endif
  }

  resource_util::OverrideUserDataDir(settings_, command_line);

  // Initialize crash reporting state for this process/module.
  // chrome::DIR_CRASH_DUMPS must be configured before calling this function.
  crash_reporting::PreSandboxStartup(*command_line, process_type);

  InitializeResourceBundle();
}

void RovesMainDelegate::SandboxInitialized(const std::string& process_type) {
#if BUILDFLAG(IS_WIN)
  main_delegate_util::InitLogging(base::CommandLine::ForCurrentProcess());
#endif
}

std::optional<int> RovesMainDelegate::PreBrowserMain() {
  runner_->PreBrowserMain();
  return std::nullopt;
}

std::variant<int, content::MainFunctionParams> RovesMainDelegate::RunProcess(
    const std::string& process_type,
    content::MainFunctionParams main_function_params) {
  if (process_type.empty()) {
    return runner_->RunMainProcess(std::move(main_function_params));
  }
  // Let //content run the child process types it knows.
  return std::move(main_function_params);
}

void RovesMainDelegate::ProcessExiting(const std::string& process_type) {
  ui::ResourceBundle::CleanupSharedInstance();
}

#if BUILDFLAG(IS_LINUX)
void RovesMainDelegate::ZygoteForked() {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  const std::string& process_type =
      command_line->GetSwitchValueASCII(switches::kProcessType);
  // Initialize crash reporting state for the newly forked process.
  crash_reporting::ZygoteForked(command_line, process_type);
}
#endif

content::ContentClient* RovesMainDelegate::CreateContentClient() {
  return &content_client_;
}

content::ContentBrowserClient* RovesMainDelegate::CreateContentBrowserClient() {
  browser_client_ = std::make_unique<RovesContentBrowserClient>();
  return browser_client_.get();
}

content::ContentRendererClient*
RovesMainDelegate::CreateContentRendererClient() {
  renderer_client_ = std::make_unique<RovesContentRendererClient>();
  return renderer_client_.get();
}

CefRefPtr<CefRequestContext> RovesMainDelegate::GetGlobalRequestContext() {
  return browser_client_ ? browser_client_->request_context() : nullptr;
}

CefBrowserContext* RovesMainDelegate::CreateNewBrowserContext(
    const CefRequestContextSettings& settings,
    base::OnceClosure initialized_cb) {
  auto* context = new RovesBrowserContext(settings);
  context->Initialize();
  std::move(initialized_cb).Run();
  return context;
}

scoped_refptr<base::SingleThreadTaskRunner>
RovesMainDelegate::GetBackgroundTaskRunner() {
  return browser_client_ ? browser_client_->background_task_runner() : nullptr;
}

scoped_refptr<base::SingleThreadTaskRunner>
RovesMainDelegate::GetUserVisibleTaskRunner() {
  return browser_client_ ? browser_client_->user_visible_task_runner()
                         : nullptr;
}

scoped_refptr<base::SingleThreadTaskRunner>
RovesMainDelegate::GetUserBlockingTaskRunner() {
  return browser_client_ ? browser_client_->user_blocking_task_runner()
                         : nullptr;
}

scoped_refptr<base::SingleThreadTaskRunner>
RovesMainDelegate::GetRenderTaskRunner() {
  return renderer_client_ ? renderer_client_->render_task_runner() : nullptr;
}

scoped_refptr<base::SingleThreadTaskRunner>
RovesMainDelegate::GetWebWorkerTaskRunner() {
  return renderer_client_ ? renderer_client_->GetCurrentTaskRunner() : nullptr;
}

// Same steps as CEF's former AlloyMainDelegate (CEF a461a8972~1): one locale
// pack plus resources.pak and the 100%/200% packs from the resources dir.
void RovesMainDelegate::InitializeResourceBundle() {
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();

  base::FilePath resources_dir;
  if (command_line->HasSwitch(switches::kResourcesDirPath)) {
    resources_dir =
        command_line->GetSwitchValuePath(switches::kResourcesDirPath);
  }
  if (resources_dir.empty()) {
    resources_dir = resource_util::GetResourcesDir();
  }
  if (!resources_dir.empty()) {
    base::PathService::Override(chrome::DIR_RESOURCES, resources_dir);
  }

  if (command_line->HasSwitch(switches::kLocalesDirPath)) {
    const auto locales_dir =
        command_line->GetSwitchValuePath(switches::kLocalesDirPath);
    if (!locales_dir.empty()) {
      base::PathService::Override(ui::DIR_LOCALES, locales_dir);
    }
  }

#if BUILDFLAG(IS_WIN)
  auto module_handle =
      ::GetModuleHandle(CefAppManager::Get()->GetResourceDllName());
  if (!module_handle) {
    module_handle = ::GetModuleHandle(nullptr);
  }
  ui::SetResourcesDataDLL(module_handle);
#endif

  const std::string locale = command_line->GetSwitchValueASCII(switches::kLang);
  const std::string loaded_locale =
      ui::ResourceBundle::InitSharedInstanceWithLocale(
          locale.empty() ? "en-US" : locale, &resource_bundle_delegate_,
          ui::ResourceBundle::LOAD_COMMON_RESOURCES);
  if (loaded_locale.empty()) {
    LOG(ERROR) << "Could not load locale pak for " << locale;
  }

  if (resources_dir.empty()) {
    return;
  }
  CHECK(resources_dir.IsAbsolute());
  auto& bundle = ui::ResourceBundle::GetSharedInstance();
  const struct {
    const base::FilePath::CharType* name;
    ui::ResourceScaleFactor scale;
  } kPacks[] = {
      {FILE_PATH_LITERAL("resources.pak"), ui::kScaleFactorNone},
      // The 1x pack first: the 2x pack holds both 1x and 2x images.
      {FILE_PATH_LITERAL("chrome_100_percent.pak"), ui::k100Percent},
      {FILE_PATH_LITERAL("chrome_200_percent.pak"), ui::k200Percent},
  };
  for (const auto& pack : kPacks) {
    const auto path = resources_dir.Append(pack.name);
    if (base::PathExists(path)) {
      bundle.AddDataPackFromPath(path, pack.scale);
    } else {
      LOG(ERROR) << "Could not load " << path.value();
    }
  }
}
