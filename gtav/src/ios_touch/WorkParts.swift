// V Metal: the pieces WorkView is made of. Each is a view that takes its own fingers and adds what
// they do to the pad.
import UIKit

/// One finger on something that counts as a press. A tap shorter than a frame of the game would go
/// unseen, so each press lasts a moment.
struct Press {
    static let shortest: CFTimeInterval = 0.08
    private(set) var touching = false
    private var since: CFTimeInterval = 0
    mutating func begin() { touching = true; since = CACurrentMediaTime() }
    mutating func end() { touching = false }
    var down: Bool { touching || CACurrentMediaTime() - since < Self.shortest }
}

class WorkPart: UIView {
    /// Adds what the fingers do. Called for every frame.
    func add(to state: inout PGPadState, elapsed: Double) {}
    /// The live values of the work going on.
    func follow(_ work: PGWork) {}
    fileprivate static let tick = UIImpactFeedbackGenerator(style: .light)

    override init(frame: CGRect) {
        super.init(frame: frame)
        backgroundColor = .clear
        isAccessibilityElement = true
        accessibilityTraits = .allowsDirectInteraction
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
}

/// A button with the game's own words on it; round, with the words below, for the main thing to do.
final class WordButton: WorkPart {
    enum Shape { case pill, round }
    private let shape: Shape
    private let press: (inout PGPadState) -> Void
    private let glyph = UIImageView()
    private let words = UILabel()
    private let ring = CAShapeLayer()
    private var finger = Press()
    /// Now is the moment to press.
    var lit = false { didSet { if lit != oldValue { words.text = lit ? litText : text; draw(); if lit { Self.tick.impactOccurred() } } } }
    private let text: String, litText: String

    init(_ shape: Shape, icon: String?, text: String, lit: String? = nil, press: @escaping (inout PGPadState) -> Void) {
        self.shape = shape
        self.text = text
        litText = lit ?? text
        self.press = press
        super.init(frame: .zero)
        accessibilityTraits = .button
        accessibilityLabel = text
        glyph.contentMode = .scaleAspectFit
        glyph.image = icon.flatMap(ControlStyle.image)
        words.text = text
        words.textAlignment = shape == .round ? .center : .natural
        words.font = .systemFont(ofSize: shape == .round ? 13 : 15, weight: .semibold)
        words.adjustsFontSizeToFitWidth = true
        words.minimumScaleFactor = 0.75
        words.layer.shadowOpacity = shape == .round ? 0.8 : 0
        words.layer.shadowRadius = 2
        words.layer.shadowOffset = .zero
        ring.fillColor = nil
        ring.lineWidth = 4
        ring.lineCap = .round
        ring.strokeColor = ControlStyle.accent.cgColor
        ring.strokeEnd = 0
        addSubview(glyph); addSubview(words); layer.addSublayer(ring)
        draw()
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    /// How wide a pill has to be for its words.
    var fitting: CGFloat {
        let text = words.text?.isEmpty == false ? words.intrinsicContentSize.width + 8 : 0
        return min(210, max(48, text + (glyph.image == nil ? 0 : 28) + 24))
    }
    /// 0...1 around a round button.
    func progress(_ value: CGFloat) {
        CATransaction.begin(); CATransaction.setDisableActions(true)
        ring.strokeEnd = max(0, min(1, value))
        CATransaction.commit()
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        switch shape {
        case .round:
            layer.cornerRadius = bounds.width / 2
            glyph.bounds.size = CGSize(width: bounds.width * 0.52, height: bounds.width * 0.52)
            glyph.center = CGPoint(x: bounds.midX, y: bounds.midY)
            words.frame = CGRect(x: -20, y: bounds.maxY + 2, width: bounds.width + 40, height: 18)
            ring.path = UIBezierPath(arcCenter: CGPoint(x: bounds.midX, y: bounds.midY), radius: bounds.width / 2 + 5,
                                     startAngle: -.pi / 2, endAngle: 1.5 * .pi, clockwise: true).cgPath
        case .pill:
            layer.cornerRadius = bounds.height / 2
            let pictured = glyph.image != nil
            glyph.frame = CGRect(x: 12, y: (bounds.height - 24) / 2, width: pictured ? 24 : 0, height: 24)
            let left = pictured ? glyph.frame.maxX + 8 : 14
            words.frame = CGRect(x: left, y: 0, width: bounds.width - left - 12, height: bounds.height)
            if words.text?.isEmpty != false { glyph.center.x = bounds.midX }
        }
    }
    private func draw() {
        let on = finger.touching
        backgroundColor = on ? UIColor.white.withAlphaComponent(0.88) : lit ? ControlStyle.accent.withAlphaComponent(0.75)
            : UIColor.black.withAlphaComponent(UIAccessibility.isReduceTransparencyEnabled ? 0.8 : 0.48)
        layer.borderWidth = lit && !on ? 2 : 1
        layer.borderColor = UIColor.white.withAlphaComponent(on || lit ? 0.9 : 0.3).cgColor
        glyph.tintColor = on ? .black : .white
        words.textColor = on && shape == .pill ? .black : .white
    }
    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool { bounds.insetBy(dx: -5, dy: -5).contains(point) }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) { finger.begin(); Self.tick.impactOccurred(intensity: 0.6); draw() }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { finger.end(); draw() }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { finger.end(); draw() }
    override func accessibilityActivate() -> Bool { finger.begin(); finger.end(); return true }
    override func add(to state: inout PGPadState, elapsed: Double) { if finger.down { press(&state) } }
}

/// Four arrows under one thumb, which may slide between them. Always one direction, never a slant.
final class ArrowPad: WorkPart {
    private let press: (inout PGPadState, CGVector) -> Void
    private let arrows: [(view: UIImageView, way: CGVector)]
    private var finger = Press()
    private var way = CGVector.zero

