import AVFoundation
import SwiftUI

struct Game: View {
    @StateObject private var player: Player

    init(_ saved: Saved, _ onLeave: @escaping (String) -> Void) {
        _player = StateObject(wrappedValue: Player(saved, onLeave))
    }

    var body: some View {
        GeometryReader { g in
            // In the middle at the top, or below the touchpad while that's drawn there.
            let top = 12 + (player.showsControls ? TouchControls.unit(g.size) * 0.2 : 0)
            ZStack(alignment: .top) {
                Color.black.onTapGesture { player.touched() }
                if Trial.scene != nil { LinearGradient(colors: [.teal, .orange], startPoint: .top, endPoint: .bottom).allowsHitTesting(false) }
                Picture(layer: player.layer).allowsHitTesting(false)
                if player.showsControls {
                    TouchControls(onHide: { player.showControls(false) }, onMiss: { player.showPanel() }, onChange: { player.touch($0) })
                }
                if player.saved.meter == true {
                    Meter(reading: player.reading).padding(.leading, max(12, g.safeAreaInsets.leading))
                        .frame(maxWidth: .infinity, alignment: .leading).allowsHitTesting(false)
                }
                if player.showsPanel {
                    LinePanel(reading: player.reading, kbps: player.saved.kbps, always: Binding(
                        get: { player.saved.meter == true }, set: { player.showMeter($0) }),
                        choose: { player.change($0) }, end: { player.leave() }, rest: { player.rest() }).padding(.top, top)
                }
                if player.steps.shown { StepsView(steps: player.steps, again: { player.again() }, back: { player.leave() }) }
                if let words = player.badge { Badge(words: words).padding(.top, top).allowsHitTesting(false).transition(.opacity) }
            }.frame(maxWidth: .infinity, maxHeight: .infinity).ignoresSafeArea()
        }
        .background(Color.black).preferredColorScheme(.dark)
        .persistentSystemOverlays(.hidden).defersSystemGestures(on: .all).statusBarHidden()
        .onAppear { player.begin() }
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
