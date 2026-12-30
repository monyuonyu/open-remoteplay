// Calls a console the way the app does, through the PSN of tests/fake_psn.py:
// psn_test <port for http> <port for notices> <intermediate.pem> <comodo-rsa-dv.pem>
import Foundation
import Security

func check(_ good: Bool, _ what: String) {
    print(good ? "ok  " : "FAIL", what)
    if !good { exit(1) }
}

let given = CommandLine.arguments
let base = "http://127.0.0.1:\(given[1])"
Account.auth = base + "/oauth"
Psn.web = base + "/api"
Psn.push = base + "/push?port=\(given[2])"

// The brought certificate leads to a root that this system trusts, without asking the network.
var trust: SecTrust?
let sony = Trust.certificate(URL(fileURLWithPath: given[4]))
check(sony != nil, "Sony's intermediate certificate can be read")
SecTrustCreateWithCertificates([sony!] as CFArray, SecPolicyCreateBasicX509(), &trust)
SecTrustSetNetworkFetchAllowed(trust!, false)
check(SecTrustEvaluateWithError(trust!, nil), "and its root is trusted here")

let page = Account.signInPage(Account.newDevice()).absoluteString
check(page.contains("duid=0000000700410080") && page.contains("scope=psn%3Aclientapp%20referenceDataService"), "the sign-in page")
let who = try Account.find(" https://remoteplay.dl.playstation.net/remoteplay/redirect?code=c0de&cid=x\n")
check(who.id == Data([1, 2, 3, 4, 5, 6, 7, 0xf8]) && who.refresh == "refresh-1", "signing in, with an account above 2^63")
do {
    _ = try Account.find("https://example.com/?code=c0de")
    check(false, "another address is turned away")
} catch { check(true, "another address is turned away") }
let (token, refresh) = try Account.renew(who.refresh)
check(token == "token-2" && refresh == "refresh-2", "renewing the key")
do {
    _ = try Account.renew("old")
    check(false, "an old key is refused")
} catch { check((error as? Problem)?.refused == true, "an old key is refused") }

let consoles = try Psn.consoles(token)
check(consoles.count == 1 && consoles[0].name == "PS5-Test", "only consoles that may be played from away")

Trust.between = nil
do {
    _ = try Psn.Notices(token)
    check(false, "a server without its intermediate certificate is refused")
} catch { check(true, "a server without its intermediate certificate is refused") }
Trust.between = Trust.certificate(URL(fileURLWithPath: given[3]))

var steps: [Int] = []
let call = try Psn.Call(token, consoles[0].number) { steps.append($0.rawValue) }
check(true, "with it, the line for notices opens")
let control = call.control()
check(control != nil, "a path for the controls \(call.trouble ?? "")")
let secrets = call.secrets()
check(secrets?.count == 56 && secrets?.prefix(8) == who.id && secrets?.suffix(16) == Data("console's secret".utf8), "the secrets")
let stream = call.stream()
check(stream != nil, "a path for the picture \(call.trouble ?? "")")
check(steps == [1, 2, 3], "the steps in between")
call.close()

let lost = try Psn.Call(token, "nobody") { _ in }
DispatchQueue.global().asyncAfter(deadline: .now() + 1) { lost.stop() }
let began = Date()
check(lost.control() == nil && Date().timeIntervalSince(began) < 5, "giving up when told to")
lost.close()
print("all good")
