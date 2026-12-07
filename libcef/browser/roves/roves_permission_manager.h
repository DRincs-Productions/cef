// Copyright 2026 The Chromium Embedded Framework Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_BROWSER_ROVES_ROVES_PERMISSION_MANAGER_H_
#define CEF_LIBCEF_BROWSER_ROVES_ROVES_PERMISSION_MANAGER_H_
#pragma once

#include <map>
#include <utility>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "cef/include/internal/cef_types.h"
#include "content/public/browser/permission_controller_delegate.h"
#include "url/origin.h"

// Permission decisions of the Roves content-layer bootstrap. Requests that
// Chrome would prompt for go to CefPermissionHandler::OnShowPermissionPrompt
// (the same CEF API and permission bits as libcef/browser/permission_prompt.cc
// with the Chrome bootstrap); the client's answer is kept for the session.
// Types Chrome allows or blocks by default (content_settings_registry.cc)
// are answered without a prompt. Chrome's components/permissions stack is
// not used: it adds about 1,500 C++ sources of prompt UI, prediction and
// auto-blocking that an embedder forwarding every prompt does not need.
class RovesPermissionManager : public content::PermissionControllerDelegate {
 public:
  RovesPermissionManager();
  RovesPermissionManager(const RovesPermissionManager&) = delete;
  RovesPermissionManager& operator=(const RovesPermissionManager&) = delete;
  ~RovesPermissionManager() override;

  // content::PermissionControllerDelegate:
  void RequestPermissionsFromCurrentDocument(
      content::RenderFrameHost* render_frame_host,
      const content::PermissionRequestDescription& request_description,
      base::OnceCallback<void(const std::vector<content::PermissionResult>&)>
          callback) override;
  blink::mojom::PermissionStatus GetPermissionStatus(
      const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
      const GURL& requesting_origin,
      const GURL& embedding_origin) override;
  content::PermissionResult GetPermissionResultForOriginWithoutContext(
      const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
      const url::Origin& requesting_origin,
      const url::Origin& embedding_origin) override;
  content::PermissionResult GetPermissionResultForCurrentDocument(
      const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
      content::RenderFrameHost* render_frame_host,
      bool should_include_device_status) override;
  content::PermissionResult GetPermissionResultForWorker(
      const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
      content::RenderProcessHost* render_process_host,
      const GURL& worker_origin) override;
  content::PermissionResult GetPermissionResultForEmbeddedRequester(
      const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
      content::RenderFrameHost* render_frame_host,
      const url::Origin& overridden_origin) override;
  void ResetPermission(blink::PermissionType permission,
                       const GURL& requesting_origin,
                       const GURL& embedding_origin) override;

 private:
  using ResultCallback =
      base::OnceCallback<void(const std::vector<content::PermissionResult>&)>;

  blink::mojom::PermissionStatus GetStatus(
      const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
      const url::Origin& origin) const;

  // Runs on the UI thread with the client's answer to a prompt.
  void OnPromptResult(url::Origin origin,
                      uint32_t prompted_types,
                      std::vector<blink::mojom::PermissionDescriptorPtr>
                          permissions,
                      ResultCallback callback,
                      cef_permission_request_result_t result);

  // CEF permission bits the client accepted or denied, per requesting origin.
  std::map<url::Origin, uint32_t> granted_;
  std::map<url::Origin, uint32_t> denied_;

  base::WeakPtrFactory<RovesPermissionManager> weak_ptr_factory_{this};
};

#endif  // CEF_LIBCEF_BROWSER_ROVES_ROVES_PERMISSION_MANAGER_H_
