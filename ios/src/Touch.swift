import SwiftUI

/// The state of a PS5 controller, numbered as in core/include/rp/session.h.
struct Pad: Equatable {
    static let cross: UInt32 = 1, circle: UInt32 = 1 << 1, square: UInt32 = 1 << 2, triangle: UInt32 = 1 << 3
    static let left: UInt32 = 1 << 4, right: UInt32 = 1 << 5, up: UInt32 = 1 << 6, down: UInt32 = 1 << 7
    static let l1: UInt32 = 1 << 8, r1: UInt32 = 1 << 9, l3: UInt32 = 1 << 10, r3: UInt32 = 1 << 11
    static let options: UInt32 = 1 << 12, create: UInt32 = 1 << 13, touchpad: UInt32 = 1 << 14, home: UInt32 = 1 << 15

    var buttons: UInt32 = 0
    var l2: Float = 0, r2: Float = 0
    var left = SIMD2<Float>(), right = SIMD2<Float>()  // sticks, from -1 to 1; down is positive
    var fingers: [SIMD2<Float>?] = [nil, nil]  // on the touchpad, from 0 to 1

    /// What two sources hold down together.
    func with(_ o: Pad) -> Pad {
        Pad(buttons: buttons | o.buttons, l2: max(l2, o.l2), r2: max(r2, o.r2), left: left + o.left, right: right + o.right,
            fingers: [fingers[0] ?? o.fingers[0], fingers[1] ?? o.fingers[1]])
    }
    /// Resting sticks still send a little: only a real push counts.
    var isUsed: Bool {
        buttons != 0 || max(l2, r2) > 0.4 || fingers[0] != nil || [left.x, left.y, right.x, right.y].contains { abs($0) > 0.4 }
    }
}

/// Buttons and sticks drawn over the picture, for playing without a controller.
struct TouchControls: UIViewRepresentable {
    let onHide: () -> Void, onMiss: () -> Void, onChange: (Pad) -> Void

    func makeUIView(context: Context) -> ControlsView { ControlsView(self) }
    func updateUIView(_ view: ControlsView, context: Context) {}

    /// Everything is a part of this in size. On narrow screens it shrinks to fit.
    static func unit(_ size: CGSize) -> CGFloat { min(size.height, size.width / 1.9) }
}

final class ControlsView: UIView {
    private enum Kind { case button, l2, r2, leftStick, rightStick, touchpad, dpad, hide }
    private enum Side { case left, right, middle }

    private final class Control {
        let kind: Kind, label: String, button: UInt32, x: CGFloat, y: CGFloat, radius: CGFloat, side: Side
        var at = CGPoint.zero, r: CGFloat = 0
        var finger = CGVector.zero  // where a stick is pushed, from -1 to 1
        var touch: UITouch?

        /// Places are parts of the unit, from the edge or the middle. A label beginning with a dot is a symbol.
        init(_ kind: Kind, _ label: String, _ x: CGFloat, _ y: CGFloat, _ radius: CGFloat, _ side: Side = .left, _ button: UInt32 = 0) {
            (self.kind, self.label, self.x, self.y, self.radius, self.side, self.button) = (kind, label, x, y, radius, side, button)
        }
    }

    private static let directions: [(x: CGFloat, y: CGFloat, button: UInt32)] =
        [(-1, 0, Pad.left), (1, 0, Pad.right), (0, -1, Pad.up), (0, 1, Pad.down)]

