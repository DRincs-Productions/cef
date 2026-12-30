// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cef/libcef/browser/roves/roves_browser_context.h"

#include <utility>

#include "base/files/file_util.h"
#include "base/path_service.h"
#include "cef/libcef/browser/download_manager_delegate.h"
#include "cef/libcef/browser/roves/roves_browser_main_parts.h"
#include "cef/libcef/browser/roves/roves_permission_manager.h"
#include "cef/libcef/browser/thread_util.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/simple_dependency_manager.h"
#include "components/keyed_service/core/simple_factory_key.h"
#include "components/keyed_service/core/simple_key_map.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/render_process_host.h"
#include "headless/lib/browser/headless_browser_context_options.h"
#include "headless/lib/browser/headless_client_hints_controller_delegate.h"
#include "headless/lib/browser/headless_request_context_manager.h"
#include "net/http/http_util.h"

RovesBrowserContext::RovesBrowserContext(
    const CefRequestContextSettings& settings)
    : CefBrowserContext(settings) {}

RovesBrowserContext::~RovesBrowserContext() = default;

bool RovesBrowserContext::IsInitialized() const {
  CEF_REQUIRE_UIT();
  return !!key_;
}

void RovesBrowserContext::StoreOrTriggerInitCallback(
    base::OnceClosure callback) {
  CEF_REQUIRE_UIT();
  // Initialization is synchronous (see RovesMainDelegate).
  std::move(callback).Run();
}

void RovesBrowserContext::Initialize() {
  CefBrowserContext::Initialize();

  // An empty cache path means an in-memory ("incognito") context. Content
  // still needs an absolute path for the context; use the executable's
  // directory as Headless does, nothing is written there.
  if (!cache_path_.empty()) {
    path_ = cache_path_;
  } else {
    base::PathService::Get(base::DIR_EXE, &path_);
  }

  key_ = std::make_unique<SimpleFactoryKey>(path_, IsOffTheRecord());
  SimpleKeyMap::GetInstance()->Associate(this, key_.get());

  // This must be called before creating any services to avoid hitting
  // DependencyManager::AssertContextWasntDestroyed when creating/destroying
  // multiple browser contexts (due to pointer address reuse).
  BrowserContextDependencyManager::GetInstance()->CreateBrowserContextServices(
      this);

  auto* main_parts = RovesBrowserMainParts::Get();
  CHECK(main_parts);
  headless::HeadlessBrowserContext::CreateParams params;
  params.user_data_dir = cache_path_;
  params.incognito_mode = cache_path_.empty();
  const std::string accept_language =
      CefString(&settings_.accept_language_list).ToString();
  if (!accept_language.empty()) {
    params.accept_language = net::HttpUtil::ExpandLanguageList(accept_language);
  }
  options_ = std::make_unique<headless::HeadlessBrowserContextOptions>(
      main_parts->headless_options(), std::move(params));
  request_context_manager_ =
      std::make_unique<headless::HeadlessRequestContextManager>(
          options_.get(), cache_path_, main_parts->os_crypt_async());

  permission_manager_ = std::make_unique<RovesPermissionManager>();
  hints_delegate_ =
      std::make_unique<headless::HeadlessClientHintsControllerDelegate>();
}

void RovesBrowserContext::Shutdown() {
  CefBrowserContext::Shutdown();

  NotifyWillBeDestroyed();

  // The DownloadManager outlives this object (content::BrowserContext owns
  // it) and calls its delegate on shutdown: detach the delegate first.
  if (download_manager_delegate_) {
    GetDownloadManager()->SetDelegate(nullptr);
    download_manager_delegate_.reset();
  }

  // Remove any BrowserContextKeyedServiceFactory associations. The
  // SimpleDependencyManager goes after the BrowserContextDependencyManager
  // (see CEF's former AlloyBrowserContext::Shutdown).
  DependencyManager::PerformInterlockedTwoPhaseShutdown(
      BrowserContextDependencyManager::GetInstance(), this,
      SimpleDependencyManager::GetInstance(), key_.get());
  SimpleKeyMap::GetInstance()->Dissociate(this);
  key_.reset();

  // Must run before the context is deleted so that objects bound to the
  // storage partitions can clean up on the IO thread.
  ShutdownStoragePartitions();
}

void RovesBrowserContext::ConfigureNetworkContextParams(
    bool in_memory,
    const base::FilePath& relative_partition_path,
    network::mojom::NetworkContextParams* network_context_params,
    cert_verifier::mojom::CertVerifierCreationParams*
        cert_verifier_creation_params) {
  request_context_manager_->ConfigureNetworkContextParams(
      in_memory, relative_partition_path, network_context_params,
      cert_verifier_creation_params);
}

std::unique_ptr<content::ZoomLevelDelegate>
RovesBrowserContext::CreateZoomLevelDelegate(
    const base::FilePath& partition_path) {
  return nullptr;
}

base::FilePath RovesBrowserContext::GetPath() const {
  return path_;
}

bool RovesBrowserContext::IsOffTheRecord() {
  return cache_path_.empty();
}

content::DownloadManagerDelegate*
RovesBrowserContext::GetDownloadManagerDelegate() {
  // Same CEF delegate the Chrome bootstrap creates inside
  // ChromeDownloadManagerDelegate, used here on its own. GetDownloadManager()
  // may call back into this method; it sets the manager before that.
  if (!download_manager_delegate_) {
    download_manager_delegate_ =
        cef::DownloadManagerDelegate::Create(GetDownloadManager());
  }
  return download_manager_delegate_.get();
}

content::BrowserPluginGuestManager* RovesBrowserContext::GetGuestManager() {
  return nullptr;
}

storage::SpecialStoragePolicy* RovesBrowserContext::GetSpecialStoragePolicy() {
  return nullptr;
}

content::PlatformNotificationService*
RovesBrowserContext::GetPlatformNotificationService() {
  return nullptr;
}

content::PushMessagingService* RovesBrowserContext::GetPushMessagingService() {
  return nullptr;
}

content::StorageNotificationService*
RovesBrowserContext::GetStorageNotificationService() {
  return nullptr;
}

content::SSLHostStateDelegate* RovesBrowserContext::GetSSLHostStateDelegate() {
  return nullptr;
}

content::PermissionControllerDelegate*
RovesBrowserContext::GetPermissionControllerDelegate() {
  return permission_manager_.get();
}

content::ClientHintsControllerDelegate*
RovesBrowserContext::GetClientHintsControllerDelegate() {
  return hints_delegate_.get();
}

content::BackgroundFetchDelegate*
RovesBrowserContext::GetBackgroundFetchDelegate() {
  return nullptr;
}

content::BackgroundSyncController*
RovesBrowserContext::GetBackgroundSyncController() {
  return nullptr;
}

content::BrowsingDataRemoverDelegate*
RovesBrowserContext::GetBrowsingDataRemoverDelegate() {
  return nullptr;
}

content::ReduceAcceptLanguageControllerDelegate*
RovesBrowserContext::GetReduceAcceptLanguageControllerDelegate() {
  return nullptr;
}

content::OriginTrialsControllerDelegate*
RovesBrowserContext::GetOriginTrialsControllerDelegate() {
  return nullptr;
}