    /// The d-pad's own buttons.
    static func buttons() -> ArrowPad {
        ArrowPad { state, way in
            state.padButtons.insert(way.dx > 0 ? .right : way.dx < 0 ? .left : way.dy > 0 ? .up : .down)
        }
    }
    /// The left stick, straight along one axis.
    static func leftStick(_ push: Float) -> ArrowPad {
        ArrowPad { state, way in state.leftX = push * Float(way.dx); state.leftY = push * Float(way.dy) }
    }
    private init(_ press: @escaping (inout PGPadState, CGVector) -> Void) {
        self.press = press
        arrows = [("up", CGVector(dx: 0, dy: 1)), ("down", CGVector(dx: 0, dy: -1)), ("left", CGVector(dx: -1, dy: 0)), ("right", CGVector(dx: 1, dy: 0))]
            .map { (UIImageView(image: ControlStyle.image($0.0)), $0.1) }
        super.init(frame: .zero)
        accessibilityLabel = AppLanguage.choose("Arrows")
        backgroundColor = UIColor.black.withAlphaComponent(0.3)
        layer.borderWidth = 1
        layer.borderColor = UIColor.white.withAlphaComponent(0.28).cgColor
        for (view, _) in arrows { view.contentMode = .scaleAspectFit; addSubview(view) }
        draw()
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func layoutSubviews() {
        super.layoutSubviews()
        layer.cornerRadius = bounds.width / 2
        for (view, way) in arrows {
            view.bounds.size = CGSize(width: bounds.width * 0.2, height: bounds.width * 0.2)
            view.center = CGPoint(x: bounds.midX + way.dx * bounds.width * 0.32, y: bounds.midY - way.dy * bounds.width * 0.32)
        }
    }
    private func draw() { for (view, w) in arrows { view.tintColor = finger.touching && w == way ? ControlStyle.accent : .white } }
    private func take(_ touch: UITouch?) {
        guard let p = touch?.location(in: self) else { return }
        let d = CGVector(dx: p.x - bounds.midX, dy: bounds.midY - p.y)
        guard hypot(d.dx, d.dy) > bounds.width * 0.08 else { return }
        let next = abs(d.dx) > abs(d.dy) ? CGVector(dx: d.dx > 0 ? 1 : -1, dy: 0) : CGVector(dx: 0, dy: d.dy > 0 ? 1 : -1)
        if next != way || !finger.touching { way = next; finger.begin(); Self.tick.impactOccurred(intensity: 0.6) }
        draw()
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) { take(touches.first) }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) { take(touches.first) }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { finger.end(); draw() }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { finger.end(); draw() }
    override func add(to state: inout PGPadState, elapsed: Double) { if finger.down { press(&state, way) } }
}

/// A stick wherever the thumb lands in this part of the screen.
final class StickZone: WorkPart {
    enum Side { case left, right }
    private let side: Side
    private let gain: Float
    private let stick = FloatingStick()
    /// Shows where the stick is before a finger is down, because the game asks for it.
    var asked = false { didSet { setNeedsLayout() } }
    /// Where in its part of the screen, 0...1.
    var spot = CGPoint(x: 0.5, y: 0.5) { didSet { setNeedsLayout() } }

