import AVFoundation
import GameController
import SwiftUI

@MainActor
final class Player: ObservableObject {
    @Published private(set) var steps = Steps()
    @Published private(set) var showsControls = GCController.controllers().isEmpty
    @Published private(set) var showsPanel = false
    @Published private(set) var badge: Badge.Words?
    @Published private(set) var reading = Reading()
    @Published private(set) var saved: Saved
    let layer = AVSampleBufferDisplayLayer()

    private var onLeave: ((String) -> Void)?
    private var begun = false
    private var remote: RPPlayer?
    private var far: Psn.Call?  // while the console isn't at home
    private var goodbye: Task<Void, Never>?
    private var number = 0  // of the session, so that an earlier one's events aren't taken for this one's
    private var retries = 0
    private var observers: [NSObjectProtocol] = []

    init(_ saved: Saved, _ onLeave: @escaping (String) -> Void) {
        self.saved = saved
        self.onLeave = onLeave
    }

    private var wanted: Bool { onLeave != nil }

    func begin() {
        guard !begun else { return }
        begun = true
        Turning.allow(.landscape)
        if let scene = Trial.scene { return pose(scene) }
        UIApplication.shared.isIdleTimerDisabled = true
        func watch(_ name: Notification.Name, _ job: @escaping @MainActor (Player) -> Void) {
            observers.append(NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { if let self { job(self) } }
            })
        }
        watch(.GCControllerDidConnect) { $0.watchControllers() }
        watch(.GCControllerDidDisconnect) { $0.watchControllers() }
        // iOS stops the app soon after this, so tell the console now.
        watch(UIApplication.didEnterBackgroundNotification) { $0.leave() }
        watchControllers()
        inTurn { await $0.connect() }
    }

    /// The console goes into rest mode as the session ends.
    func rest() {
        remote?.restAtTheEnd()
        leave()
    }

    func leave(_ text: String = "") {
        guard let done = onLeave else { return }
        onLeave = nil
        observers.forEach(NotificationCenter.default.removeObserver)
        UIApplication.shared.isIdleTimerDisabled = false
        let time = UIApplication.shared.beginBackgroundTask()
        far?.stop()
        inTurn {
            await $0.disconnect()
            await $0.goodbye?.value
            UIApplication.shared.endBackgroundTask(time)
        }
        Turning.allow([.portrait, .landscape])
        done(text)
    }

    // --- Connecting -----------------------------------------------------------

    private var latestJob: Task<Void, Never>?

    /// Everything slow happens here, one thing after another.
    private func inTurn(_ job: @escaping @MainActor (Player) async -> Void) {
        let before = latestJob
        latestJob = Task {
            await before?.value
            await job(self)
        }
    }

    private func fail(_ why: String) {
        guard wanted else { return }
        showsPanel = false
        badge = nil
        steps.fail(why)
        // The console is told at once, so that it's free for the next try.
        inTurn { await $0.disconnect() }
    }

    func again() {
        steps.retry()
        retries = 0
        reconnect()
    }

    private func reconnect(after seconds: Double = 0) {
        inTurn {
            await $0.disconnect()
            try? await Task.sleep(nanoseconds: UInt64(seconds * 1e9))
            await $0.connect()
        }
    }

    private func connect() async {
        guard wanted, remote == nil else { return }
        steps.begin(say("Connecting to the PS5"), [say("Look for the PS5 at home"), say("Connect"), say("Receive the picture")])
        var woken = false
        let end = Date(timeIntervalSinceNow: 60)
        var home = Connection.shared.canBeAtHome
        while wanted, home {
            let found = await lookFor(saved)
            if let found, found.address != saved.address {
                saved.address = found.address
                saved.store()
            }
            if found?.awake == true { break }
            if (found == nil && !woken) || Date() > end {
                home = false
                break
            }
            if let found {
                steps.go(0, say("Wake the PS5"))
                RPRemote.wake(found.address, key: saved.registKey)
                woken = true
            }
            try? await Task.sleep(nanoseconds: 1_000_000_000)
        }
        guard wanted else { return }
        if !home {
            guard saved.refresh != nil else { return fail(say("The PS5 wasn't found. See that it's on, and on the same network.")) }
            do { try await callFromAfar() } catch {
                if (error as? Problem)?.refused == true {
                    // Then the first screen offers to sign in again.
                    saved.refresh = nil
                    saved.store()
                }
                return fail(error.localizedDescription)
            }
        } else {
            if woken { try? await Task.sleep(nanoseconds: 2_000_000_000) }
            steps.go(1)
        }
        guard wanted else { return }  // leaving takes care of the call
        number += 1
        let mine = number
        remote = RPPlayer(address: saved.address, registKey: saved.registKey, sessionKey: saved.sessionKey, kbps: rate,
                          thrifty: thrifty, enough: saved.enough ?? 0, paths: far, layer: layer) { [weak self] event, text in
            DispatchQueue.main.async { MainActor.assumeIsolated { self?.handle(event, text, mine) } }
        }
        if remote == nil { fail(say("The keys can't be read. Set up the PS5 again")) }
    }

    /// The console isn't here: PSN introduces us to it, and then the two talk directly.
    private func callFromAfar() async throws {
        steps.instead(say("Connecting to the PS5 from away"), say("It isn't at home"),
                      [say("Sign in to PSN"), say("Call the PS5"), say("Open the way for the controls"), say("Open the way for the picture"),
                       say("Receive the picture")])
        let old = saved.refresh ?? "", name = saved.name, known = saved.consoles ?? []
        let (token, refresh) = try await apart { try Account.renew(old) }
        if refresh != old {
            saved.refresh = refresh
            saved.store()
        }
        far = try await apart { [weak self] in
            let consoles = known.isEmpty ? try Psn.consoles(token) : known
            guard let console = consoles.first(where: { $0.name == name }) ?? (consoles.count == 1 ? consoles[0] : nil) else {
                throw Problem(say("PSN doesn't know this PS5"))
            }
            return try Psn.Call(token, console.number) { step in
                DispatchQueue.main.async { MainActor.assumeIsolated { self?.steps.go(1 + step.rawValue) } }
            }
        }
    }

    private func disconnect() async {
        number += 1
        watching?.cancel()
        earlier += remote?.line().bytes ?? 0
        latest = 0
        let old = remote, call = far
        remote = nil
        far = nil
        if let old { try? await apart { old.stop() } }
        // Its goodbye goes over the network, which the next try mustn't wait for.
        if let call { goodbye = Task { try? await apart { call.close() } } }
    }

    private func handle(_ event: RPEvent, _ text: String, _ session: Int) {
        guard wanted, session == number else { return }
        switch event {
        case .connected: steps.go(far == nil ? 2 : 5)
        case .playing:
            steps.finish()
            retries = 0
            watchLine()
            showLine()
        case .retry where retries < 12:
            retries += 1
            showsPanel = false
            reconnect(after: 2.5)
        default: fail(far?.trouble ?? text)
        }
    }

    // --- How it's connected -----------------------------------------------------

    private var earlier: Int64 = 0  // bytes in the sessions before this one, as when the quality was changed
    private var latest: Int64 = 0  // and in this one
    private var renewed = Date.distantPast
    private var watching: Task<Void, Never>?
    private var fading: Task<Void, Never>?
    private var hiding: Task<Void, Never>?

    private var away: Bool { far != nil || !Connection.shared.isLocal }
    /// A mobile network rarely holds more, and slowing down takes the console a few seconds.
    private var rate: Int {
        if Connection.shared.isMetered { return min(saved.kbps, 8000) }
        guard saved.kbps == Quality.high.kbps else { return saved.kbps }
        // The internet isn't for bursts like that. At home the most at first, then what the line has taken.
        return far != nil ? 30000 : saved.reach ?? saved.kbps
    }
    private var isThrifty: Bool { saved.kbps == Quality.least.kbps }
    /// Where to begin looking for the least data: a little above what was enough the last time. 0 for the other qualities.
    private var thrifty: Int {
        guard isThrifty else { return 0 }
        guard let enough = saved.enough, enough > 0 else { return 2500 }
        return min(max(enough * 23 / 20, 1200), 3500)
    }

    /// Once a second, for as long as there's a picture.
    private func watchLine() {
        watching?.cancel()
        reading.now = nil
        reading.narrow = false
        reading.away = away
        watching = Task { [weak self] in
            var at = Date(), second = 0
            while true {
                try? await Task.sleep(nanoseconds: 1_000_000_000)
                guard let self, !Task.isCancelled, let line = self.remote?.line() else { return }
                let now = Date()
                self.read(line, now.timeIntervalSince(at))
                at = now
                second += 1
                if second % 2 == 0 { self.learn(line) }
            }
        }
    }

    private func read(_ line: RPLine, _ seconds: Double) {
        let wasNarrow = reading.narrow
        reading.now = Int(Double(line.bytes - latest) * 8 / 1000 / seconds)
        latest = line.bytes
        reading.total = earlier + latest
        reading.away = away
        // The console has come down to less than half of what it was allowed.
        reading.narrow = !isThrifty && line.targetKbps > 0 && line.targetKbps < min(rate, 30000) / 2
        if reading.narrow != wasNarrow { showLine() }
    }

    /// What was enough goes on to the next time. Now and then a scene wants more than the console gives by itself.
    private func learn(_ line: RPLine) {
        if saved.kbps == Quality.high.kbps, line.nextKbps > 0, line.nextKbps != saved.reach {
            saved.reach = line.nextKbps
            saved.store()
        }
        guard isThrifty, line.enoughKbps > 0 else { return }
        if line.enoughKbps != saved.enough {
            saved.enough = line.enoughKbps
            saved.store()
        }
        guard line.stuck, Date().timeIntervalSince(renewed) > 120 else { return }
        renewed = Date()
        NSLog("too little data for this scene; starting again from %d", line.enoughKbps)
        startAnew(say("Adjusting the quality…"))
    }

    /// The last picture stays where it is meanwhile.
    private func startAnew(_ words: String) {
        steps.quiet = true
        fading?.cancel()
        badge = Badge.Words(away: away, text: words)
        again()
    }

    /// Only for a moment, and when there's something to say: a game needs its whole picture.
    private func showLine() {
        fading?.cancel()
        guard !showsPanel else { return badge = nil }
        badge = Badge.Words(away: reading.away, narrow: reading.narrow,
                            text: reading.place + (reading.narrow ? "・" + say("The line is busy, so the quality is lower") : ""))
        fading = Task { [weak self] in
            try? await Task.sleep(nanoseconds: 3_000_000_000)
            if !Task.isCancelled { withAnimation(.easeOut(duration: 0.6)) { self?.badge = nil } }
        }
    }

    func showPanel() {
        guard remote != nil else { return }
        badge = nil
        showsPanel = true
        keepPanel()
    }

    private func keepPanel() {
        hiding?.cancel()
        hiding = Task { [weak self] in
            try? await Task.sleep(nanoseconds: 6_000_000_000)
            if !Task.isCancelled { self?.showsPanel = false }
        }
    }

    func showMeter(_ on: Bool) {
        saved.meter = on
        saved.store()
        keepPanel()
    }

    /// Less mostly goes on without a break. For more the console has to be asked anew, which takes a moment.
    func change(_ q: Quality) {
        keepPanel()
        guard q.kbps != saved.kbps else { return }
        let less = q.kbps < saved.kbps
        saved.kbps = q.kbps
        saved.store()
        // The least needs fewer pictures and smaller packets as well, which only a new start brings.
        // As they are they'd never fit, and hardly any would arrive.
        if less, !isThrifty {
            remote?.limit(rate)
        } else if remote != nil {
            showsPanel = false
            startAnew(say("Changing the quality…"))
        }
    }

    // --- The controller ---------------------------------------------------------

    private var held = Pad()  // by the controller
    private var onScreen = Pad()

    /// While the controls are hidden, a touch brings them back.
    func touched() {
        showControls(true)
        showPanel()
    }

    func showControls(_ on: Bool) {
        guard on != showsControls else { return }
        showsControls = on
        touch(Pad())
    }

    func touch(_ pad: Pad) {
        onScreen = pad
        send()
    }

    private func send() {
        guard let remote else { return }
        let both = held.with(onScreen)
        for (i, finger) in both.fingers.enumerated() { remote.setFinger(i, down: finger != nil, x: finger?.x ?? 0, y: finger?.y ?? 0) }
        remote.setButtons(both.buttons, l2: both.l2, r2: both.r2, leftX: both.left.x, leftY: both.left.y,
                          rightX: both.right.x, rightY: both.right.y)
    }

    /// The buttons on the screen go as soon as a controller is there, and come back when the last one leaves.
    private func watchControllers() {
        let pads = GCController.controllers().compactMap(\.extendedGamepad)
        for pad in pads {
            // Or iOS would keep some buttons to itself.
            for button in [pad.buttonHome, pad.buttonOptions, pad.buttonMenu] { button?.preferredSystemGestureState = .disabled }
            pad.valueChangedHandler = { [weak self] pad, _ in
                MainActor.assumeIsolated { self?.take(pad) }
            }
        }
        if pads.isEmpty {
            held = Pad()
            send()
        }
        showControls(pads.isEmpty)
    }

    private func take(_ pad: GCExtendedGamepad) {
        let sense = pad as? GCDualSenseGamepad, shock = pad as? GCDualShockGamepad
        // As in core/include/rp/session.h.
        let inputs: [GCControllerButtonInput?] = [
            pad.buttonA, pad.buttonB, pad.buttonX, pad.buttonY,
            pad.dpad.left, pad.dpad.right, pad.dpad.up, pad.dpad.down,
            pad.leftShoulder, pad.rightShoulder, pad.leftThumbstickButton, pad.rightThumbstickButton,
            pad.buttonMenu, pad.buttonOptions, sense?.touchpadButton ?? shock?.touchpadButton, pad.buttonHome,
        ]
        var new = Pad()
        for (i, input) in inputs.enumerated() where input?.isPressed == true { new.buttons |= 1 << UInt32(i) }
        (new.l2, new.r2) = (pad.leftTrigger.value, pad.rightTrigger.value)
        new.left = [pad.leftThumbstick.xAxis.value, -pad.leftThumbstick.yAxis.value]
        new.right = [pad.rightThumbstick.xAxis.value, -pad.rightThumbstick.yAxis.value]
        for (i, finger) in [sense?.touchpadPrimary ?? shock?.touchpadPrimary,
                            sense?.touchpadSecondary ?? shock?.touchpadSecondary].enumerated() {
            // It rests at exactly the middle when nothing touches it.
            guard let x = finger?.xAxis.value, let y = finger?.yAxis.value, x != 0 || y != 0 else { continue }
            new.fingers[i] = [(x + 1) / 2, (1 - y) / 2]
        }
        let pressed = new.buttons & ~held.buttons
        held = new
        let leaving = Pad.l1 | Pad.r1 | Pad.options
        if new.buttons & leaving == leaving { return leave() }
        if steps.trouble != nil {
            if pressed & Pad.cross != 0 { again() } else if pressed & Pad.circle != 0 { leave() }
            return
        }
        if showsControls, new.isUsed { showControls(false) }
        send()
    }

    // --- For photographs --------------------------------------------------------

    private func pose(_ scene: String) {
        showsControls = true
        steps.begin(say("Connecting to the PS5"), [say("Look for the PS5 at home"), say("Connect"), say("Receive the picture")])
        if scene == "steps" { return steps.go(1) }
        if scene == "afar" || scene == "failed" {
            steps.instead(say("Connecting to the PS5 from away"), say("It isn't at home"),
                          [say("Sign in to PSN"), say("Call the PS5"), say("Open the way for the controls"),
                           say("Open the way for the picture"), say("Receive the picture")])
            steps.go(scene == "afar" ? 3 : 2)
            if scene == "failed" { steps.fail(say("The PS5 doesn't answer the call. See that no other device is playing on it")) }
            return
        }
        steps.finish()
        reading = Reading(away: scene == "panel", narrow: scene == "meter", now: 7421, total: 1_234_567_890)
        showsPanel = scene == "panel"
        if scene == "change" { badge = Badge.Words(away: false, text: say("Changing the quality…")) }
        if scene == "meter" {
            badge = Badge.Words(away: false, narrow: true, text: say("At home") + "・" + say("The line is busy, so the quality is lower"))
        }
    }
}
