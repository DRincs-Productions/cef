// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_BROWSER_ROVES_ROVES_BROWSER_MAIN_PARTS_H_
#define CEF_LIBCEF_BROWSER_ROVES_ROVES_BROWSER_MAIN_PARTS_H_

#include <memory>

#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "cef/libcef/browser/request_context_impl.h"
#include "content/public/browser/browser_main_parts.h"
#include "headless/public/headless_browser.h"

namespace display {
class Screen;
class ScopedNativeScreen;
}  // namespace display

namespace os_crypt_async {
class OSCryptAsync;
}

namespace views {
class LayoutProvider;
class ViewsDelegate;
}

namespace wm {
class WMState;
}

// content::BrowserMainParts of the Roves content-layer bootstrap. Creates the
// global CefRequestContext and owns the browser-wide objects that
// RovesBrowserContext borrows (Headless network options, OSCryptAsync).
class RovesBrowserMainParts : public content::BrowserMainParts {
 public:
  RovesBrowserMainParts();
  RovesBrowserMainParts(const RovesBrowserMainParts&) = delete;
  RovesBrowserMainParts& operator=(const RovesBrowserMainParts&) = delete;
  ~RovesBrowserMainParts() override;

  // Valid from PreMainMessageLoopRun() to PostMainMessageLoopRun().
  static RovesBrowserMainParts* Get();

  // content::BrowserMainParts overrides.
  void ToolkitInitialized() override;
  int PreMainMessageLoopRun() override;
  void PostMainMessageLoopRun() override;
  void PostDestroyThreads() override;

  CefRefPtr<CefRequestContextImpl> request_context() const {
    return global_request_context_;
  }
  scoped_refptr<base::SingleThreadTaskRunner> background_task_runner() const {
    return background_task_runner_;
  }
  scoped_refptr<base::SingleThreadTaskRunner> user_visible_task_runner() const {
    return user_visible_task_runner_;
  }
  scoped_refptr<base::SingleThreadTaskRunner> user_blocking_task_runner()
      const {
    return user_blocking_task_runner_;
  }

  // Browser-wide defaults for HeadlessBrowserContextOptions.
  headless::HeadlessBrowser::Options* headless_options() {
    return &headless_options_;
  }
  os_crypt_async::OSCryptAsync* os_crypt_async() {
    return os_crypt_async_.get();
  }

 private:
  headless::HeadlessBrowser::Options headless_options_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;

  CefRefPtr<CefRequestContextImpl> global_request_context_;

  scoped_refptr<base::SingleThreadTaskRunner> background_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> user_visible_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> user_blocking_task_runner_;

  // Toolkit state for CefWindow/CefBrowserView and OSR screen queries, as in
  // the former AlloyBrowserMainParts.
#if defined(USE_AURA)
  std::unique_ptr<wm::WMState> wm_state_;
  std::unique_ptr<display::Screen> screen_;
#elif BUILDFLAG(IS_MAC)
  std::unique_ptr<display::ScopedNativeScreen> screen_;
#endif
  std::unique_ptr<views::ViewsDelegate> views_delegate_;
  std::unique_ptr<views::LayoutProvider> layout_provider_;
};

#endif  // CEF_LIBCEF_BROWSER_ROVES_ROVES_BROWSER_MAIN_PARTS_H_
