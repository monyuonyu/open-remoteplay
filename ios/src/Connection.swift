import Network

/// How this device is connected, and when that changes.
final class Connection: ObservableObject {
    static let shared = Connection()
    @Published private(set) var changes = 0
    private let monitor = NWPathMonitor()
    private var path: NWPath?

    private init() {
        monitor.pathUpdateHandler = { [weak self] new in
            guard let self, new != self.path else { return }
            self.path = new
            self.changes += 1
        }
        monitor.start(queue: .main)
    }

    private func has(_ types: NWInterface.InterfaceType...) -> Bool {
        path?.availableInterfaces.contains { types.contains($0.type) } ?? false
    }

    /// On a mobile network alone there's no use in looking around at home. A VPN may lead there.
    var canBeAtHome: Bool { !has(.cellular) || has(.wifi, .wiredEthernet, .other) }
    /// An ad blocker is a VPN as well, so that alone says nothing.
    var isLocal: Bool { path == nil || has(.wifi, .wiredEthernet) }
    var isMetered: Bool { path?.isExpensive ?? false }
}

/// Where it was the last time, else anywhere at home.
func lookFor(_ saved: Saved) async -> RPConsole? {
    try? await apart {
        RPRemote.search(at: saved.address, seconds: 0.7).first { $0.identifier == saved.identifier }
            ?? RPRemote.search(at: "", seconds: 2).first { $0.identifier == saved.identifier }
    }
}
