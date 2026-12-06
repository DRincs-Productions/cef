// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cef/libcef/browser/roves/roves_browser_main_parts.h"

#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/task/thread_pool.h"
#include "cef/libcef/browser/alloy/dialogs/alloy_constrained_window_views_client.h"
#include "cef/libcef/browser/context.h"
#include "cef/libcef/browser/file_dialog_runner.h"
#include "cef/libcef/common/app_manager.h"
#include "components/color/color_mixers.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "content/public/common/result_codes.h"
#include "ui/color/color_provider_manager.h"
#include "ui/display/screen.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/views_delegate.h"

#if defined(USE_AURA)
#include "ui/aura/env.h"
#include "ui/views/widget/desktop_aura/desktop_screen.h"
#include "ui/wm/core/wm_state.h"
#endif

#if !BUILDFLAG(IS_MAC)
#include "ui/views/test/desktop_test_views_delegate.h"
#endif

namespace {
RovesBrowserMainParts* g_main_parts = nullptr;
}  // namespace

RovesBrowserMainParts::RovesBrowserMainParts() = default;

RovesBrowserMainParts::~RovesBrowserMainParts() {
  constrained_window::SetConstrainedWindowViewsClient(nullptr);
  if (g_main_parts == this) {
    g_main_parts = nullptr;
  }
}

// static
RovesBrowserMainParts* RovesBrowserMainParts::Get() {
  return g_main_parts;
}

void RovesBrowserMainParts::ToolkitInitialized() {
  // Based on the former AlloyBrowserMainParts::ToolkitInitialized, without
  // the Chrome color mixers and JavaScript app-modal dialog views.
  SetConstrainedWindowViewsClient(
      CreateAlloyConstrainedWindowViewsClient(nullptr));
#if defined(USE_AURA)
  CHECK(aura::Env::GetInstance());
  wm_state_ = std::make_unique<wm::WMState>();
#endif

#if BUILDFLAG(IS_MAC)
  // TODO(roves): a ViewsDelegate and LayoutProvider without ChromeViewsDelegate
  // for the macOS content-only bootstrap.
#else
  views_delegate_ = std::make_unique<views::DesktopTestViewsDelegate>();
#endif

  ui::ColorProviderManager::Get().AppendColorProviderInitializer(
      base::BindRepeating(color::AddComponentsColorMixers));
}

int RovesBrowserMainParts::PreMainMessageLoopRun() {
  g_main_parts = this;

#if defined(USE_AURA)
  screen_ = views::CreateDesktopScreen();
#elif BUILDFLAG(IS_MAC)
  screen_ = std::make_unique<display::ScopedNativeScreen>();
#endif

  // Register custom schemes with ChildProcessSecurityPolicy now that
  // FeatureList has been initialized.
  CefAppManager::Get()->RegisterCustomSchemesWithPolicy();

  background_task_runner_ = base::ThreadPool::CreateSingleThreadTaskRunner(
      {base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN, base::MayBlock()});
  user_visible_task_runner_ = base::ThreadPool::CreateSingleThreadTaskRunner(
      {base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN, base::MayBlock()});
  user_blocking_task_runner_ = base::ThreadPool::CreateSingleThreadTaskRunner(
      {base::TaskPriority::USER_BLOCKING,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN, base::MayBlock()});

  // Cookie encryption keys, as Headless does without a local state
  // (HeadlessBrowserImpl::CreateOSCryptAsync): no key provider on Windows.
  // TODO(roves): Keychain / Secret Service providers on macOS and Linux.
  os_crypt_async_ = std::make_unique<os_crypt_async::OSCryptAsync>(
      std::vector<std::pair<size_t,
                            std::unique_ptr<os_crypt_async::KeyProvider>>>());

  const auto& cef_settings = CefContext::Get()->settings();
  headless_options_.incognito_mode = cef_settings.cache_path.length == 0;
  headless_options_.accept_language =
      CefString(&cef_settings.accept_language_list).ToString();
  // embedder_support honours --user-agent and the CEF product switch.
  headless_options_.user_agent =
      content::GetContentClient()->browser()->GetUserAgent();

  CefRequestContextSettings settings;
  CefContext::Get()->PopulateGlobalRequestContextSettings(&settings);
  global_request_context_ =
      CefRequestContextImpl::CreateGlobalRequestContext(settings);

  // Default file dialogs go through CefDialogHandler first.
  file_dialog_runner::RegisterFactory();

  // Initialize theme configuration (high contrast, dark mode, etc).
  ui::NativeTheme::GetInstanceForNativeUi();

  return content::RESULT_CODE_NORMAL_EXIT;
}

void RovesBrowserMainParts::PostMainMessageLoopRun() {
  global_request_context_ = nullptr;
}

void RovesBrowserMainParts::PostDestroyThreads() {
  views_delegate_.reset();
}
