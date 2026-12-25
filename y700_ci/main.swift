// SPDX-License-Identifier: BSD-2-Clause-Patent
// Invoke the shipping OTA parser with public fixtures. No image or volume access.
import Foundation

while let line = readLine() {
    let parts = line.split(separator: "\t", maxSplits: 1, omittingEmptySubsequences: false)
    guard parts.count == 2 && ["base", "ota"].contains(parts[0]) else { exit(2) }
    do {
        try checkArguments(String(parts[1]), ota: parts[0] == "ota")
        print("accept")
    } catch is Refusal {
        print("refuse")
    }
}