    init(_ side: Side, gain: Float = 1) {
        self.side = side
        self.gain = gain
        super.init(frame: .zero)
        accessibilityLabel = side == .left ? AppLanguage.choose("Left stick") : AppLanguage.choose("Right stick")
        addSubview(stick)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func layoutSubviews() {
        super.layoutSubviews()
        stick.frame = bounds
        stick.idleOrigin = asked ? CGPoint(x: bounds.minX + bounds.width * spot.x, y: bounds.minY + bounds.height * spot.y) : nil
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) { if let t = touches.first { stick.begin(at: t.location(in: self)) } }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) { if let t = touches.first { stick.move(to: t.location(in: self)) } }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { stick.end() }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { stick.end() }
    override func add(to state: inout PGPadState, elapsed: Double) {
        let x = Float(stick.value.x) * gain, y = Float(stick.value.y) * gain
        guard x != 0 || y != 0 else { return }
        if side == .left { state.leftX = x; state.leftY = y } else { state.rightX = x; state.rightY = y }
    }
}

/// A computer's pointer: it goes as far as the finger does, a tap presses, two fingers scroll.
final class PointerZone: WorkPart {
    private var owed = CGPoint.zero, scroll = CGPoint.zero
    private var fingers = Set<UITouch>()
    private var travelled: CGFloat = 0
    private var began: CFTimeInterval = 0
    private var tap = Press()
    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        accessibilityLabel = AppLanguage.choose("Pointer")
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        if fingers.isEmpty { travelled = 0; began = CACurrentMediaTime() } else { travelled = 1000; owed = .zero }
        fingers.formUnion(touches)
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let t = touches.first else { return }
        let a = t.previousLocation(in: self), b = t.location(in: self), d = CGPoint(x: b.x - a.x, y: b.y - a.y)
        travelled += hypot(d.x, d.y)
        if fingers.count > 1 { scroll.x += d.x; scroll.y += d.y }
        else if travelled > 6 { owed.x += d.x; owed.y += d.y }
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        if fingers.count == 1, travelled <= 6, CACurrentMediaTime() - began < 0.35 { tap.begin(); tap.end(); Self.tick.impactOccurred(intensity: 0.6) }
        fingers.subtract(touches)
    }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { fingers.subtract(touches); owed = .zero }
    /// Pays off finger travel as stick time: full stick crosses the screen in about 1.3 seconds.
    private func pay(_ debt: inout CGPoint, _ elapsed: Double) -> (Float, Float) {
        let step = max(1, bounds.width / 1.3 * CGFloat(elapsed))
        let length = hypot(debt.x, debt.y)
        guard length > step * 0.2 else { return (0, 0) }  // less than that is lost in the stick's dead zone
        let push = min(1, length / step), x = debt.x / length * push, y = debt.y / length * push
        debt.x -= x * step; debt.y -= y * step
        return (Float(x), Float(-y))
    }
    override func add(to state: inout PGPadState, elapsed: Double) {
        let (x, y) = pay(&owed, elapsed), (sx, sy) = pay(&scroll, elapsed)
        if x != 0 || y != 0 { state.leftX = x; state.leftY = y }
        if sx != 0 || sy != 0 { state.rightX = -sx; state.rightY = -sy }
        if tap.down { state.padButtons.insert(.a) }
    }
}

