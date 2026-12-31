import SwiftUI

/// What the connection is like and takes.
struct Reading {
    var away = false, narrow = false
    var now: Int?  // kbit/s, once it's known
    var total: Int64 = 0  // bytes since the game was opened

    var speed: String? { now.map { String(format: "%.1f Mbps", Double($0) / 1000) } }
    var amount: String { total < 1_000_000_000 ? "\(total / 1_000_000) MB" : String(format: "%.2f GB", Double(total) / 1e9) }
    var place: String { away ? say("From away") : say("At home") }
}

/// Says for a moment whether the console is at home or far away, and what's going on.
struct Badge: View {
    struct Words: Equatable {
        var away: Bool, narrow = false, text: String
    }
    let words: Words

    var body: some View {
        HStack(spacing: 8) {
            // Amber stands for a line that has got narrow.
            Image(systemName: words.away ? "globe" : "house").foregroundColor(words.narrow ? Look.asleep : .white)
            Text(words.text).foregroundColor(.white)
        }.font(.system(size: 13)).padding(.horizontal, 12).frame(minHeight: 30).background(Capsule().fill(.black.opacity(0.55)))
            .accessibilityElement(children: .combine)
    }
}

/// Always there for those who want it, and small.
struct Meter: View {
    let reading: Reading
    var body: some View {
        if let speed = reading.speed {
            Text("\(speed) ・ \(reading.amount)").font(.system(size: 11).monospacedDigit()).foregroundColor(.white.opacity(0.82))
                .shadow(color: .black, radius: 2)  // to be read on a bright picture, too
        }
    }
}

/// Shown for a while after a touch.
struct LinePanel: View {
    let reading: Reading
    let kbps: Int
    @Binding var always: Bool
    let choose: (Quality) -> Void, end: () -> Void, rest: () -> Void

    var body: some View {
        VStack(spacing: 10) {
            HStack {
                Text(reading.place + "・" + (reading.narrow ? say("Busy") : say("Good"))).font(.system(size: 15, weight: .semibold))
                Spacer()
                Text([reading.speed, say("This time %@", reading.amount)].compactMap { $0 }.joined(separator: " ・ "))
                    .font(.system(size: 14).monospacedDigit()).foregroundColor(Look.soft)
            }.lineLimit(1).minimumScaleFactor(0.8)
            Qualities(chosen: kbps, height: 40, choose: choose)
            HStack(spacing: 14) {
                Toggle(isOn: $always) {
                    Text(say("Always show data use")).font(.system(size: 14)).foregroundColor(Look.soft).lineLimit(1).minimumScaleFactor(0.8)
                }.tint(Look.busy)
                Button(action: end) {
                    Text(say("End")).font(.system(size: 14, weight: .semibold)).padding(.horizontal, 18).frame(minHeight: 36)
                        .background(Capsule().fill(.white.opacity(0.14)))
                }.buttonStyle(.plain)
            }
            Button(action: rest) {
                Text(say("Put the PS5 in rest mode and stop")).font(.system(size: 14, weight: .semibold)).lineLimit(1).minimumScaleFactor(0.8)
                    .padding(.horizontal, 12).frame(maxWidth: .infinity, minHeight: 36).background(Capsule().fill(.white.opacity(0.14)))
            }.buttonStyle(.plain)
        }
        .foregroundColor(Look.ink).padding(14).frame(width: 400)
        .background(RoundedRectangle(cornerRadius: 24).fill(Look.rgb(12, 16, 34, 0.78)))
        .overlay(RoundedRectangle(cornerRadius: 24).strokeBorder(.white.opacity(0.16)))
        .contentShape(Rectangle()).onTapGesture {}  // a touch beside a button isn't one for the game
    }
}
