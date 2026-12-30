import Foundation
import Security

/// What's needed to connect. It opens the console to anyone, so it's kept in the keychain, on this device only.
struct Saved: Codable {
    var account: Data?
    var name = "", address = "", identifier = "", registKey = "", sessionKey = ""
    var kbps = 15000
    // These came later, and may be missing from what was kept before.
    var device: String?  // this device's number at PSN
    var refresh: String?  // the key to call the console from afar
    var consoles: [Far]?  // those of the account
    var enough: Int?  // the least data that did, in kbit/s
    var reach: Int?  // what the best quality begins with on this line, in kbit/s
    var meter: Bool?

    struct Far: Codable {
        let name: String, number: String
    }

    var registered: Bool { !sessionKey.isEmpty }
    var title: String { name.isEmpty ? "PS5" : name }

    private static let query: [CFString: Any] = [
        kSecClass: kSecClassGenericPassword, kSecAttrService: "open-remoteplay", kSecAttrAccount: "console",
    ]

    static func load() -> Saved {
        if let pretended = Trial.saved { return pretended }
        var found: CFTypeRef?
        guard SecItemCopyMatching(query.merging([kSecReturnData: true]) { $1 } as CFDictionary, &found) == errSecSuccess,
              let data = found as? Data, var saved = try? JSONDecoder().decode(Saved.self, from: data) else { return Saved() }
        if saved.kbps == 30000 { saved.kbps = 240000 }  // what "High" used to be
        return saved
    }

    @discardableResult
    func store() -> Bool {
        if Trial.saved != nil { return true }
        guard let data = try? JSONEncoder().encode(self) else { return false }
        let new: [CFString: Any] = [kSecValueData: data, kSecAttrAccessible: kSecAttrAccessibleWhenUnlockedThisDeviceOnly]
        var status = SecItemUpdate(Saved.query as CFDictionary, new as CFDictionary)
        if status == errSecItemNotFound { status = SecItemAdd(Saved.query.merging(new) { $1 } as CFDictionary, nil) }
        if status != errSecSuccess { NSLog("keychain: %d", Int(status)) }
        return status == errSecSuccess
    }
}
