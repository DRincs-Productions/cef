// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_BROWSER_ROVES_ROVES_BROWSER_CONTEXT_H_
#define CEF_LIBCEF_BROWSER_ROVES_ROVES_BROWSER_CONTEXT_H_

#include <memory>

#include "cef/libcef/browser/browser_context.h"
#include "content/public/browser/browser_context.h"

class SimpleFactoryKey;

namespace cef {
class DownloadManagerDelegate;
}

namespace headless {
class HeadlessBrowserContextOptions;
class HeadlessClientHintsControllerDelegate;
class HeadlessPermissionManager;
class HeadlessRequestContextManager;
}  // namespace headless

namespace network::mojom {
class NetworkContextParams;
}
namespace cert_verifier::mojom {
class CertVerifierCreationParams;
}

// CefBrowserContext of the Roves content-layer bootstrap: a plain
// content::BrowserContext, without Chrome's Profile. The network context
// (cache, cookies, proxy, certificate verifier) is configured by Chromium's
// HeadlessRequestContextManager, as in headless/lib/browser/
// headless_browser_context_impl.cc.
class RovesBrowserContext : public CefBrowserContext,
                            public content::BrowserContext {
 public:
  explicit RovesBrowserContext(const CefRequestContextSettings& settings);
  RovesBrowserContext(const RovesBrowserContext&) = delete;
  RovesBrowserContext& operator=(const RovesBrowserContext&) = delete;

  static RovesBrowserContext* From(content::BrowserContext* context) {
    return static_cast<RovesBrowserContext*>(context);
  }

  // Called from RovesContentBrowserClient.
  void ConfigureNetworkContextParams(
      bool in_memory,
      const base::FilePath& relative_partition_path,
      network::mojom::NetworkContextParams* network_context_params,
      cert_verifier::mojom::CertVerifierCreationParams*
          cert_verifier_creation_params);

  // CefBrowserContext overrides.
  content::BrowserContext* AsBrowserContext() override { return this; }
  bool IsInitialized() const override;
  void StoreOrTriggerInitCallback(base::OnceClosure callback) override;
  void Initialize() override;
  void Shutdown() override;

  // content::BrowserContext overrides.
  std::unique_ptr<content::ZoomLevelDelegate> CreateZoomLevelDelegate(
      const base::FilePath& partition_path) override;
  base::FilePath GetPath() const override;
  bool IsOffTheRecord() override;
  content::DownloadManagerDelegate* GetDownloadManagerDelegate() override;
  content::BrowserPluginGuestManager* GetGuestManager() override;
  storage::SpecialStoragePolicy* GetSpecialStoragePolicy() override;
  content::PlatformNotificationService* GetPlatformNotificationService()
      override;
  content::PushMessagingService* GetPushMessagingService() override;
  content::StorageNotificationService* GetStorageNotificationService() override;
  content::SSLHostStateDelegate* GetSSLHostStateDelegate() override;
  content::PermissionControllerDelegate* GetPermissionControllerDelegate()
      override;
  content::ClientHintsControllerDelegate* GetClientHintsControllerDelegate()
      override;
  content::BackgroundFetchDelegate* GetBackgroundFetchDelegate() override;
  content::BackgroundSyncController* GetBackgroundSyncController() override;
  content::BrowsingDataRemoverDelegate* GetBrowsingDataRemoverDelegate()
      override;
  content::ReduceAcceptLanguageControllerDelegate*
  GetReduceAcceptLanguageControllerDelegate() override;
  content::OriginTrialsControllerDelegate* GetOriginTrialsControllerDelegate()
      override;

 private:
  ~RovesBrowserContext() override;

  base::FilePath path_;
  std::unique_ptr<SimpleFactoryKey> key_;
  std::unique_ptr<headless::HeadlessBrowserContextOptions> options_;
  std::unique_ptr<headless::HeadlessRequestContextManager>
      request_context_manager_;
  // TODO(roves): forward permission requests to CefPermissionHandler
  // (OnShowPermissionPrompt) instead of Headless' fixed policy.
  std::unique_ptr<headless::HeadlessPermissionManager> permission_manager_;
  std::unique_ptr<headless::HeadlessClientHintsControllerDelegate>
      hints_delegate_;
  // CEF's download delegate (CefDownloadHandler), created on first use.
  std::unique_ptr<cef::DownloadManagerDelegate> download_manager_delegate_;
};

#endif  // CEF_LIBCEF_BROWSER_ROVES_ROVES_BROWSER_CONTEXT_H_
