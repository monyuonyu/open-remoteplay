import Foundation

/// Lets .github/workflows/ios.yml photograph every screen without a console, or anybody's keys.
/// Only on the simulator, and chosen by what it's launched with:
///   -pretend         as if a console had been set up; it's at an address nobody has
///   -away            and it may be played from away
///   -power on|resting
///   -wide            the first screen on its side
///   -setup           the page for setting up
///   -play            goes on to play
///   -scene steps|afar|failed|panel|meter|change   how that looks, without connecting
///   -keep            stores the pretended console, to be found the next time
enum Trial {
    #if targetEnvironment(simulator)
    private static let words = CommandLine.arguments
    private static func value(_ name: String) -> String? {
        words.firstIndex(of: name).flatMap { words.indices.contains($0 + 1) ? words[$0 + 1] : nil }
    }
    private static let pretended: Saved = {
        var s = Saved()
        s.account = Data(count: 8)
        (s.name, s.address, s.identifier) = ("PS5-123", "192.0.2.1", "000000000000")
        (s.registKey, s.sessionKey) = ("00000000", String(repeating: "0", count: 32))
        if words.contains("-away") { s.refresh = "none" }
        if value("-scene") == "meter" { s.meter = true }
        return s
    }()
    static let saved = words.contains("-pretend") ? pretended : nil
    static let power = value("-power").map { $0 == "on" }
    static let isWide = words.contains("-wide")
    static let setsUp = words.contains("-setup")
    static let scene = value("-scene")
    static let plays = words.contains("-play") || scene != nil
    static func prepare() {
        if saved != nil { Account.auth = "https://192.0.2.1" }  // and never bother Sony
        if words.contains("-keep"), !pretended.store() { fatalError("the keychain doesn't work") }
    }
    #else
    static let saved: Saved? = nil
    static let power: Bool? = nil
    static let isWide = false, setsUp = false, plays = false
    static let scene: String? = nil
    static func prepare() {}
    #endif
}
