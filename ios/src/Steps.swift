import SwiftUI

/// What has to happen before there's a picture: what's done, what's going on and what's still to come.
struct Steps {
    enum State { case waiting, now, done, skipped, failed }
    struct Step: Identifiable {
        let id: Int
        var name: String, state = State.waiting
    }

    private(set) var title = ""
    private(set) var list: [Step] = []
    private(set) var trouble: String?
    private(set) var going = true
    private var now = -1
    /// Out of sight until something goes wrong, as when only the quality changes.
    var quiet = false

    var shown: Bool { trouble != nil || (going && !quiet) }

    mutating func begin(_ heading: String, _ names: [String]) {
        title = heading
        trouble = nil
        going = true
        list = []
        now = -1
        add(names)
        go(0)
    }

    private mutating func add(_ names: [String]) { for name in names { list.append(Step(id: list.count, name: name)) } }

    /// The console isn't at home after all: the rest of the way is another one.
    mutating func instead(_ heading: String, _ found: String, _ names: [String]) {
        title = heading
        list = [Step(id: 0, name: found, state: .skipped)]
        add(names)
        now = 0
        go(1)
    }

    /// Everything before `step` is done.
    mutating func go(_ step: Int, _ name: String? = nil) {
        guard list.indices.contains(step), step >= now else { return }
        for i in max(now, 0)..<step where list[i].state != .skipped { list[i].state = .done }
        list[step].state = .now
        if let name { list[step].name = name }
        now = step
    }

    /// Stays, so that one can see how far it got.
    mutating func fail(_ why: String) {
        quiet = false
        going = true
        if list.indices.contains(now) { list[now].state = .failed }
        trouble = why
    }

    mutating func retry() { trouble = nil }

    mutating func finish() {
        quiet = false
        going = false
        trouble = nil
    }
}

struct StepsView: View {
    let steps: Steps
    let again: () -> Void, back: () -> Void

    var body: some View {
        GeometryReader { g in
            ZStack {
                Backdrop()
                Group {
                    // A phone on its side hasn't the height for everything below each other.
                    if let trouble = steps.trouble, g.size.height < 480 {
                        HStack(alignment: .center, spacing: 32) {
                            list
                            VStack(spacing: 18) { why(trouble); buttons }.frame(maxWidth: .infinity)
                        }.card(across: 30, down: 22).frame(maxWidth: 700)
                    } else {
                        VStack(alignment: .leading, spacing: 12) {
                            list
                            if let trouble = steps.trouble { why(trouble) }
                            buttons
                        }.card(across: 30, down: 22).frame(maxWidth: 430)
                    }
                }.padding(.horizontal, 16).frame(maxWidth: .infinity, maxHeight: .infinity)
            }
        }.foregroundColor(Look.ink)
    }

    private var list: some View {
        VStack(alignment: .leading, spacing: 0) {
            Text(steps.title).font(.system(size: 22, weight: .semibold)).lineLimit(2).minimumScaleFactor(0.7).padding(.bottom, 10)
            ForEach(steps.list) { step in
                HStack(spacing: 14) {
                    Mark(state: step.state).frame(width: 22, height: 22)
                    Text(step.name).font(.system(size: 16)).lineLimit(1).minimumScaleFactor(0.7)
                        .foregroundColor(step.state == .waiting || step.state == .skipped ? Look.soft : Look.ink)
                }.frame(height: 34).accessibilityElement(children: .combine)
            }
        }.frame(maxWidth: .infinity, alignment: .leading)
    }

    private func why(_ trouble: String) -> some View {
        Text(trouble).font(.system(size: 15)).lineSpacing(3).fixedSize(horizontal: false, vertical: true)
            .frame(maxWidth: .infinity, alignment: .leading)
    }

    private var buttons: some View {
        HStack(spacing: 12) {
            if steps.trouble != nil { Button(say("Try again"), action: again).buttonStyle(Primary(height: 48)) }
            Button(say("Back"), action: back).buttonStyle(Quiet(size: 16))
        }
    }
}

private struct Mark: View {
    let state: Steps.State

    var body: some View {
        switch state {
        case .waiting: Circle().strokeBorder(.white.opacity(0.27), lineWidth: 2.4).accessibilityLabel(say("Still to come"))
        case .now: Turner().accessibilityLabel(say("Going on"))
        case .done: disc("checkmark", Look.good).accessibilityLabel(say("Done"))
        case .skipped: disc("minus", Look.missing).accessibilityLabel(say("Skipped"))
        case .failed: disc("xmark", Look.bad).accessibilityLabel(say("Failed"))
        }
    }

    private func disc(_ symbol: String, _ colour: Color) -> some View {
        Circle().fill(colour).overlay(Image(systemName: symbol).font(.system(size: 11, weight: .heavy)).foregroundColor(Look.night))
    }

    private struct Turner: View {
        var body: some View {
            TimelineView(.animation) { time in
                Circle().strokeBorder(.white.opacity(0.2), lineWidth: 2.4).overlay(
                    Circle().inset(by: 1.2).trim(from: 0, to: 0.28).stroke(Look.busy, style: StrokeStyle(lineWidth: 2.4, lineCap: .round))
                        .rotationEffect(.degrees(time.date.timeIntervalSinceReferenceDate.truncatingRemainder(dividingBy: 0.9) * 400)))
            }
        }
    }
}