/// A pressure from 0 to 1 that stays where the finger rests; let go, it is 0.
final class PressureSlider: WorkPart {
    private let output: (inout PGPadState, Float) -> Void
    private let track = UIView(), fill = UIView(), zone = UIView()
    private let glyph = UIImageView(), words = UILabel()
    private var value: CGFloat = 0
    /// Where the pressure is right (0...1, bottom up), and how hot it gets.
    var good: ClosedRange<CGFloat>? { didSet { if good != oldValue { setNeedsLayout() } } }
    var heat: CGFloat = 0 { didSet { if heat != oldValue { draw() } } }

    init(icon: String, text: String, output: @escaping (inout PGPadState, Float) -> Void) {
        self.output = output
        super.init(frame: .zero)
        accessibilityLabel = text
        track.backgroundColor = UIColor.black.withAlphaComponent(0.45)
        track.layer.borderWidth = 1
        track.layer.borderColor = UIColor.white.withAlphaComponent(0.3).cgColor
        track.clipsToBounds = true
        zone.backgroundColor = UIColor.white.withAlphaComponent(0.28)
        zone.layer.borderWidth = 1.5
        zone.layer.borderColor = UIColor.white.withAlphaComponent(0.8).cgColor
        glyph.image = ControlStyle.image(icon)
        glyph.tintColor = .white
        glyph.contentMode = .scaleAspectFit
        words.text = text
        words.textColor = .white
        words.textAlignment = .center
        words.font = .systemFont(ofSize: 14, weight: .semibold)
        addSubview(track); track.addSubview(fill); track.addSubview(zone); addSubview(glyph); addSubview(words)
        for view in subviews { view.isUserInteractionEnabled = false }
        draw()
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func layoutSubviews() {
        super.layoutSubviews()
        track.frame = CGRect(x: 0, y: 22, width: bounds.width, height: bounds.height - 22)
        track.layer.cornerRadius = 22
        words.frame = CGRect(x: -20, y: 0, width: bounds.width + 40, height: 18)
        glyph.frame = CGRect(x: bounds.midX - 18, y: bounds.maxY - 50, width: 36, height: 36)
        let h = track.bounds.height
        fill.frame = CGRect(x: 0, y: h * (1 - value), width: bounds.width, height: h * value)
        zone.isHidden = good == nil
        if let good { zone.frame = CGRect(x: 0, y: h * (1 - good.upperBound), width: bounds.width, height: max(4, h * (good.upperBound - good.lowerBound))) }
    }
    private func draw() {
        let right = good.map { $0.contains(value) } ?? false
        fill.backgroundColor = heat > 0.75 ? .systemRed : heat > 0.45 ? .systemOrange : right ? .systemGreen : ControlStyle.accent
        fill.alpha = 0.8
    }
    private func take(_ touch: UITouch?) {
        guard let p = touch?.location(in: self) else { return }
        // The bottom and top eighths are 0 and 1: both ends are easy to hold.
        let raw = 1 - (p.y - track.frame.minY) / max(1, track.frame.height)
        value = max(0, min(1, (raw - 0.08) / 0.84))
        setNeedsLayout(); draw()
    }
    private func letGo() { value = 0; setNeedsLayout(); draw() }
    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool { bounds.insetBy(dx: -24, dy: -10).contains(point) }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) { take(touches.first); Self.tick.impactOccurred(intensity: 0.5) }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) { take(touches.first) }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { letGo() }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { letGo() }
    override func add(to state: inout PGPadState, elapsed: Double) { if value > 0 { output(&state, Float(value)) } }
}

