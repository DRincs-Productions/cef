// Copyright 2026 The Chromium Embedded Framework Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Roves content-only bootstrap: the Media Router (Cast and DIAL discovery)
// lives in //chrome/browser, which this build does not link. CefMediaRouter
// keeps its ABI and reports that no provider is available: no sinks, no
// routes, and CreateRoute fails with CEF_MRCR_NO_SUPPORTED_PROVIDER.

#include "cef/libcef/browser/roves/roves_media_router.h"

#include "cef/libcef/browser/thread_util.h"

namespace {

class RovesRegistration : public CefRegistration {
 public:
  RovesRegistration() = default;

 private:
  IMPLEMENT_REFCOUNTING(RovesRegistration);
};

class RovesMediaRouter : public CefMediaRouter {
 public:
  RovesMediaRouter() = default;

  RovesMediaRouter(const RovesMediaRouter&) = delete;
  RovesMediaRouter& operator=(const RovesMediaRouter&) = delete;

  CefRefPtr<CefRegistration> AddObserver(
      CefRefPtr<CefMediaObserver> observer) override {
    return new RovesRegistration();
  }
  CefRefPtr<CefMediaSource> GetSource(const CefString& urn) override {
    return nullptr;
  }
  void NotifyCurrentSinks() override {}
  void CreateRoute(CefRefPtr<CefMediaSource> source,
                   CefRefPtr<CefMediaSink> sink,
                   CefRefPtr<CefMediaRouteCreateCallback> callback) override {
    if (callback) {
      callback->OnMediaRouteCreateFinished(
          CEF_MRCR_NO_SUPPORTED_PROVIDER,
          "Media Router is not available in this build", nullptr);
    }
  }
  void NotifyCurrentRoutes() override {}

 private:
  IMPLEMENT_REFCOUNTING(RovesMediaRouter);
};

}  // namespace

CefRefPtr<CefMediaRouter> CreateRovesMediaRouter(
    CefRefPtr<CefCompletionCallback> callback) {
  if (callback) {
    CEF_POST_TASK(CEF_UIT, base::BindOnce(&CefCompletionCallback::OnComplete,
                                          callback));
  }
  return new RovesMediaRouter();
}

// static
CefRefPtr<CefMediaRouter> CefMediaRouter::GetGlobalMediaRouter(
    CefRefPtr<CefCompletionCallback> callback) {
  return CreateRovesMediaRouter(callback);
}
