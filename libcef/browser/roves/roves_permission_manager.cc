// Copyright 2026 The Chromium Embedded Framework Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cef/libcef/browser/roves/roves_permission_manager.h"

#include <optional>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "cef/include/cef_permission_handler.h"
#include "cef/libcef/browser/browser_host_base.h"
#include "cef/libcef/browser/thread_util.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"

namespace {

using blink::PermissionType;
using blink::mojom::PermissionStatus;

uint64_t g_next_prompt_id = 0;

// What happens to a request of each type. kPrompt types carry the CEF bit
// passed to OnShowPermissionPrompt (the mapping used by
// libcef/browser/permission_prompt.cc, from blink::PermissionType instead of
// permissions::RequestType). The others follow Chrome's defaults in
// components/content_settings/core/browser/content_settings_registry.cc and
// Chrome's permission contexts.
enum class Policy { kGrant, kDeny, kPrompt };

struct Decision {
  Policy policy;
  uint32_t cef_type = CEF_PERMISSION_TYPE_NONE;
};

Decision GetDecision(PermissionType type) {
  const auto prompt = [](uint32_t cef_type) {
    return Decision{Policy::kPrompt, cef_type};
  };
  switch (type) {
    case PermissionType::MIDI_SYSEX:
      return prompt(CEF_PERMISSION_TYPE_MIDI_SYSEX);
    case PermissionType::NOTIFICATIONS:
      return prompt(CEF_PERMISSION_TYPE_NOTIFICATIONS);
    case PermissionType::GEOLOCATION:
    case PermissionType::GEOLOCATION_APPROXIMATE:
      return prompt(CEF_PERMISSION_TYPE_GEOLOCATION);
    case PermissionType::AUDIO_CAPTURE:
      return prompt(CEF_PERMISSION_TYPE_MIC_STREAM);
    case PermissionType::VIDEO_CAPTURE:
      return prompt(CEF_PERMISSION_TYPE_CAMERA_STREAM);
    case PermissionType::IDLE_DETECTION:
      return prompt(CEF_PERMISSION_TYPE_IDLE_DETECTION);
    case PermissionType::CLIPBOARD_READ_WRITE:
      return prompt(CEF_PERMISSION_TYPE_CLIPBOARD);
    case PermissionType::VR:
      return prompt(CEF_PERMISSION_TYPE_VR_SESSION);
    case PermissionType::AR:
      return prompt(CEF_PERMISSION_TYPE_AR_SESSION);
    case PermissionType::HAND_TRACKING:
      return prompt(CEF_PERMISSION_TYPE_HAND_TRACKING);
    case PermissionType::STORAGE_ACCESS_GRANT:
      return prompt(CEF_PERMISSION_TYPE_STORAGE_ACCESS);
    case PermissionType::TOP_LEVEL_STORAGE_ACCESS:
      return prompt(CEF_PERMISSION_TYPE_TOP_LEVEL_STORAGE_ACCESS);
    case PermissionType::CAMERA_PAN_TILT_ZOOM:
      return prompt(CEF_PERMISSION_TYPE_CAMERA_PAN_TILT_ZOOM);
    case PermissionType::WINDOW_MANAGEMENT:
      return prompt(CEF_PERMISSION_TYPE_WINDOW_MANAGEMENT);
    case PermissionType::LOCAL_FONTS:
      return prompt(CEF_PERMISSION_TYPE_LOCAL_FONTS);
    case PermissionType::CAPTURED_SURFACE_CONTROL:
      return prompt(CEF_PERMISSION_TYPE_CAPTURED_SURFACE_CONTROL);
    case PermissionType::KEYBOARD_LOCK:
      return prompt(CEF_PERMISSION_TYPE_KEYBOARD_LOCK);
    case PermissionType::POINTER_LOCK:
      return prompt(CEF_PERMISSION_TYPE_POINTER_LOCK);
    case PermissionType::WEB_APP_INSTALLATION:
      return prompt(CEF_PERMISSION_TYPE_WEB_APP_INSTALLATION);
    case PermissionType::LOCAL_NETWORK_ACCESS:
    case PermissionType::LOCAL_NETWORK:
      return prompt(CEF_PERMISSION_TYPE_LOCAL_NETWORK);
    case PermissionType::LOOPBACK_NETWORK:
      return prompt(CEF_PERMISSION_TYPE_LOOPBACK_NETWORK);

    // Allowed by default in Chrome. PERSISTENT_STORAGE is granted by
    // heuristics there (installed or engaged sites); a packaged game is the
    // only site of its player, and this keeps its saves from eviction.
    case PermissionType::MIDI:
    case PermissionType::CLIPBOARD_SANITIZED_WRITE:
    case PermissionType::WAKE_LOCK_SCREEN:
    case PermissionType::SENSORS:
    case PermissionType::BACKGROUND_SYNC:
    case PermissionType::BACKGROUND_FETCH:
    case PermissionType::PAYMENT_HANDLER:
    case PermissionType::PROTECTED_MEDIA_IDENTIFIER:
    case PermissionType::PERSISTENT_STORAGE:
      return {Policy::kGrant};

    // Blocked by default in Chrome, or without a CEF prompt type
    // (display capture goes through CefPermissionHandler::
    // OnRequestMediaAccessPermission instead).
    case PermissionType::WAKE_LOCK_SYSTEM:
    case PermissionType::PERIODIC_BACKGROUND_SYNC:
    case PermissionType::AUTOMATIC_FULLSCREEN:
    case PermissionType::DISPLAY_CAPTURE:
    case PermissionType::NFC:
    case PermissionType::SMART_CARD:
    case PermissionType::WEB_PRINTING:
    case PermissionType::SPEAKER_SELECTION:
    case PermissionType::NUM:
      return {Policy::kDeny};
  }
  return {Policy::kDeny};
}

Decision GetDecision(
    const blink::mojom::PermissionDescriptorPtr& permission_descriptor) {
  const std::optional<PermissionType> type =
      blink::MaybePermissionDescriptorToPermissionType(permission_descriptor);
  return type ? GetDecision(*type) : Decision{Policy::kDeny};
}

// CefPermissionPromptCallback that hands the client's answer to the UI
// thread, once.
class PromptCallback : public CefPermissionPromptCallback {
 public:
  using Callback = base::OnceCallback<void(cef_permission_request_result_t,
                                           bool /*notify_client*/)>;

