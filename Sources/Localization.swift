import Foundation

// English is the development language. Use the same lookup for AppKit,
// SwiftUI and messages received from the C++ capture and transport layers.
func L(_ english: String) -> String {
    guard !english.isEmpty else { return "" }
    return Bundle.main.localizedString(forKey: english, value: english, table: nil)
}

func LF(_ format: String, _ arguments: CVarArg...) -> String {
    String(format: L(format), arguments: arguments)
}

// Keep routing and status checks independent of translated display strings.
enum SessionStatus: String {
    case standby = "Standby"
    case checkInput = "Check input"
    case preparing = "Preparing"
    case connecting = "Connecting"
    case waitingForFormat = "Format mismatch"
    case waitingForInput = "Waiting for input"
    case previewing = "Previewing"
    case monitoring = "Monitoring"
    case testing = "Testing"
    case streaming = "Streaming"
    case error = "Error"
    case testComplete = "Test complete"
    case stopped = "Stopped"
    case stopping = "Stopping"
    var title: String { L(rawValue) }
}
