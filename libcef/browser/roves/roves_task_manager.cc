// Copyright 2026 The Chromium Embedded Framework Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Roves content-only bootstrap: Chrome's task manager lives in
// //chrome/browser/task_manager, which this build does not link.
// CefTaskManager::GetTaskManager() keeps its ABI and returns nullptr, as the
// API documents for a call that cannot be served. A content-level task list
// (RenderProcessHost/ChildProcessData) is tracked in TODO.md.

#include "cef/include/cef_task_manager.h"
#include "cef/libcef/browser/context.h"
#include "cef/libcef/browser/thread_util.h"

// static
CefRefPtr<CefTaskManager> CefTaskManager::GetTaskManager() {
  // Verify that the context is in a valid state.
  if (!CONTEXT_STATE_VALID()) {
    DCHECK(false) << "context not valid";
    return nullptr;
  }

  CEF_REQUIRE_UIT_RETURN(nullptr);
  return nullptr;
}
