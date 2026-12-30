import SwiftUI

/// How it all looks: colours, shapes and the few kinds of buttons.
enum Look {
    static let ink = rgb(242, 244, 255)
    static let soft = rgb(214, 220, 245, 0.67)
    static let good = rgb(94, 226, 160)
    static let asleep = rgb(255, 196, 92)
    static let missing = rgb(150, 156, 180)
    static let bad = rgb(255, 112, 112)
    static let busy = rgb(122, 150, 255)
    static let night = rgb(12, 16, 34)

    static func rgb(_ r: Double, _ g: Double, _ b: Double, _ opacity: Double = 1) -> Color {
        Color(red: r / 255, green: g / 255, blue: b / 255, opacity: opacity)
    }
}

/// Night blue with two faint lights in it.
struct Backdrop: View {
    var body: some View {
        GeometryReader { g in
            let far = max(g.size.width, g.size.height)
            ZStack {
                LinearGradient(colors: [Look.rgb(14, 18, 40), Look.rgb(5, 6, 14)], startPoint: .top, endPoint: .bottom)
                RadialGradient(colors: [Look.rgb(70, 92, 255, 0.43), Look.rgb(70, 92, 255, 0)], center: UnitPoint(x: 0.12, y: 0.05),
                               startRadius: 0, endRadius: far * 0.62)
                RadialGradient(colors: [Look.rgb(150, 70, 255, 0.31), Look.rgb(150, 70, 255, 0)], center: UnitPoint(x: 0.95, y: 0.98),
                               startRadius: 0, endRadius: far * 0.58)
            }
        }.ignoresSafeArea()
    }
}

extension View {
    func card(across: CGFloat = 28, down: CGFloat = 26) -> some View {
        padding(.horizontal, across).padding(.vertical, down)
            .background(RoundedRectangle(cornerRadius: 28).fill(.white.opacity(0.08)))
            .overlay(RoundedRectangle(cornerRadius: 28).strokeBorder(.white.opacity(0.11)))
    }
}

struct Primary: ButtonStyle {
    var height: CGFloat = 60
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: height * 0.32, weight: .semibold)).foregroundColor(Look.ink)
            .frame(maxWidth: .infinity, minHeight: height)
            .background(Capsule().fill(LinearGradient(colors: [Look.rgb(74, 108, 255), Look.rgb(142, 84, 255)],
                                                      startPoint: .leading, endPoint: .trailing)))
            .opacity(configuration.isPressed ? 0.75 : 1)
    }
}

struct Quiet: ButtonStyle {
    var colour = Look.ink
    var size: CGFloat = 14
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: size, weight: .semibold)).foregroundColor(colour)
            .frame(maxWidth: .infinity, minHeight: 44).contentShape(Rectangle())
            .opacity(configuration.isPressed ? 0.5 : 1)
    }
}

/// What a picture may cost, and how that's put.
struct Quality: Identifiable {
    let kbps: Int, name: String, detail: String
    var id: Int { kbps }

    static let all = [
        Quality(kbps: 2000, name: say("Least"), detail: say("Keeps finding the least data that still plays")),
        Quality(kbps: 8000, name: say("Saver"), detail: say("Up to %d Mbps", 8)),
        Quality(kbps: 15000, name: say("Standard"), detail: say("Up to %d Mbps", 15)),
        Quality(kbps: 240000, name: say("High"), detail: say("The best picture, the soonest. For playing at home")),
    ]
    static let least = all[0], high = all[3]
    static func of(_ kbps: Int) -> Quality { all.first { $0.kbps == kbps } ?? all[2] }
}

struct Qualities: View {
    let chosen: Int
    var height: CGFloat = 44
    let choose: (Quality) -> Void

    var body: some View {
        HStack(spacing: 0) {
            ForEach(Quality.all) { q in
                let on = q.kbps == Quality.of(chosen).kbps
                Button { choose(q) } label: {
                    Text(q.name).font(.system(size: 15, weight: .semibold)).lineLimit(1).minimumScaleFactor(0.7)
                        .foregroundColor(on ? Look.ink : Look.soft).padding(.horizontal, 4)
                        .frame(maxWidth: .infinity, minHeight: height)
                        .background(Capsule().fill(.white.opacity(on ? 0.19 : 0))).contentShape(Rectangle())
                }.buttonStyle(.plain).accessibilityAddTraits(on ? .isSelected : [])
            }
        }.padding(3).background(Capsule().fill(.black.opacity(0.27)))
    }
}
