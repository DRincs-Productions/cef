// Copyright 2026 The Chromium Embedded Framework Authors.
// Portions copyright 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cef/libcef/renderer/roves/roves_content_renderer_client.h"

#include "cef/libcef/renderer/blink_glue.h"
#include "cef/libcef/renderer/render_frame_observer.h"
#include "cef/libcef/renderer/render_manager.h"
#include "cef/libcef/renderer/thread_util.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_thread.h"
#include "third_party/blink/public/web/web_view.h"


RovesContentRendererClient::RovesContentRendererClient()
    : render_manager_(new CefRenderManager) {}

RovesContentRendererClient::~RovesContentRendererClient() = default;

scoped_refptr<base::SingleThreadTaskRunner>
RovesContentRendererClient::GetCurrentTaskRunner() {
  // Check if currently on the render thread.
  if (CEF_CURRENTLY_ON_RT()) {
    return render_task_runner_;
  }
  return nullptr;
}

void RovesContentRendererClient::RenderThreadStarted() {
  render_task_runner_ = base::SingleThreadTaskRunner::GetCurrentDefault();
}

void RovesContentRendererClient::RenderThreadConnected() {
  render_manager_->RenderThreadConnected();
}

void RovesContentRendererClient::RenderFrameCreated(
    content::RenderFrame* render_frame) {
  // Will delete itself when no longer needed.
  CefRenderFrameObserver* render_frame_observer =
      new CefRenderFrameObserver(render_frame);

  bool browser_created;
  std::optional<cef::BrowserConfig> config;
  render_manager_->RenderFrameCreated(render_frame, render_frame_observer,
                                      browser_created, config);
  if (browser_created) {
    CHECK(config.has_value());
    OnBrowserCreated(render_frame->GetWebView(), *config);
  }


}

void RovesContentRendererClient::WebViewCreated(
    blink::WebView* web_view,
    bool was_created_by_renderer,
    const url::Origin* outermost_origin) {
  bool browser_created;
  std::optional<cef::BrowserConfig> config;
  render_manager_->WebViewCreated(web_view, browser_created, config);
  if (browser_created) {
    CHECK(config.has_value());
    OnBrowserCreated(web_view, *config);
  }
}

void RovesContentRendererClient::DevToolsAgentAttached() {
  // WebWorkers may be creating agents on a different thread.
  if (!render_task_runner_->BelongsToCurrentThread()) {
    render_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&RovesContentRendererClient::DevToolsAgentAttached,
                       base::Unretained(this)));
    return;
  }

  render_manager_->DevToolsAgentAttached();
}

void RovesContentRendererClient::DevToolsAgentDetached() {
  // WebWorkers may be creating agents on a different thread.
  if (!render_task_runner_->BelongsToCurrentThread()) {
    render_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&RovesContentRendererClient::DevToolsAgentDetached,
                       base::Unretained(this)));
    return;
  }

  render_manager_->DevToolsAgentDetached();
}

void RovesContentRendererClient::ExposeInterfacesToBrowser(
    mojo::BinderMap* binders) {
  render_manager_->ExposeInterfacesToBrowser(binders);
}

void RovesContentRendererClient::OnBrowserCreated(
    blink::WebView* web_view,
    const cef::BrowserConfig& config) {
#if BUILDFLAG(IS_MAC)
  blink_glue::SetUseExternalPopupMenus(web_view, !config.is_windowless);
#endif
  web_view->SetMovePictureInPictureEnabled(config.move_pip_enabled);
  web_view->SetAllowPictureInPictureWithoutUserActivation(
      config.allow_pip_without_user_activation);
}
