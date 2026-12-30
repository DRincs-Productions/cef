// Copyright 2026 The Chromium Embedded Framework Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Roves content-only bootstrap: Chrome's task manager lives in
// //chrome/browser/task_manager, which this build does not link. This one lists
// the processes themselves (browser, GPU, utilities, renderers), one task each,
// with the CPU, memory and GPU memory that //content and //base report.
//
// Differences from the Chrome one: the task ID is the operating system's
// process ID, the list is the one of the GetTaskManager() call, workers are not
// separate tasks, and tasks cannot be killed.

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/process/process.h"
#include "base/process/process_metrics.h"
#include "base/system/sys_info.h"
#include "build/build_config.h"
#include "cef/include/cef_task_manager.h"
#include "cef/libcef/browser/browser_host_base.h"
#include "cef/libcef/browser/context.h"
#include "cef/libcef/browser/thread_util.h"
#include "content/public/browser/browser_child_process_host.h"
#include "content/public/browser/browser_child_process_host_iterator.h"
#include "content/public/browser/child_process_data.h"
#include "content/public/browser/gpu_data_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/process_type.h"
#include "gpu/ipc/common/memory_stats.h"

namespace {

// What must outlive one GetTaskManager() call: CPU usage is the difference
// between two readings, and the GPU process answers asynchronously. UI thread.
struct Readings {
  std::map<base::ProcessId, std::unique_ptr<base::ProcessMetrics>> metrics;
  bool has_gpu_memory = false;
  gpu::VideoMemoryUsageStats gpu_memory;
};

Readings& GetReadings() {
  static base::NoDestructor<Readings> readings;
  return *readings;
}

void OnGpuMemory(const gpu::VideoMemoryUsageStats& stats) {
  GetReadings().gpu_memory = stats;
  GetReadings().has_gpu_memory = true;
}

struct TaskEntry {
  base::ProcessId pid;
  cef_task_type_t type;
  std::u16string title;
  double cpu_usage = -1;
  int64_t memory = -1;
};

std::unique_ptr<base::ProcessMetrics> CreateMetrics(
    const base::Process& process) {
#if BUILDFLAG(IS_MAC)
  return base::ProcessMetrics::CreateProcessMetrics(
      process.Handle(), content::BrowserChildProcessHost::GetPortProvider());
#else
  return base::ProcessMetrics::CreateProcessMetrics(process.Handle());
#endif
}

// The private memory of a process, the same quantities as Chrome's private
// memory footprint.
int64_t PrivateBytes(const base::ProcessMetrics& metrics) {
  const auto info = metrics.GetMemoryInfo();
  if (!info.has_value()) {
    return -1;
  }
#if BUILDFLAG(IS_WIN)
  return static_cast<int64_t>(info->private_bytes);
#elif BUILDFLAG(IS_APPLE)
  return static_cast<int64_t>(info->physical_footprint_bytes);
#else
  return static_cast<int64_t>(info->rss_anon_bytes + info->vm_swap_bytes);
#endif
}

cef_task_type_t ToCefTaskType(int process_type) {
  switch (process_type) {
    case content::PROCESS_TYPE_GPU:
      return CEF_TASK_TYPE_GPU;
    case content::PROCESS_TYPE_UTILITY:
      return CEF_TASK_TYPE_UTILITY;
    case content::PROCESS_TYPE_ZYGOTE:
      return CEF_TASK_TYPE_ZYGOTE;
    case content::PROCESS_TYPE_SANDBOX_HELPER:
      return CEF_TASK_TYPE_SANDBOX_HELPER;
    default:
      return CEF_TASK_TYPE_UNKNOWN;
  }
}

class RovesTaskManager : public CefTaskManager {
 public:
  RovesTaskManager() {
    // Readings of processes that are gone are dropped with the old map.
    auto previous = std::exchange(GetReadings().metrics, {});

    Add(base::Process::Current(), CEF_TASK_TYPE_BROWSER, u"Browser", previous);
    for (content::BrowserChildProcessHostIterator it; !it.Done(); ++it) {
      const content::ChildProcessData& data = it.GetData();
      Add(data.GetProcess(), ToCefTaskType(data.process_type),
          data.process_type == content::PROCESS_TYPE_GPU ? u"GPU Process"
                                                         : data.name,
          previous);
    }
    for (auto it = content::RenderProcessHost::AllHostsIterator();
         !it.IsAtEnd(); it.Advance()) {
      Add(it.GetCurrentValue()->GetProcess(), CEF_TASK_TYPE_RENDERER,
          u"Renderer", previous);
    }

    // For the next call.
    content::GpuDataManager::GetInstance()->RequestVideoMemoryUsageStatsUpdate(
        base::BindOnce(&OnGpuMemory));
  }

