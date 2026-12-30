import Foundation
import Security

/// Sony's server for notices leaves out the certificate between its own and the root. It's brought along; the check up to the root stays.
enum Trust {
    static var between: SecCertificate? = Bundle.main.url(forResource: "comodo-rsa-dv", withExtension: "pem").flatMap(certificate)

    static func certificate(_ file: URL) -> SecCertificate? {
        guard let text = try? String(contentsOf: file, encoding: .utf8) else { return nil }
        let lines = text.split(whereSeparator: \.isNewline).filter { !$0.hasPrefix("-----") }
        return Data(base64Encoded: lines.joined()).flatMap { SecCertificateCreateWithData(nil, $0 as CFData) }
    }

    static func answer(_ challenge: URLAuthenticationChallenge,
                       _ done: (URLSession.AuthChallengeDisposition, URLCredential?) -> Void) {
        let space = challenge.protectionSpace
        guard space.authenticationMethod == NSURLAuthenticationMethodServerTrust, let sent = space.serverTrust, let between,
              !SecTrustEvaluateWithError(sent, nil), let chain = SecTrustCopyCertificateChain(sent) as? [SecCertificate] else {
            return done(.performDefaultHandling, nil)
        }
        var whole: SecTrust?
        SecTrustCreateWithCertificates(chain + [between] as CFArray, SecPolicyCreateSSL(true, space.host as CFString), &whole)
        guard let whole, SecTrustEvaluateWithError(whole, nil) else { return done(.performDefaultHandling, nil) }
        done(.useCredential, URLCredential(trust: whole))
    }
}
