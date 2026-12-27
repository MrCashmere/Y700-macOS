<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# Y700 source attribution

These records describe source provenance only. The existing build locks and the TM03 upstream revision are unchanged.

## RPMh command declaration

Origin: [yzddmr6/onepluspad-2pro-macos, 3f00ed5f62d8b6eec98f1c7ca7974f389bcbe0ec](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/3f00ed5f62d8b6eec98f1c7ca7974f389bcbe0ec).

- The original commit by yzddmr6 is dated 2026-12-24 02:24:24 +0800. Its subject is `rpmh: declare the kernel's vote call in one header`. The original commit also credits Claude Opus 5.6.
- The BSD-2-Clause-Patent source at `drivers/common/rpmh/Sm8750RpmhVote.h` has SHA-256 `dc92a37ebd9b6039e92ff496b17e51eadc74a88bf99122d7d9dff471c5ff36e7`. The FC tree uses `drivers/common/include/Sm8750RpmhVote.h` with added provenance comments.
- Camera and video share this declaration. The other six private driver declarations, kernel transport, command addresses, active and sleep semantics are unchanged. See the [project notice](../../NOTICE).
