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
#include "components/embedder_support/user_agent_utils.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "content/public/common/result_codes.h"
#include "net/http/http_util.h"
#include "ui/color/color_provider_manager.h"
#include "ui/display/screen.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/views_delegate.h"

#if BUILDFLAG(IS_LINUX)
#include "ui/base/cursor/cursor_factory.h"
#include "ui/linux/linux_ui.h"
#include "ui/linux/linux_ui_factory.h"
#endif

#if defined(USE_AURA)
#include "ui/aura/env.h"
#include "ui/views/buildflags.h"
#include "ui/views/widget/desktop_aura/desktop_screen.h"
#include "ui/views/widget/native_widget_aura.h"
#include "ui/wm/core/wm_state.h"
#if BUILDFLAG(ENABLE_DESKTOP_AURA)
#include "ui/views/widget/desktop_aura/desktop_native_widget_aura.h"
#endif
#endif

namespace {
RovesBrowserMainParts* g_main_parts = nullptr;

// Picks the native widget for CefWindow/CefBrowserView widgets, as
// views::DesktopTestViewsDelegate (testonly) and ChromeViewsDelegate do: a
// desktop widget for top-level windows, menus and tooltips, a child
// NativeWidgetAura otherwise. On macOS the default (NativeWidgetMac) is used.
class RovesViewsDelegate : public views::ViewsDelegate {
 public:
  void OnBeforeWidgetInit(
      views::Widget::InitParams* params,
      views::internal::NativeWidgetDelegate* delegate) override {
#if BUILDFLAG(ENABLE_DESKTOP_AURA)
    if (params->native_widget) {
      return;
    }
    if (params->parent && params->child &&
        params->type != views::Widget::InitParams::TYPE_MENU &&
        params->type != views::Widget::InitParams::TYPE_TOOLTIP) {
      params->native_widget = new views::NativeWidgetAura(delegate);
    } else {
      params->native_widget = new views::DesktopNativeWidgetAura(delegate);
    }
#endif
  }
};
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

  views_delegate_ = std::make_unique<RovesViewsDelegate>();
  layout_provider_ = std::make_unique<views::LayoutProvider>();

#if BUILDFLAG(IS_LINUX)
  // As in content shell (shell_browser_main_parts.cc) and the former Alloy
  // bootstrap: system theme, font settings and cursor theme from GTK/Qt.
  // Null with multi-threaded-message-loop (see CefUiThread).
  if (auto* linux_ui = ui::GetDefaultLinuxUi()) {
    ui::LinuxUi::SetInstance(linux_ui);
    ui::CursorFactory::GetInstance()->ObserveThemeChanges();
  }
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
  headless_options_.accept_language = net::HttpUtil::ExpandLanguageList(
      CefString(&cef_settings.accept_language_list).ToString());
  // embedder_support honours --user-agent and the CEF product switch.
  headless_options_.user_agent =
      embedder_support::GetUserAgent();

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
#if BUILDFLAG(IS_LINUX)
  ui::LinuxUi::SetInstance(nullptr);
#endif
}

void RovesBrowserMainParts::PostDestroyThreads() {
  layout_provider_.reset();
  views_delegate_.reset();
}
