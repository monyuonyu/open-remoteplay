import Foundation

/// Asks a server and waits for the answer: call it off the main thread.
enum Web {
    private static let session: URLSession = {
        let c = URLSessionConfiguration.ephemeral
        c.httpCookieStorage = nil
        return URLSession(configuration: c)
    }()

    static func send(_ request: URLRequest) throws -> (status: Int, body: Data) {
        let done = DispatchSemaphore(value: 0)
        var result: Result<(Int, Data), Error> = .failure(Problem(say("Can't reach PSN")))
        session.dataTask(with: request) { data, response, error in
            if let response = response as? HTTPURLResponse { result = .success((response.statusCode, data ?? Data())) }
            else if let error { result = .failure(error) }
            done.signal()
        }.resume()
        done.wait()
        return try result.get()
    }

    static func object(_ data: Data) throws -> [String: Any] {
        if data.isEmpty { return [:] }
        guard let object = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else {
            throw Problem(say("Sony's answer couldn't be read"))
        }
        return object
    }

    private static let safe = CharacterSet(charactersIn: "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~")
    static func form(_ fields: KeyValuePairs<String, String>) -> String {
        fields.map { "\($0)=\(escape($1))" }.joined(separator: "&")
    }
    static func escape(_ s: String) -> String { s.addingPercentEncoding(withAllowedCharacters: safe) ?? "" }
}

/// Finds the number of a PSN account, the way Sony's own client for Windows does.
enum Account {
    private static let client = "ba495a24-818c-472b-b12d-ff231c1b5745", secret = "mvaiZkRsAsI1IBkY"
    private static let redirect = "https://remoteplay.dl.playstation.net/remoteplay/redirect"
    static var auth = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth"  // the tests have their own
    private static let scope = "psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect"
        + " sessionManager:remotePlaySession.system.update"

    /// Who signed in, and the key to act for them again later.
    struct Signed {
        let id: Data, refresh: String, token: String
    }

    /// A number for this device, to be made once and kept.
    static func newDevice() -> String {
        "0000000700410080" + (0..<16).map { _ in String(format: "%02x", UInt8.random(in: 0...255)) }.joined()
    }

    /// `device` is this device's own number. Without it, PSN later refuses to help with playing from afar.
    static func signInPage(_ device: String) -> URL {
        URL(string: auth + "/authorize?" + Web.form([
            "service_entity": "urn:service-entity:psn", "response_type": "code", "client_id": client,
            "redirect_uri": redirect, "scope": scope, "ui": "pr", "service_logo": "ps", "layout_type": "popup",
            "smcid": "remoteplay", "prompt": "always", "PlatformPrivacyWs1": "minimal", "duid": device,
        ]))!
    }

    /// `address` is that of the page after signing in.
    static func find(_ address: String) throws -> Signed {
        let text = address.trimmingCharacters(in: .whitespacesAndNewlines)
        guard text.hasPrefix(redirect),
              let code = URLComponents(string: text)?.queryItems?.first(where: { $0.name == "code" })?.value else {
            throw Problem(say("That doesn't look like the address of the page after signing in"))
        }
        let given = try fetch("/token", ["grant_type": "authorization_code", "code": code, "redirect_uri": redirect, "scope": scope])
        guard let token = given["access_token"] as? String, let refresh = given["refresh_token"] as? String,
              let user = try fetch("/token/" + Web.escape(token), nil)["user_id"] as? String,
              let number = UInt64(user) else { throw Problem(say("Sony's answer couldn't be read")) }
        return Signed(id: withUnsafeBytes(of: number.littleEndian) { Data($0) }, refresh: refresh, token: token)
    }

    /// A key for the next hour, and the one to get another with after that.
    static func renew(_ refresh: String) throws -> (token: String, refresh: String) {
        let given = try fetch("/token", ["grant_type": "refresh_token", "refresh_token": refresh, "scope": scope, "redirect_uri": redirect])
        guard let token = given["access_token"] as? String else { throw Problem(say("Sony's answer couldn't be read")) }
        return (token, given["refresh_token"] as? String ?? refresh)
    }

    private static func fetch(_ path: String, _ form: KeyValuePairs<String, String>?) throws -> [String: Any] {
        var request = URLRequest(url: URL(string: auth + path)!, timeoutInterval: 15)
        request.setValue("Basic " + Data("\(client):\(secret)".utf8).base64EncodedString(), forHTTPHeaderField: "Authorization")
        if let form {
            request.httpMethod = "POST"
            request.httpBody = Data(Web.form(form).utf8)
        }
        let (status, body) = try Web.send(request)
        guard status == 200 else {
            throw status < 500 ? Problem(say("Sony refused (%d). Sign in again", status), refused: true)
                : Problem(say("Sony's servers have a problem (%d). Try again later", status))
        }
        return try Web.object(body)
    }
}
