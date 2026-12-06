// Copyright 2026 The Chromium Embedded Framework Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_BROWSER_ROVES_ROVES_MEDIA_ROUTER_H_
#define CEF_LIBCEF_BROWSER_ROVES_ROVES_MEDIA_ROUTER_H_
#pragma once

#include "cef/include/cef_media_router.h"

// Returns a CefMediaRouter without providers (see roves_media_router.cc).
// |callback|, if any, runs on the UI thread.
CefRefPtr<CefMediaRouter> CreateRovesMediaRouter(
    CefRefPtr<CefCompletionCallback> callback);

#endif  // CEF_LIBCEF_BROWSER_ROVES_ROVES_MEDIA_ROUTER_H_