/// A golf club: pull down, flick up. It runs straight unless the finger clearly goes aside.
final class SwingPad: WorkPart {
    private let glyph = UIImageView(image: ControlStyle.image("golf_club")), knob = UIView(), words = UILabel()
    private var origin = CGPoint.zero, at = CGPoint.zero
    private var touching = false
    private var last: (x: Float, y: Float) = (0, 0)
    private var ended: CFTimeInterval = 0
    private let reach: CGFloat = 70
    init(text: String) {
        super.init(frame: .zero)
        accessibilityLabel = text
        backgroundColor = UIColor.black.withAlphaComponent(0.35)
        layer.cornerRadius = 28
        layer.borderWidth = 1
        layer.borderColor = UIColor.white.withAlphaComponent(0.3).cgColor
        glyph.tintColor = UIColor.white.withAlphaComponent(0.85)
        glyph.contentMode = .scaleAspectFit
        words.text = text
        words.numberOfLines = 0
        words.textColor = .white
        words.textAlignment = .center
        words.font = .systemFont(ofSize: 13, weight: .semibold)
        knob.backgroundColor = ControlStyle.accent.withAlphaComponent(0.9)
        knob.isHidden = true
        addSubview(glyph); addSubview(words); addSubview(knob)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func layoutSubviews() {
        super.layoutSubviews()
        glyph.frame = CGRect(x: bounds.midX - 26, y: bounds.height * 0.3 - 26, width: 52, height: 52)
        words.frame = CGRect(x: 8, y: bounds.height * 0.3 + 34, width: bounds.width - 16, height: 40)
        knob.bounds.size = CGSize(width: 44, height: 44)
        knob.layer.cornerRadius = 22
        knob.center = at
    }
    private var push: (x: Float, y: Float) {
        let x = (at.x - origin.x) / reach, y = (origin.y - at.y) / reach
        return (abs(x) < 0.25 ? 0 : Float(max(-1, min(1, x))), Float(max(-1, min(1, y))))
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let t = touches.first else { return }
        origin = t.location(in: self); at = origin; touching = true; knob.isHidden = false; setNeedsLayout()
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let t = touches.first else { return }
        at = t.location(in: self); last = push; setNeedsLayout()
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { touching = false; ended = CACurrentMediaTime(); knob.isHidden = true }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { touching = false; last = (0, 0); knob.isHidden = true }
    override func add(to state: inout PGPadState, elapsed: Double) {
        // A flick ends with the finger in the air: the push forward lasts until the game has seen it.
        guard touching || (last.y > 0.5 && CACurrentMediaTime() - ended < 0.15) else { last = (0, 0); return }
        let now: (x: Float, y: Float) = touching ? push : (last.x, 1)
        state.leftX = now.x; state.leftY = now.y
    }
}

/// Every touch anywhere here is one press of A, with as many fingers as there are.
final class TapZone: WorkPart {
    private let words = UILabel(), glyph: UIImageView
    private var waiting = 0
    private var phase: Double = 0  // through one press: down, then up
    private let down = 0.05, whole = 0.09
    init(icon: String, text: String) {
        glyph = UIImageView(image: ControlStyle.image(icon))
        super.init(frame: .zero)
        isMultipleTouchEnabled = true
        accessibilityLabel = text
        backgroundColor = UIColor.black.withAlphaComponent(0.25)
        layer.cornerRadius = 28
        layer.borderWidth = 1
        layer.borderColor = UIColor.white.withAlphaComponent(0.3).cgColor
        glyph.tintColor = .white
        glyph.contentMode = .scaleAspectFit
        words.text = text
        words.textColor = .white
        words.textAlignment = .center
        words.font = .systemFont(ofSize: 16, weight: .semibold)
        addSubview(glyph); addSubview(words)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func layoutSubviews() {
        super.layoutSubviews()
        glyph.frame = CGRect(x: bounds.midX - 28, y: bounds.midY - 44, width: 56, height: 56)
        words.frame = CGRect(x: 10, y: bounds.midY + 18, width: bounds.width - 20, height: 24)
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        waiting = min(3, waiting + touches.count)
        Self.tick.impactOccurred(intensity: 0.5)
    }
    override func add(to state: inout PGPadState, elapsed: Double) {
        if phase <= 0 {
            guard waiting > 0 else { return }
            waiting -= 1; phase = whole
        }
        if phase > whole - down { state.padButtons.insert(.a) }
        phase -= elapsed
    }
}

/// A swipe anywhere is one press of the d-pad that way, at once: the finger need not lift between two.
final class SwipeZone: WorkPart {
    private var from = CGPoint.zero
    private var way = PadButtons()
    private var press = Press()
    override init(frame: CGRect) { super.init(frame: frame); accessibilityLabel = AppLanguage.choose("Swipe to steer") }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) { if let t = touches.first { from = t.location(in: self) } }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let p = touches.first?.location(in: self) else { return }
        let d = CGPoint(x: p.x - from.x, y: p.y - from.y)
        guard max(abs(d.x), abs(d.y)) > 22 else { return }
        way = abs(d.x) > abs(d.y) ? (d.x > 0 ? .right : .left) : (d.y > 0 ? .down : .up)
        from = p
        press.begin(); press.end()
        Self.tick.impactOccurred(intensity: 0.6)
    }
    override func add(to state: inout PGPadState, elapsed: Double) { if press.down { state.padButtons.insert(way) } }
}

/// The left stick from side to side, as wide as the screen: what counts is that it moves in every frame.
final class StripZone: WorkPart {
    private let knob = UIView(), line = UIView(), balance = UIView()
    private var x: CGFloat?
    private var lean: CGFloat = 0
    override init(frame: CGRect) {
        super.init(frame: frame)
        accessibilityLabel = AppLanguage.choose("Rub left and right")
        backgroundColor = UIColor.black.withAlphaComponent(0.35)
        layer.borderWidth = 1
        layer.borderColor = UIColor.white.withAlphaComponent(0.3).cgColor
        line.backgroundColor = UIColor.white.withAlphaComponent(0.35)
        balance.backgroundColor = ControlStyle.accent
        knob.backgroundColor = UIColor.white.withAlphaComponent(0.85)
        for view in [line, balance, knob] { view.isUserInteractionEnabled = false; addSubview(view) }
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func follow(_ work: PGWork) { lean = CGFloat(max(-1, min(1, work.value.0))); setNeedsLayout() }
    override func layoutSubviews() {
        super.layoutSubviews()
        layer.cornerRadius = bounds.height / 2
        line.frame = CGRect(x: 40, y: bounds.midY - 1.5, width: bounds.width - 80, height: 3)
        balance.frame = CGRect(x: bounds.midX + lean * (bounds.width / 2 - 40) - 3, y: 8, width: 6, height: bounds.height - 16)
        balance.layer.cornerRadius = 3
        knob.bounds.size = CGSize(width: 64, height: 64)
        knob.layer.cornerRadius = 32
        knob.center = CGPoint(x: x ?? bounds.midX, y: bounds.midY)
        knob.alpha = x == nil ? 0.5 : 1
    }
    private func take(_ touch: UITouch?) { x = touch.map { max(0, min(bounds.width, $0.location(in: self).x)) }; setNeedsLayout() }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) { take(touches.first) }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) { take(touches.first) }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { take(nil) }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { take(nil) }
    override func add(to state: inout PGPadState, elapsed: Double) {
        guard let x else { return }
        state.leftX = Float(max(-1, min(1, (x - bounds.midX) / (bounds.width / 2 - 40))))
    }
}

