// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cef/libcef/browser/roves/roves_browser_main_parts.h"

#include <utility>
#include <vector>

#include "base/task/thread_pool.h"
#include "cef/libcef/browser/context.h"
#include "cef/libcef/common/app_manager.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "content/public/common/result_codes.h"

namespace {
RovesBrowserMainParts* g_main_parts = nullptr;
}  // namespace

RovesBrowserMainParts::RovesBrowserMainParts() = default;

RovesBrowserMainParts::~RovesBrowserMainParts() {
  if (g_main_parts == this) {
    g_main_parts = nullptr;
  }
}

// static
RovesBrowserMainParts* RovesBrowserMainParts::Get() {
  return g_main_parts;
}

int RovesBrowserMainParts::PreMainMessageLoopRun() {
  g_main_parts = this;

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
  return content::RESULT_CODE_NORMAL_EXIT;
}

void RovesBrowserMainParts::PostMainMessageLoopRun() {
  global_request_context_ = nullptr;
}
