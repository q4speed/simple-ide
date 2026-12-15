// SPDX-License-Identifier: GPL-3.0-only
import AppKit

let keepNewest = CommandLine.arguments.contains("--keep-newest")
let applications = NSWorkspace.shared.runningApplications
    .filter { $0.bundleIdentifier == "org.simpleide.desktop" }
    .sorted { ($0.launchDate ?? .distantPast) > ($1.launchDate ?? .distantPast) }
let closing = keepNewest ? Array(applications.dropFirst()) : applications
for application in closing {
    // Request normal quit so the application can ask to save modified documents.
    application.terminate()
}
let deadline = Date().addingTimeInterval(15)
while closing.contains(where: { !$0.isTerminated }) && Date() < deadline {
    RunLoop.current.run(until: Date().addingTimeInterval(0.1))
}
if closing.contains(where: { !$0.isTerminated }) {
    fputs("旧窗口仍在运行，请完成保存提示或关闭窗口后重试。\n", stderr)
    exit(1)
}
print("已关闭 \(closing.count) 个旧实例；保留 \(keepNewest ? min(applications.count, 1) : 0) 个实例")
