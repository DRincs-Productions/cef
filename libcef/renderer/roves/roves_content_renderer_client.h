// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_RENDERER_ROVES_ROVES_CONTENT_RENDERER_CLIENT_H_
#define CEF_LIBCEF_RENDERER_ROVES_ROVES_CONTENT_RENDERER_CLIENT_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "content/public/renderer/content_renderer_client.h"

namespace cef {
struct BrowserConfig;
}

class CefRenderManager;

// content::ContentRendererClient of the Roves content-layer bootstrap: the
// CEF parts of ChromeContentRendererClientCef without Chrome's renderer.
class RovesContentRendererClient : public content::ContentRendererClient {
 public:
  RovesContentRendererClient();

  RovesContentRendererClient(const RovesContentRendererClient&) =
      delete;
  RovesContentRendererClient& operator=(
      const RovesContentRendererClient&) = delete;

  ~RovesContentRendererClient() override;

  // Render thread task runner.
  base::SingleThreadTaskRunner* render_task_runner() const {
    return render_task_runner_.get();
  }

  // Returns the task runner for the current thread. Returns NULL if the current
  // thread is not the main render process thread.
  scoped_refptr<base::SingleThreadTaskRunner> GetCurrentTaskRunner();

  // content::ContentRendererClient overrides.
  void RenderThreadStarted() override;
  void RenderThreadConnected() override;
  void RenderFrameCreated(content::RenderFrame* render_frame) override;
  void WebViewCreated(blink::WebView* web_view,
                      bool was_created_by_renderer,
                      const url::Origin* outermost_origin) override;
  void DevToolsAgentAttached() override;
  void DevToolsAgentDetached() override;
  void ExposeInterfacesToBrowser(mojo::BinderMap* binders) override;

 private:
  void OnBrowserCreated(blink::WebView* web_view,
                        const cef::BrowserConfig& config);

  std::unique_ptr<CefRenderManager> render_manager_;

  scoped_refptr<base::SingleThreadTaskRunner> render_task_runner_;
};

#endif  // CEF_LIBCEF_RENDERER_ROVES_ROVES_CONTENT_RENDERER_CLIENT_H_
