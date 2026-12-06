// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_COMMON_ROVES_ROVES_MAIN_DELEGATE_H_
#define CEF_LIBCEF_COMMON_ROVES_ROVES_MAIN_DELEGATE_H_

#include <memory>
#include <optional>
#include <string>
#include <variant>

#include "base/memory/raw_ptr.h"
#include "cef/include/cef_app.h"
#include "cef/libcef/common/app_manager.h"
#include "cef/libcef/common/resource_bundle_delegate.h"
#include "cef/libcef/common/roves/roves_content_client.h"
#include "cef/libcef/common/task_runner_manager.h"
#include "content/public/app/content_main_delegate.h"

class CefMainRunner;
class RovesContentBrowserClient;
class RovesContentRendererClient;

// Roves content-layer bootstrap (BUILDFLAG(ROVES_CONTENT_BOOTSTRAP)): starts
// libcef on //content directly, without Chrome's ChromeMainDelegate,
// BrowserProcess or Profile. Same role as ChromeMainDelegateCef.
class RovesMainDelegate : public content::ContentMainDelegate,
                          public CefAppManager,
                          public CefTaskRunnerManager {
 public:
  // |runner| and |settings| are non-nullptr in the main process only.
  RovesMainDelegate(CefMainRunner* runner,
                    CefSettings* settings,
                    CefRefPtr<CefApp> application);

  RovesMainDelegate(const RovesMainDelegate&) = delete;
  RovesMainDelegate& operator=(const RovesMainDelegate&) = delete;

  ~RovesMainDelegate() override;

  // Called from CefMainRunner on the UI thread before shutdown.
  void CleanupOnUIThread();

  // content::ContentMainDelegate overrides.
  std::optional<int> BasicStartupComplete() override;
  void PreSandboxStartup() override;
  void SandboxInitialized(const std::string& process_type) override;
  std::optional<int> PreBrowserMain() override;
  std::variant<int, content::MainFunctionParams> RunProcess(
      const std::string& process_type,
      content::MainFunctionParams main_function_params) override;
  void ProcessExiting(const std::string& process_type) override;
#if BUILDFLAG(IS_LINUX)
  void ZygoteForked() override;
#endif
  content::ContentClient* CreateContentClient() override;
  content::ContentBrowserClient* CreateContentBrowserClient() override;
  content::ContentRendererClient* CreateContentRendererClient() override;

  // CefAppManager overrides.
  CefRefPtr<CefApp> GetApplication() override { return application_; }
  content::ContentClient* GetContentClient() override {
    return &content_client_;
  }
  CefRefPtr<CefRequestContext> GetGlobalRequestContext() override;
  CefBrowserContext* CreateNewBrowserContext(
      const CefRequestContextSettings& settings,
      base::OnceClosure initialized_cb) override;

  // CefTaskRunnerManager overrides.
  scoped_refptr<base::SingleThreadTaskRunner> GetBackgroundTaskRunner()
      override;
  scoped_refptr<base::SingleThreadTaskRunner> GetUserVisibleTaskRunner()
      override;
  scoped_refptr<base::SingleThreadTaskRunner> GetUserBlockingTaskRunner()
      override;
  scoped_refptr<base::SingleThreadTaskRunner> GetRenderTaskRunner() override;
  scoped_refptr<base::SingleThreadTaskRunner> GetWebWorkerTaskRunner() override;

 private:
  void InitializeResourceBundle();

  const raw_ptr<CefMainRunner> runner_;
  const raw_ptr<CefSettings> settings_;
  CefRefPtr<CefApp> application_;

  RovesContentClient content_client_;
  std::unique_ptr<RovesContentBrowserClient> browser_client_;
  std::unique_ptr<RovesContentRendererClient> renderer_client_;

  CefResourceBundleDelegate resource_bundle_delegate_;
};

#endif  // CEF_LIBCEF_COMMON_ROVES_ROVES_MAIN_DELEGATE_H_
