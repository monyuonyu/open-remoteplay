import SwiftUI

@main
struct OpenRemoteplay: App {
    @UIApplicationDelegateAdaptor(Turning.self) private var turning

    init() {
        Trial.prepare()
        RPRemote.speakJapanese(Bundle.main.preferredLocalizations.first == "ja")
    }

    var body: some Scene {
        WindowGroup { Home().preferredColorScheme(.dark).dynamicTypeSize(...DynamicTypeSize.xLarge) }
    }
}

/// A game lies on its side; everything else goes as the device is held.
final class Turning: NSObject, UIApplicationDelegate {
    private static var allowed: UIInterfaceOrientationMask = [.portrait, .landscape]

    func application(_: UIApplication, supportedInterfaceOrientationsFor _: UIWindow?) -> UIInterfaceOrientationMask { Turning.allowed }

    static func allow(_ mask: UIInterfaceOrientationMask) {
        allowed = mask
        for case let scene as UIWindowScene in UIApplication.shared.connectedScenes {
            for window in scene.windows {
                var top = window.rootViewController
                while let next = top?.presentedViewController { top = next }
                top?.setNeedsUpdateOfSupportedInterfaceOrientations()
            }
            scene.requestGeometryUpdate(.iOS(interfaceOrientations: mask)) { NSLog("not turned: %@", $0.localizedDescription) }
        }
    }
}
