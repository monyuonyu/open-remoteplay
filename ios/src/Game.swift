import AVFoundation
import GameController
import SwiftUI

struct Game: View {
    let saved: Saved
    let onLeave: (String) -> Void
    @StateObject private var player = Player()

    var body: some View {
        ZStack {
            Color.black
            Picture(layer: player.layer)
            if !player.status.isEmpty { VStack(spacing: 16) { ProgressView(); Text(player.status) } }
            if player.showsLeave {
                Button("終わる") { player.leave("") }.buttonStyle(.borderedProminent)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topTrailing).padding(30)
            }
        }
        .ignoresSafeArea().persistentSystemOverlays(.hidden).statusBarHidden()
        .onTapGesture { player.showsLeave.toggle() }
        .onAppear { player.begin(saved, onLeave) }
    }
}

private struct Picture: UIViewRepresentable {
    let layer: AVSampleBufferDisplayLayer
    final class Holder: UIView {
        override func layoutSubviews() {
            super.layoutSubviews()
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            layer.sublayers?.forEach { $0.frame = bounds }
            CATransaction.commit()
        }
    }
    func makeUIView(context: Context) -> Holder {
        let view = Holder()
        layer.videoGravity = .resizeAspect
        view.layer.addSublayer(layer)
        return view
    }
    func updateUIView(_ view: Holder, context: Context) {}
}

@MainActor
final class Player: ObservableObject {
    @Published var status = "PS5 を探しています…"
    @Published var showsLeave = false
    let layer = AVSampleBufferDisplayLayer()
    private var remote: RPPlayer?
    private var connecting: Task<Void, Never>?
    private var onLeave: ((String) -> Void)?
    private var retries = 0
    private var observers: [NSObjectProtocol] = []

    func begin(_ saved: Saved, _ onLeave: @escaping (String) -> Void) {
        guard self.onLeave == nil else { return }
        self.onLeave = onLeave
        UIApplication.shared.isIdleTimerDisabled = true
        let center = NotificationCenter.default
        observers = [
            center.addObserver(forName: .GCControllerDidConnect, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.watchControllers() }
            },
            // iOS stops the app soon after this, so tell the console now.
            center.addObserver(forName: UIApplication.didEnterBackgroundNotification, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.leave("") }
            },
        ]
        watchControllers()
        connecting = Task { await connect(saved) }
    }

    func leave(_ text: String) {
        guard let done = onLeave else { return }
        onLeave = nil
        connecting?.cancel()
        observers.forEach(NotificationCenter.default.removeObserver)
        UIApplication.shared.isIdleTimerDisabled = false
        let old = remote
        remote = nil
        let time = UIApplication.shared.beginBackgroundTask()
        Task.detached {
            old?.stop()
            await UIApplication.shared.endBackgroundTask(time)
        }
        done(text)
    }

    private func connect(_ saved: Saved) async {
        var saved = saved, woken = false
        let end = Date().addingTimeInterval(60)
        while !Task.isCancelled {
            let known = saved
            let found = await Task.detached { () -> RPConsole? in
                RPRemote.search(at: known.address, seconds: 0.5).first { $0.identifier == known.identifier }
                    ?? RPRemote.search(at: "", seconds: 2).first { $0.identifier == known.identifier }
            }.value
            if let found, found.address != saved.address {
                saved.address = found.address
                saved.store()
            }
            if found?.awake == true { break }
            if (found == nil && !woken) || Date() > end { return leave("PS5 が見つかりません") }
            if let found {
                status = "PS5 を起こしています…"
                RPRemote.wake(found.address, key: saved.registKey)
                woken = true
            }
            try? await Task.sleep(nanoseconds: 1_000_000_000)
        }
        if woken { try? await Task.sleep(nanoseconds: 2_000_000_000) }
        guard !Task.isCancelled, onLeave != nil else { return }
        status = "接続しています…"
        let final = saved
        remote = RPPlayer(address: saved.address, registKey: saved.registKey, sessionKey: saved.sessionKey,
                          kbps: saved.kbps, layer: layer) { [weak self] event, text in
            Task { @MainActor in self?.handle(event, text, final) }
        }
        if remote == nil { leave("鍵を読めません。登録し直してください") }
    }

    private func handle(_ event: RPEvent, _ text: String, _ saved: Saved) {
        guard onLeave != nil else { return }
        switch event {
        case .playing:
            status = ""
            retries = 0
        case .retry where retries < 12:
            retries += 1
            status = "つなぎ直しています…"
            let old = remote
            remote = nil
            connecting = Task {
                await Task.detached { old?.stop() }.value
                try? await Task.sleep(nanoseconds: 2_500_000_000)
                await connect(saved)
            }
        default: leave(text)
        }
    }

    private func watchControllers() {
        for controller in GCController.controllers() {
            guard let pad = controller.extendedGamepad else { continue }
            // Or iOS would keep some buttons to itself.
            for button in [pad.buttonHome, pad.buttonOptions, pad.buttonMenu] { button?.preferredSystemGestureState = .disabled }
            pad.valueChangedHandler = { [weak self] pad, _ in
                MainActor.assumeIsolated { self?.send(pad) }
            }
        }
    }

    private func send(_ pad: GCExtendedGamepad) {
        // As in core/include/rp/session.h.
        let touchpad = (pad as? GCDualSenseGamepad)?.touchpadButton ?? (pad as? GCDualShockGamepad)?.touchpadButton
        let inputs: [GCControllerButtonInput?] = [
            pad.buttonA, pad.buttonB, pad.buttonX, pad.buttonY,
            pad.dpad.left, pad.dpad.right, pad.dpad.up, pad.dpad.down,
            pad.leftShoulder, pad.rightShoulder, pad.leftThumbstickButton, pad.rightThumbstickButton,
            pad.buttonMenu, pad.buttonOptions, touchpad, pad.buttonHome,
        ]
        let sense = pad as? GCDualSenseGamepad, shock = pad as? GCDualShockGamepad
        for (i, finger) in [sense?.touchpadPrimary ?? shock?.touchpadPrimary,
                            sense?.touchpadSecondary ?? shock?.touchpadSecondary].enumerated() {
            guard let finger else { continue }
            // It rests at exactly the middle when nothing touches it.
            let x = finger.xAxis.value, y = finger.yAxis.value
            remote?.setFinger(i, down: x != 0 || y != 0, x: (x + 1) / 2, y: (1 - y) / 2)
        }
        var buttons: UInt32 = 0
        for (i, input) in inputs.enumerated() where input?.isPressed == true { buttons |= 1 << UInt32(i) }
        remote?.setButtons(buttons, l2: pad.leftTrigger.value, r2: pad.rightTrigger.value,
                           leftX: pad.leftThumbstick.xAxis.value, leftY: -pad.leftThumbstick.yAxis.value,
                           rightX: pad.rightThumbstick.xAxis.value, rightY: -pad.rightThumbstick.yAxis.value)
        let leaving: UInt32 = 1 << 8 | 1 << 9 | 1 << 12
        if buttons & leaving == leaving { leave("") }
    }
}
