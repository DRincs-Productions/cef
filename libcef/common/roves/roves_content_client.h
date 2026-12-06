// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_COMMON_ROVES_ROVES_CONTENT_CLIENT_H_
#define CEF_LIBCEF_COMMON_ROVES_ROVES_CONTENT_CLIENT_H_

#include <memory>

#include "base/synchronization/lock.h"
#include "content/public/common/content_client.h"

namespace embedder_support {
class OriginTrialPolicyImpl;
}

// content::ContentClient of the Roves content-layer bootstrap. Resources come
// from the shared ui::ResourceBundle, as in Chromium's HeadlessContentClient
// (headless/lib/headless_content_client.cc), plus CEF's custom schemes.
class RovesContentClient : public content::ContentClient {
 public:
  RovesContentClient();
  RovesContentClient(const RovesContentClient&) = delete;
  RovesContentClient& operator=(const RovesContentClient&) = delete;
  ~RovesContentClient() override;

  // content::ContentClient overrides.
  void AddAdditionalSchemes(Schemes* schemes) override;
  std::u16string GetLocalizedString(int message_id) override;
  std::u16string GetLocalizedString(int message_id,
                                    const std::u16string& replacement) override;
  std::string_view GetDataResource(
      int resource_id,
      ui::ResourceScaleFactor scale_factor) override;
  scoped_refptr<base::RefCountedMemory> GetDataResourceBytes(
      int resource_id) override;
  std::string GetDataResourceString(int resource_id) override;
  gfx::Image& GetNativeImageNamed(int resource_id) override;
  blink::OriginTrialPolicy* GetOriginTrialPolicy() override;

 private:
  base::Lock origin_trial_policy_lock_;
  std::unique_ptr<embedder_support::OriginTrialPolicyImpl> origin_trial_policy_;
};

#endif  // CEF_LIBCEF_COMMON_ROVES_ROVES_CONTENT_CLIENT_H_
