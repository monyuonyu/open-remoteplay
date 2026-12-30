import Foundation
import Security

/// What's needed to connect. It opens the console to anyone, so it's kept in the keychain, on this device only.
struct Saved: Codable {
    var account: Data?
    var name = "", address = "", identifier = "", registKey = "", sessionKey = ""
    var kbps = 15000
    var registered: Bool { !sessionKey.isEmpty }

    private static let query: [CFString: Any] = [
        kSecClass: kSecClassGenericPassword, kSecAttrService: "open-remoteplay", kSecAttrAccount: "console",
    ]

    static func load() -> Saved {
        var found: CFTypeRef?
        guard SecItemCopyMatching(query.merging([kSecReturnData: true]) { $1 } as CFDictionary, &found) == errSecSuccess,
              let data = found as? Data, let saved = try? JSONDecoder().decode(Saved.self, from: data) else { return Saved() }
        return saved
    }

    func store() {
        guard let data = try? JSONEncoder().encode(self) else { return }
        SecItemDelete(Saved.query as CFDictionary)
        SecItemAdd(Saved.query.merging([
            kSecValueData: data, kSecAttrAccessible: kSecAttrAccessibleWhenUnlockedThisDeviceOnly,
        ]) { $1 } as CFDictionary, nil)
    }
}

struct Problem: LocalizedError {
    let errorDescription: String?
    init(_ text: String) { errorDescription = text }
}

/// Finds the number of a PSN account, the way Sony's own client for Windows does.
enum Account {
    private static let client = "ba495a24-818c-472b-b12d-ff231c1b5745", secret = "mvaiZkRsAsI1IBkY"
    private static let redirect = "https://remoteplay.dl.playstation.net/remoteplay/redirect"
    private static let auth = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth"
    private static let safe = CharacterSet.alphanumerics.union(CharacterSet(charactersIn: "-._~"))

    static let signInPage = URL(string: auth + "/authorize?service_entity=urn:service-entity:psn&response_type=code"
        + "&client_id=\(client)&redirect_uri=\(redirect)&scope=psn:clientapp&ui=pr&service_logo=ps"
        + "&layout_type=popup&smcid=remoteplay&prompt=always&PlatformPrivacyWs1=minimal")!

    /// `address` is that of the page after signing in. Nothing but the number is kept.
    static func find(_ address: String) async throws -> Data {
        let text = address.trimmingCharacters(in: .whitespacesAndNewlines)
        guard text.hasPrefix(redirect),
              let code = URLComponents(string: text)?.queryItems?.first(where: { $0.name == "code" })?.value else {
            throw Problem("サインイン後のページの URL ではないようです")
        }
        let form = "grant_type=authorization_code&code=\(escape(code))&redirect_uri=\(escape(redirect))"
        guard let token = try await fetch("/token", form)["access_token"] as? String,
              let user = try await fetch("/token/" + escape(token), nil)["user_id"] as? String,
              let number = UInt64(user) else { throw Problem("ソニーの返事を読めませんでした") }
        return withUnsafeBytes(of: number.littleEndian) { Data($0) }
    }

    private static func escape(_ s: String) -> String { s.addingPercentEncoding(withAllowedCharacters: safe) ?? "" }

    private static func fetch(_ path: String, _ form: String?) async throws -> [String: Any] {
        var request = URLRequest(url: URL(string: auth + path)!, timeoutInterval: 20)
        request.setValue("Basic " + Data("\(client):\(secret)".utf8).base64EncodedString(), forHTTPHeaderField: "Authorization")
        if let form {
            request.httpMethod = "POST"
            request.httpBody = Data(form.utf8)
        }
        let (data, response) = try await URLSession(configuration: .ephemeral).data(for: request)
        guard (response as? HTTPURLResponse)?.statusCode == 200 else {
            throw Problem("ソニー側で断られました。サインインからやり直してください")
        }
        return try JSONSerialization.jsonObject(with: data) as? [String: Any] ?? [:]
    }
}
