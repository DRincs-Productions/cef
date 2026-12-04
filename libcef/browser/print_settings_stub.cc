// Copyright 2026 The Roves Authors. Portions copyright the Chromium Embedded
// Framework Authors. Use of this source code is governed by a BSD-style
// license that can be found in the LICENSE file.

// Roves: CefPrintSettings when printing is not built (enable_printing=false).
// The C API stays the same; there is nothing to configure, so Create() returns
// no object (the only user, CefPrintHandler on Linux, is not called either).

#include "cef/include/cef_print_settings.h"

// static
CefRefPtr<CefPrintSettings> CefPrintSettings::Create() {
  return nullptr;
}
