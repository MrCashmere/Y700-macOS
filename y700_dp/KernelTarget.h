// SPDX-License-Identifier: BSD-2-Clause-Patent
// XNU mac17j uses the macOS IOKit vtable padding even for the arm64e kernel.
#include <TargetConditionals.h>
#undef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE 0
#undef TARGET_OS_OSX
#define TARGET_OS_OSX 1