  explicit PromptCallback(Callback callback) : callback_(std::move(callback)) {}
  PromptCallback(const PromptCallback&) = delete;
  PromptCallback& operator=(const PromptCallback&) = delete;

  void Continue(cef_permission_request_result_t result) override {
    if (!CEF_CURRENTLY_ON_UIT()) {
      CEF_POST_TASK(CEF_UIT,
                    base::BindOnce(&PromptCallback::Continue, this, result));
      return;
    }
    if (!callback_.is_null()) {
      // Always asynchronous, also when the client answers from inside
      // OnShowPermissionPrompt.
      CEF_POST_TASK(CEF_UIT, base::BindOnce(std::move(callback_), result,
                                            /*notify_client=*/true));
    }
  }

  [[nodiscard]] Callback Disconnect() { return std::move(callback_); }
  bool IsDisconnected() const { return callback_.is_null(); }

 private:
  Callback callback_;

  IMPLEMENT_REFCOUNTING(PromptCallback);
};

std::vector<content::PermissionResult> ToResults(
    const std::vector<PermissionStatus>& statuses) {
  std::vector<content::PermissionResult> results;
  results.reserve(statuses.size());
  for (const auto status : statuses) {
    results.emplace_back(status);
  }
  return results;
}

}  // namespace

RovesPermissionManager::RovesPermissionManager() = default;

RovesPermissionManager::~RovesPermissionManager() = default;

PermissionStatus RovesPermissionManager::GetStatus(
    const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
    const url::Origin& origin) const {
  const Decision decision = GetDecision(permission_descriptor);
  switch (decision.policy) {
    case Policy::kGrant:
      return PermissionStatus::GRANTED;
    case Policy::kDeny:
      return PermissionStatus::DENIED;
    case Policy::kPrompt:
      break;
  }
  if (auto it = granted_.find(origin);
      it != granted_.end() && (it->second & decision.cef_type)) {
    return PermissionStatus::GRANTED;
  }
  if (auto it = denied_.find(origin);
      it != denied_.end() && (it->second & decision.cef_type)) {
    return PermissionStatus::DENIED;
  }
  return PermissionStatus::ASK;
}