    private let controls = [
        Control(.leftStick, "", 0.58, 0.76, 0.17),
        Control(.rightStick, "", 0.58, 0.76, 0.17, .right),
        Control(.dpad, "", 0.26, 0.48, 0.17),
        Control(.button, ".triangle", 0.26, 0.36, 0.068, .right, Pad.triangle),
        Control(.button, ".xmark", 0.26, 0.60, 0.068, .right, Pad.cross),
        Control(.button, ".square", 0.38, 0.48, 0.068, .right, Pad.square),
        Control(.button, ".circle", 0.14, 0.48, 0.068, .right, Pad.circle),
        Control(.l2, "L2", 0.14, 0.11, 0.075),
        Control(.button, "L1", 0.32, 0.11, 0.075, .left, Pad.l1),
        Control(.r2, "R2", 0.14, 0.11, 0.075, .right),
        Control(.button, "R1", 0.32, 0.11, 0.075, .right, Pad.r1),
        Control(.button, "L3", 0.14, 0.86, 0.055, .left, Pad.l3),
        Control(.button, "R3", 0.14, 0.86, 0.055, .right, Pad.r3),
        Control(.touchpad, say("Touchpad (swipe, or tap twice to press)"), 0, 0.11, 0.30, .middle),
        Control(.button, "CREATE", -0.44, 0.11, 0.06, .middle, Pad.create),
        Control(.button, "OPTIONS", 0.44, 0.11, 0.06, .middle, Pad.options),
        Control(.button, "PS", -0.07, 0.93, 0.05, .middle, Pad.home),
        Control(.hide, say("Hide"), 0.07, 0.93, 0.05, .middle),
    ]
    private let owner: TouchControls
    private let tick = UIImpactFeedbackGenerator(style: .light)
    private var unit: CGFloat = 0
    private var padTouched: TimeInterval = 0
    private var padPressed = false
    private var pad = Pad()

    init(_ owner: TouchControls) {
        self.owner = owner
        super.init(frame: .zero)
        isMultipleTouchEnabled = true
        isOpaque = false
        backgroundColor = .clear
        contentMode = .redraw
        isAccessibilityElement = true
        accessibilityTraits = .allowsDirectInteraction
        accessibilityLabel = say("Controller")
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError() }

    override func layoutSubviews() {
        super.layoutSubviews()
        // The screen's corners and what's cut out of it are no place for buttons.
        let insets = window?.safeAreaInsets ?? .zero
        let area = bounds.inset(by: UIEdgeInsets(top: 0, left: insets.left, bottom: insets.bottom / 2, right: insets.right))
        unit = TouchControls.unit(area.size)
        for c in controls {
            switch c.side {
            case .left: c.at.x = area.minX + c.x * unit
            case .right: c.at.x = area.maxX - c.x * unit
            case .middle: c.at.x = area.midX + c.x * unit
            }
            c.at.y = c.y < 0.3 ? area.minY + c.y * unit : area.maxY - (1 - c.y) * unit
            c.r = c.radius * unit
        }
        setNeedsDisplay()
    }

    override func safeAreaInsetsDidChange() {
        super.safeAreaInsetsDidChange()
        setNeedsLayout()
    }

    override func draw(_: CGRect) {
        guard let g = UIGraphicsGetCurrentContext() else { return }
        let line = UIColor(white: 1, alpha: 0.47)
        line.setStroke()
        g.setLineWidth(unit * 0.005)
        func disc(_ at: CGPoint, _ r: CGFloat) -> CGRect { CGRect(x: at.x - r, y: at.y - r, width: 2 * r, height: 2 * r) }
        for c in controls {
            let held = c.touch != nil
            UIColor(white: 1, alpha: held ? 0.43 : 0.18).setFill()
            switch c.kind {
            case .touchpad:
                let box = UIBezierPath(roundedRect: CGRect(x: c.at.x - c.r, y: c.at.y - c.r * 0.3, width: 2 * c.r, height: c.r * 0.6),
                                       cornerRadius: c.r * 0.08)
                box.lineWidth = unit * 0.005
                if padPressed { box.fill() } else { box.stroke() }
            case .leftStick, .rightStick:
                g.strokeEllipse(in: disc(c.at, c.r))
                g.fillEllipse(in: disc(CGPoint(x: c.at.x + c.finger.dx * c.r * 0.6, y: c.at.y + c.finger.dy * c.r * 0.6), c.r * 0.45))
            case .dpad:
                for d in ControlsView.directions {
                    UIColor(white: 1, alpha: held && pad.buttons & d.button != 0 ? 0.5 : 0.18).setFill()
                    let at = CGPoint(x: c.at.x + d.x * c.r * 0.68, y: c.at.y + d.y * c.r * 0.68)
                    g.fillEllipse(in: disc(at, c.r * 0.36))
                    let a = c.r * 0.14
                    UIColor(white: 1, alpha: 0.78).setFill()
                    g.move(to: CGPoint(x: at.x + d.x * a, y: at.y + d.y * a))
                    g.addLine(to: CGPoint(x: at.x - d.x * a * 0.7 - d.y * a, y: at.y - d.y * a * 0.7 - d.x * a))
                    g.addLine(to: CGPoint(x: at.x - d.x * a * 0.7 + d.y * a, y: at.y - d.y * a * 0.7 + d.x * a))
                    g.fillPath()
                }
            default: g.fillEllipse(in: disc(c.at, c.r))
            }
            name(c)
        }
    }

