// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_RENDERER_ANTTP_RENDERER_H_
#define COMPONENTS_ANTTP_RENDERER_ANTTP_RENDERER_H_

namespace anttp {

// Tells Blink that anttp:// behaves like http://: it supports fetch(),
// service workers and referrers. Call from
// ContentRendererClient::RenderThreadStarted().
void RegisterRendererSchemes();

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_RENDERER_ANTTP_RENDERER_H_