void RovesPermissionManager::RequestPermissionsFromCurrentDocument(
    content::RenderFrameHost* render_frame_host,
    const content::PermissionRequestDescription& request_description,
    ResultCallback callback) {
  CEF_REQUIRE_UIT();
  const url::Origin origin =
      url::Origin::Create(request_description.requesting_origin);

  uint32_t to_prompt = CEF_PERMISSION_TYPE_NONE;
  std::vector<PermissionStatus> statuses;
  for (const auto& permission : request_description.permissions) {
    statuses.push_back(GetStatus(permission, origin));
    if (statuses.back() == PermissionStatus::ASK) {
      to_prompt |= GetDecision(permission).cef_type;
    }
  }

  CefRefPtr<CefBrowserHostBase> browser =
      render_frame_host
          ? CefBrowserHostBase::GetBrowserForHost(render_frame_host)
          : nullptr;
  CefRefPtr<CefPermissionHandler> handler;
  if (to_prompt != CEF_PERMISSION_TYPE_NONE && browser) {
    if (auto client = browser->GetClient()) {
      handler = client->GetPermissionHandler();
    }
  }
  if (!handler) {
    // As with Alloy-style browsers before: without a handler the prompt is
    // ignored and the page sees "ask" (dismissed).
    std::move(callback).Run(ToResults(statuses));
    return;
  }

  std::vector<blink::mojom::PermissionDescriptorPtr> permissions;
  for (const auto& permission : request_description.permissions) {
    permissions.push_back(permission.Clone());
  }

  const uint64_t prompt_id = ++g_next_prompt_id;
  auto on_result = base::BindOnce(
      [](base::WeakPtr<RovesPermissionManager> self,
         CefRefPtr<CefBrowserHostBase> browser, uint64_t prompt_id,
         url::Origin origin, uint32_t prompted_types,
         std::vector<blink::mojom::PermissionDescriptorPtr> permissions,
         ResultCallback callback, cef_permission_request_result_t result,
         bool notify_client) {
        if (auto client = notify_client ? browser->GetClient() : nullptr) {
          if (auto handler = client->GetPermissionHandler()) {
            handler->OnDismissPermissionPrompt(browser.get(), prompt_id,
                                               result);
          }
        }
        if (self) {
          self->OnPromptResult(std::move(origin), prompted_types,
                               std::move(permissions), std::move(callback),
                               result);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), browser, prompt_id, origin, to_prompt,
      std::move(permissions), std::move(callback));

  CefRefPtr<PromptCallback> prompt_callback =
      new PromptCallback(std::move(on_result));
  const bool handled = handler->OnShowPermissionPrompt(
      browser.get(), prompt_id, request_description.requesting_origin.spec(),
      to_prompt, prompt_callback.get());
  if (handled || prompt_callback->IsDisconnected()) {
    LOG_IF(ERROR, !handled) << "Should return true from OnShowPermissionPrompt "
                               "when executing the callback";
    return;
  }

  // Not handled: same as above, without OnDismissPermissionPrompt (the CEF
  // API does not call it when OnShowPermissionPrompt returns false).
  PromptCallback::Callback unused = prompt_callback->Disconnect();
  std::move(unused).Run(CEF_PERMISSION_RESULT_IGNORE,
                        /*notify_client=*/false);
}

void RovesPermissionManager::OnPromptResult(
    url::Origin origin,
    uint32_t prompted_types,
    std::vector<blink::mojom::PermissionDescriptorPtr> permissions,
    ResultCallback callback,
    cef_permission_request_result_t result) {
  if (result == CEF_PERMISSION_RESULT_ACCEPT) {
    granted_[origin] |= prompted_types;
    denied_[origin] &= ~prompted_types;
  } else if (result == CEF_PERMISSION_RESULT_DENY) {
    denied_[origin] |= prompted_types;
    granted_[origin] &= ~prompted_types;
  }
  std::vector<PermissionStatus> statuses;
  for (const auto& permission : permissions) {
    statuses.push_back(GetStatus(permission, origin));
  }
  std::move(callback).Run(ToResults(statuses));
}

PermissionStatus RovesPermissionManager::GetPermissionStatus(
    const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
    const GURL& requesting_origin,
    const GURL& embedding_origin) {
  return GetStatus(permission_descriptor,
                   url::Origin::Create(requesting_origin));
}

content::PermissionResult
RovesPermissionManager::GetPermissionResultForOriginWithoutContext(
    const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
    const url::Origin& requesting_origin,
    const url::Origin& embedding_origin) {
  return content::PermissionResult(
      GetStatus(permission_descriptor, requesting_origin));
}

content::PermissionResult
RovesPermissionManager::GetPermissionResultForCurrentDocument(
    const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
    content::RenderFrameHost* render_frame_host,
    bool should_include_device_status) {
  return content::PermissionResult(GetStatus(
      permission_descriptor, render_frame_host->GetLastCommittedOrigin()));
}

content::PermissionResult RovesPermissionManager::GetPermissionResultForWorker(
    const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
    content::RenderProcessHost* render_process_host,
    const GURL& worker_origin) {
  return content::PermissionResult(
      GetStatus(permission_descriptor, url::Origin::Create(worker_origin)));
}

content::PermissionResult
RovesPermissionManager::GetPermissionResultForEmbeddedRequester(
    const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
    content::RenderFrameHost* render_frame_host,
    const url::Origin& overridden_origin) {
  return content::PermissionResult(
      GetStatus(permission_descriptor, overridden_origin));
}

void RovesPermissionManager::ResetPermission(blink::PermissionType permission,
                                             const GURL& requesting_origin,
                                             const GURL& embedding_origin) {
  const uint32_t cef_type = GetDecision(permission).cef_type;
  const url::Origin origin = url::Origin::Create(requesting_origin);
  granted_[origin] &= ~cef_type;
  denied_[origin] &= ~cef_type;
}