    private func name(_ c: Control) {
        let colour = UIColor(white: 1, alpha: 0.78)
        if c.label.hasPrefix(".") {
            let look = UIImage.SymbolConfiguration(pointSize: c.r * 0.8, weight: .medium)
            guard let symbol = UIImage(systemName: String(c.label.dropFirst()), withConfiguration: look)?
                .withTintColor(colour, renderingMode: .alwaysOriginal) else { return }
            symbol.draw(at: CGPoint(x: c.at.x - symbol.size.width / 2, y: c.at.y - symbol.size.height / 2))
        } else if !c.label.isEmpty {
            // As large as there's room for, up to a point.
            let most = c.kind == .touchpad ? c.r * 0.085 : c.r * 0.8
            let width = (c.label as NSString).size(withAttributes: [.font: UIFont.systemFont(ofSize: most)]).width
            let font = UIFont.systemFont(ofSize: most * min(1, c.r * 1.6 / width))
            let text = NSAttributedString(string: c.label, attributes: [.font: font, .foregroundColor: colour])
            let room = text.size()
            text.draw(at: CGPoint(x: c.at.x - room.width / 2, y: c.at.y - room.height / 2))
        }
    }

    private func find(_ p: CGPoint) -> Control? {
        func distance(_ c: Control) -> CGFloat {
            if c.kind == .touchpad { return abs(p.x - c.at.x) < c.r && abs(p.y - c.at.y) < c.r * 0.34 ? 0 : .infinity }
            return hypot(p.x - c.at.x, p.y - c.at.y) / c.r
        }
        return controls.filter { $0.touch == nil }.min { distance($0) < distance($1) }.flatMap { distance($0) < 1.35 ? $0 : nil }
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        var hides = false
        for touch in touches {
            let p = touch.location(in: self)
            guard let c = find(p) else {
                owner.onMiss()
                continue
            }
            if c.kind == .hide {
                hides = true
                continue
            }
            c.touch = touch
            if c.kind == .touchpad {
                padPressed = touch.timestamp - padTouched < 0.3
                padTouched = touch.timestamp
            }
            if c.kind != .touchpad || padPressed { tick.impactOccurred() }
            move(c, p)
        }
        update()
        if hides { owner.onHide() }
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        for c in controls { if let touch = c.touch, touches.contains(touch) { move(c, touch.location(in: self)) } }
        update()
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { release(touches) }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { release(touches) }

    private func move(_ c: Control, _ p: CGPoint) {
        let reach = c.kind == .dpad ? c.r : c.r * 0.85
        c.finger = CGVector(dx: (p.x - c.at.x) / reach, dy: (p.y - c.at.y) / reach)
        let length = hypot(c.finger.dx, c.finger.dy)
        if length > 1, c.kind != .touchpad { c.finger = CGVector(dx: c.finger.dx / length, dy: c.finger.dy / length) }
    }

    private func release(_ touches: Set<UITouch>) {
        for c in controls {
            guard let touch = c.touch, touches.contains(touch) else { continue }
            c.touch = nil
            c.finger = .zero
            if c.kind == .touchpad { padPressed = false }
        }
        update()
    }

    private func update() {
        pad = Pad()
        for c in controls where c.touch != nil {
            let x = Float(c.finger.dx), y = Float(c.finger.dy)
            switch c.kind {
            case .button: pad.buttons |= c.button
            case .l2: pad.l2 = 1
            case .r2: pad.r2 = 1
            case .leftStick: pad.left = [x, y]
            case .rightStick: pad.right = [x, y]
            case .dpad:
                for d in ControlsView.directions where c.finger.dx * d.x + c.finger.dy * d.y > 0.38 { pad.buttons |= d.button }
            case .hide: break
            case .touchpad:
                pad.fingers[0] = [(x * 0.85 + 1) / 2, (y * 0.85 / 0.3 + 1) / 2]
                if padPressed { pad.buttons |= Pad.touchpad }
            }
        }
        setNeedsDisplay()
        owner.onChange(pad)
    }
}