  RovesTaskManager(const RovesTaskManager&) = delete;
  RovesTaskManager& operator=(const RovesTaskManager&) = delete;

  // CefTaskManager methods:
  size_t GetTasksCount() override {
    CEF_REQUIRE_UIT_RETURN(0U);
    return tasks_.size();
  }

  bool GetTaskIdsList(TaskIdList& task_ids) override {
    CEF_REQUIRE_UIT_RETURN(false);
    task_ids.clear();
    for (const TaskEntry& task : tasks_) {
      task_ids.push_back(static_cast<int64_t>(task.pid));
    }
    return true;
  }

  bool GetTaskInfo(int64_t task_id, CefTaskInfo& info) override {
    CEF_REQUIRE_UIT_RETURN(false);
    for (const TaskEntry& task : tasks_) {
      if (static_cast<int64_t>(task.pid) != task_id) {
        continue;
      }
      info.id = task_id;
      info.type = task.type;
      info.is_killable = false;
      CefString(&info.title) = task.title;
      info.cpu_usage = task.cpu_usage;
      info.number_of_processors = base::SysInfo::NumberOfProcessors();
      info.memory = task.memory;
      info.gpu_memory = -1;
      info.is_gpu_memory_inflated = false;
      const Readings& readings = GetReadings();
      if (readings.has_gpu_memory) {
        const auto it = readings.gpu_memory.process_map.find(task.pid);
        const bool found = it != readings.gpu_memory.process_map.end();
        info.gpu_memory =
            found ? static_cast<int64_t>(it->second.video_memory) : 0;
        info.is_gpu_memory_inflated = found && it->second.has_duplicates;
      }
      return true;
    }
    return false;
  }

  bool KillTask(int64_t task_id) override { return false; }

  int64_t GetTaskIdForBrowserId(int browser_id) override {
    CEF_REQUIRE_UIT_RETURN(-1);
    auto browser = CefBrowserHostBase::GetBrowserForBrowserId(browser_id);
    auto* web_contents = browser ? browser->GetWebContents() : nullptr;
    if (!web_contents) {
      return -1;
    }
    const base::Process& process =
        web_contents->GetPrimaryMainFrame()->GetProcess()->GetProcess();
    return process.IsValid() ? static_cast<int64_t>(process.Pid()) : -1;
  }

 private:
  using MetricsMap =
      std::map<base::ProcessId, std::unique_ptr<base::ProcessMetrics>>;

  void Add(const base::Process& process,
           cef_task_type_t type,
           std::u16string title,
           MetricsMap& previous) {
    // Not launched yet, or gone.
    if (!process.IsValid()) {
      return;
    }
    TaskEntry task{process.Pid(), type, std::move(title)};
    auto known = previous.find(task.pid);
    const bool first = known == previous.end();
    auto metrics = first ? CreateMetrics(process) : std::move(known->second);
    // The first reading only starts the interval: no usage to report yet.
    const auto cpu_usage = metrics->GetPlatformIndependentCPUUsage();
    if (!first && cpu_usage.has_value()) {
      task.cpu_usage = *cpu_usage;
    }
    task.memory = PrivateBytes(*metrics);
    GetReadings().metrics[task.pid] = std::move(metrics);
    tasks_.push_back(std::move(task));
  }

  std::vector<TaskEntry> tasks_;

  IMPLEMENT_REFCOUNTING_DELETE_ON_UIT(RovesTaskManager);
};

}  // namespace

// static
CefRefPtr<CefTaskManager> CefTaskManager::GetTaskManager() {
  // Verify that the context is in a valid state.
  if (!CONTEXT_STATE_VALID()) {
    DCHECK(false) << "context not valid";
    return nullptr;
  }

  CEF_REQUIRE_UIT_RETURN(nullptr);
  return new RovesTaskManager();
}
