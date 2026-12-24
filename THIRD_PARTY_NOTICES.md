# Third-party notices

OMT Audio Bridge is MIT-licensed (see `LICENSE`). It uses the components
below. **Only permissive licenses are allowed in this project (MIT, BSD, ISC,
zlib, Apache-2.0); nothing GPL/AGPL.** Whoever adds a dependency adds it here.

| Component | Version | Where | License | Shipped in binaries |
|---|---|---|---|---|
| libomt (Open Media Transport C API) | release v1.0.0.19 | `third_party/libomt` | MIT | yes (`libomt.dll`) |
| libomtnet (OMT protocol, .NET) | compiled into libomt.dll | — | MIT | yes (inside `libomt.dll`) |
| .NET runtime (Native AOT) | compiled into libomt.dll | — | MIT | yes (inside `libomt.dll`) |
| VST 3 SDK (Steinberg) | v3.8.1_build_84 | `third_party/vst3sdk` (git submodule) | MIT | yes (statically linked) |
| VSTGUI (Steinberg) | bundled with VST 3 SDK 3.8.1 | `third_party/vst3sdk/vstgui4` | BSD-3-Clause | yes (statically linked) |
| OMT logo (StudioCoast Pty Ltd) | `O-Logo-Alpha.png`, 2025 | `plugins/common/resources/omt_logo_*.png` | **OMT Logos license, not MIT** | yes (picture in the plugin window) |

Not used: JUCE (AGPLv3/commercial), libvmx (video only, not needed for audio),
libomtnet.dll as a separate file.

**The OMT logo is not covered by this project's MIT license.** OMT logo ©
StudioCoast Pty Ltd, used under the OMT Logos license (full text below); OMT
Audio Bridge is an independent project, not endorsed by StudioCoast. The logo is
the official file, only resized. It is artwork, not a code dependency. If you
reuse this code in software that does not implement OMT through the official
library, remove the logo.

**Trademark:** VST is a registered trademark of Steinberg Media Technologies
GmbH. This project's product name deliberately avoids "VST"; if the VST logo or
name is used in materials, follow Steinberg's VST usage guidelines.

---

## libomt / libomtnet — MIT

https://github.com/openmediatransport/libomt · https://github.com/openmediatransport/libomtnet

```
MIT License

Copyright (c) 2025 Open Media Transport Contribitors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## .NET runtime (compiled into libomt.dll by Native AOT) — MIT

https://github.com/dotnet/runtime

```
MIT License

Copyright (c) (c) .NET Foundation and Contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

The .NET runtime includes further third-party components under permissive
licenses, listed in https://github.com/dotnet/runtime/blob/main/THIRD-PARTY-NOTICES.TXT

## VST 3 SDK — MIT

https://github.com/steinbergmedia/vst3sdk

```
MIT License

Copyright (c) 2026, Steinberg Media Technologies GmbH

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## VSTGUI — BSD-3-Clause

https://github.com/steinbergmedia/vstgui

```
VSTGUI LICENSE
(c) 2022, Steinberg Media Technologies, All Rights Reserved
Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

  * Redistributions of source code must retain the above copyright notice, 
    this list of conditions and the following disclaimer.
  * Redistributions in binary form must reproduce the above copyright notice,
    this list of conditions and the following disclaimer in the documentation 
    and/or other materials provided with the distribution.
  * Neither the name of the Steinberg Media Technologies nor the names of its
    contributors may be used to endorse or promote products derived from this 
    software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED 
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. 
IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, 
INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, 
BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, 
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF 
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE 
OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE  OF THIS SOFTWARE, EVEN IF ADVISED
OF THE POSSIBILITY OF SUCH DAMAGE.
```

## OMT logo — OMT Logos license (not MIT)

https://github.com/openmediatransport/Logos · applies only to `plugins/common/resources/omt_logo_*.png`

```
Copyright (c) 2025, StudioCoast Pty Ltd
All rights reserved.

The accompanying logos (the “Logos”) are proprietary visual marks of StudioCoast Pty Ltd. 
While the Logos are licensed under the terms below, they may also be protected as trademarks, trade dress, or similar intellectual property in certain jurisdictions.

Redistribution and use of the Logos, with or without modification, are permitted provided that the following conditions are met:

Usage Restriction
The Logos may only be used in connection with software or hardware that implements the Open Media Transport (OMT) protocol via the official library available at https://www.openmediatransport.org
Use of the Logos in any other context, including but not limited to representing unrelated products, services, organizations, or protocols, is expressly prohibited.

Preservation of Integrity
The Logos must not be altered in a way that misrepresents their origin or suggests endorsement by StudioCoast Pty Ltd beyond the scope described in this license.
Acceptable modifications include resizing necessary for display, provided such changes do not distort or dilute the visual identity of the Logos.

No Endorsement Without Permission
Neither the name of StudioCoast Pty Ltd nor the names of its contributors may be used to endorse or promote products or services without prior written permission.

Revocation Clause
Any use of the Logos in violation of this license will result in immediate termination of rights granted herein.

DISCLAIMER
THE LOGOS ARE PROVIDED BY THE COPYRIGHT HOLDER AND CONTRIBUTORS “AS IS” AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE, ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THE LOGOS, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```
