import SwiftUI

struct Home: View {
    private enum Power { case looking, on, resting, missing }
    private enum Setup: Int, Identifiable {
        case console, account
        var id: Int { rawValue }
    }
    /// What was found on one network says nothing on another, and nobody looks while there's a game.
    private struct Looking: Equatable { let identifier: String, network: Int, wanted: Bool }

    @State private var saved = Saved.load()
    @State private var message = ""
    @State private var power = Power.looking
    @State private var playing = Trial.plays
    @State private var setup: Setup? = Trial.setsUp ? .console : nil
    @ObservedObject private var connection = Connection.shared
    @Environment(\.scenePhase) private var phase

    var body: some View {
        GeometryReader { g in
            let wide = g.size.width > g.size.height
            ScrollView(showsIndicators: false) {
                VStack(spacing: 18) {
                    Group {
                        if !saved.registered { welcome }
                        else if wide { HStack(alignment: .top, spacing: 32) { console; quality } }
                        else { VStack(spacing: 26) { console; quality } }
                    }.card().frame(maxWidth: wide && saved.registered ? 760 : 420)
                    if !message.isEmpty {
                        Text(message).font(.system(size: 15)).foregroundColor(Look.soft).multilineTextAlignment(.center)
                    }
                }.padding(.horizontal, 24).padding(.vertical, 20).frame(maxWidth: .infinity, minHeight: g.size.height)
            }
        }
        .foregroundColor(Look.ink).background(Backdrop())
        .task(id: Looking(identifier: saved.identifier, network: connection.changes,
                          wanted: phase == .active && !playing && saved.registered)) { await look() }
        .fullScreenCover(isPresented: $playing) {
            Game(saved) { text in
                message = text
                saved = Saved.load()
                playing = false
            }
        }
        .sheet(item: $setup) { what in
            SetUp(saved: $saved, onlyAccount: what == .account) { text in
                message = text
                setup = nil
            }
        }
        .onAppear { if Trial.isWide { Turning.allow(.landscape) } }
    }

    private var console: some View {
        VStack(alignment: .leading, spacing: 0) {
            Text(saved.title).font(.system(size: 30, weight: .semibold)).lineLimit(2).minimumScaleFactor(0.6)
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                Circle().fill(colour).frame(width: 9, height: 9)
                Text(state).font(.system(size: 15)).foregroundColor(Look.soft).fixedSize(horizontal: false, vertical: true)
            }.padding(.top, 6).accessibilityElement(children: .combine)
            Button { message = ""; playing = true } label: {
                HStack(spacing: 10) {
                    Image(systemName: "play.fill")
                    Text(say("Play"))
                }
            }.buttonStyle(Primary()).padding(.top, 22)
        }.frame(maxWidth: .infinity, alignment: .leading)
    }

    private var colour: Color {
        switch power {
        case .looking, .missing: return Look.missing
        case .on: return Look.good
        case .resting: return Look.asleep
        }
    }

    private var state: String {
        switch power {
        case .looking: return say("Looking…")
        case .on: return say("On")
        case .resting: return say("Resting · playing wakes it")
        case .missing: return saved.refresh == nil ? say("Not found at home") : say("Not at home · playing connects from away")
        }
    }

    private var quality: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(say("Quality")).font(.system(size: 15)).foregroundColor(Look.soft)
            Qualities(chosen: saved.kbps) { q in
                saved.kbps = q.kbps
                saved.store()
            }
            // As high for one line as for two, so that nothing moves.
            Text(Quality.of(saved.kbps).detail).font(.system(size: 13)).foregroundColor(Look.soft)
                .frame(maxWidth: .infinity, minHeight: 32, alignment: .topLeading)
            VStack(spacing: 0) {
                if saved.refresh == nil { Button(say("Play away from home, too")) { setup = .account }.buttonStyle(Quiet()) }
                Button(say("Set up again")) { setup = .console }.buttonStyle(Quiet(colour: Look.soft))
            }
        }.frame(maxWidth: .infinity, alignment: .leading)
    }

    private var welcome: some View {
        VStack(alignment: .leading, spacing: 0) {
            Text(say("Your PS5, on this screen.")).font(.system(size: 28, weight: .semibold))
            Text(say("First, set up the PS5 at home. Turn it on, and connect this device to the same network."))
                .font(.system(size: 15)).lineSpacing(4).foregroundColor(Look.soft).padding(.top, 10)
            Button(say("Set up a PS5")) { setup = .console }.buttonStyle(Primary()).padding(.top, 24)
        }.frame(maxWidth: .infinity, alignment: .leading)
    }

    /// Asks around whether the console is on, without waking it.
    private func look() async {
        guard phase == .active, !playing, saved.registered else { return }
        power = .looking
        while !Task.isCancelled {
            let found = await lookFor(saved)
            if Task.isCancelled { return }
            power = found.map { $0.awake ? .on : .resting } ?? .missing
            if let pretended = Trial.power { power = pretended ? .on : .resting }
            try? await Task.sleep(nanoseconds: 8_000_000_000)
        }
    }
}