/// A camera's picture: a drag turns it, two fingers zoom.
final class CameraZone: WorkPart {
    private var fingers = Set<UITouch>()
    private var turn = CGPoint.zero, zoom: CGFloat = 0
    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        accessibilityLabel = AppLanguage.choose("Drag to turn, pinch to zoom")
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    private func spread(_ previous: Bool) -> CGFloat {
        let p = fingers.map { previous ? $0.previousLocation(in: self) : $0.location(in: self) }
        return p.count < 2 ? 0 : hypot(p[0].x - p[1].x, p[0].y - p[1].y)
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) { fingers.formUnion(touches) }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        if fingers.count > 1 { zoom += spread(false) - spread(true); return }
        guard let t = touches.first else { return }
        let a = t.previousLocation(in: self), b = t.location(in: self)
        turn.x += b.x - a.x; turn.y += b.y - a.y
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { fingers.subtract(touches) }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { fingers.subtract(touches) }
    override func add(to state: inout PGPadState, elapsed: Double) {
        let full = 400 * CGFloat(max(elapsed, 0.001))  // points in this frame for the whole stick
        func give(_ v: CGFloat) -> Float { Float(max(-1, min(1, v / full))) }
        if turn != .zero { state.rightX = give(-turn.x); state.rightY = give(turn.y) }
        if zoom != 0 { state.leftY = give(zoom) }
        turn = .zero; zoom = 0
    }
}
