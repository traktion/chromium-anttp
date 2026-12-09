// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ANTTP_COMMON_ANTTP_SWITCHES_H_
#define COMPONENTS_ANTTP_COMMON_ANTTP_SWITCHES_H_

namespace base {
class CommandLine;
}  // namespace base

namespace anttp {

// Adds the anttp defaults to the browser process command line, so a browser
// started without flags sends everything through AntTP. Anything already on
// the command line wins:
//  - --proxy-server=localhost:18888, unless any proxy switch is present.
//    With it come --proxy-bypass-list=<-loopback> and --host-resolver-rules
//    that make any local DNS lookup fail (proxied requests need none).
//  - QUIC, background networking and non-proxied WebRTC UDP are turned off.
//  - The RejectNonCompliantHttpHosts and HttpsUpgrades features are disabled,
//    merged into any --disable-features list, unless --enable-features names
//    them.
// Does nothing in child processes or when --disable-anttp-defaults is given.
void ApplyDefaultSwitches(base::CommandLine* command_line);

}  // namespace anttp

#endif  // COMPONENTS_ANTTP_COMMON_ANTTP_SWITCHES_H_
