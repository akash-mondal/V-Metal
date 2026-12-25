// V Metal: what the game asks the player to do now, as controls.
//
// A pad always has every button, and the game names the ones that do something: in the list along
// the bottom of a menu, in a help message ("Press (>) to begin drilling."), and by what is going on.
// This view shows a button for each thing named, with the game's own words on it, and a shape of its
// own for work that is not a matter of buttons: two pressures for the vault drill, a pull and a flick
// for a golf club. It lies over the play controls (TouchControlsView), which step aside for it.
import UIKit

final class WorkView: UIView {
    struct Prompt: Equatable {
        var icon: Int32, icon2: Int32
        var text: String
    }
    /// What there is to show; the view is laid out anew when it changes.
    struct Moment: Equatable {
        var list: [Prompt] = []   // the game's button list
        var help: [Prompt] = []   // named by the help message or prompt on screen
        var work: Int32 = 0, step: Int32 = 0
        var item: Int32 = 0       // race: what is held; lobby: what A does (1 join the team, 2 ready)
        var menu = false          // the pause menu, or a job's lobby
        var waiting = false       // the player has no control: the buttons are all there is to do
        var passenger = false
        var covered: UInt32 = 0   // buttons the play controls have
    }

    /// The play controls have nothing to do now.
    private(set) var takesOver = false
    /// Buttons with words here, which the play controls need not show as well.
    private(set) var worded: PadButtons = []

    private var moment = Moment()
    private var parts: [(key: String, view: WorkPart)] = []
    private var built = CGSize.zero

    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        backgroundColor = .clear
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    /// Fingers that land on nothing here go to the controls below.
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        let hit = super.hitTest(point, with: event)
        return hit === self ? nil : hit
    }

    func update(_ next: Moment, work: PGWork) {
        if next != moment || built != bounds.size {
            moment = next
            built = bounds.size
            arrange()
        }
        for (_, part) in parts { part.follow(work) }
        follow(work)
    }
    func padState(elapsed: Double) -> PGPadState {
        var state = PGPadState()
        for (_, part) in parts { part.add(to: &state, elapsed: elapsed) }
        return state
    }

    // MARK: The game's buttons

    /// The game's numbers for the pictures of its buttons.
    private enum Pad {
        case button(PadButtons, String)   // and its glyph
        case leftStick, rightStick, arrows
        init?(_ icon: Int32) {
            switch icon {
            case 4: self = .button(.up, "up")
            case 5: self = .button(.down, "down")
            case 6: self = .button(.left, "left")
            case 7: self = .button(.right, "interact")
            case 8...11, 45...47: self = .arrows
            case 16: self = .button(.l3, "script_ls")
            case 25: self = .button(.r3, "script_rs")
            case 12...15, 17...20: self = .leftStick
            case 21...24, 26...29: self = .rightStick
            case 30: self = .button(.a, "script_a")
            case 31: self = .button(.b, "script_b")
            case 32: self = .button(.x, "script_x")
            case 33: self = .button(.y, "script_y")
            case 34: self = .button(.l1, "script_lb")
            case 35: self = .button(.l2, "script_lt")
            case 36: self = .button(.r1, "script_rb")
            case 37: self = .button(.r2, "script_rt")
            case 38: self = .button(.start, "pause")
            case 39: self = .button(.select, "camera")
            default: return nil
            }
        }
    }
    /// The pad's button for one of the game's pictures.
    static func button(for icon: Int32) -> PadButtons? {
        if case .button(let button, _) = Pad(icon) { return button }
        return nil
    }
    private struct Named { var button: PadButtons, glyph: String, text: String }

    /// The buttons that are named now, the one for the thumb first.
    private var named: [Named] {
        var all: [Named] = []
        func add(_ button: PadButtons, _ glyph: String, _ text: String) {
            if let i = all.firstIndex(where: { $0.button == button }) { if all[i].text.isEmpty { all[i].text = text } }
            else { all.append(Named(button: button, glyph: glyph, text: text)) }
        }
        for prompt in moment.list + moment.help {
            for icon in [prompt.icon, prompt.icon2] {
                switch Pad(icon) {
                case .button(let button, let glyph): add(button, Int(prompt.icon2) == PGPictureMask ? "mask" : glyph, prompt.text)
                // Some lists draw a stick for its click; the scripts read the click then.
                case .leftStick where icon == 17 && Self.clickRead(left: true): add(.l3, "script_ls", prompt.text)
                case .rightStick where icon == 26 && Self.clickRead(left: false): add(.r3, "script_rs", prompt.text)
                default: break
                }
            }
        }
        let order: [PadButtons] = [.a, .b, .x, .y, .right, .left, .up, .down, .r1, .l1, .r2, .l2, .select, .start, .l3, .r3]
        return all.sorted { order.firstIndex(of: $0.button)! < order.firstIndex(of: $1.button)! }
    }
    private static func clickRead(left: Bool) -> Bool {
        (left ? [209, 230] : [210, 231]).contains { PGInputReadWithin(Int32($0), 1000) != 0 }
    }
    private func asks(_ what: (Pad) -> Bool) -> Bool {
        (moment.list + moment.help).contains { [$0.icon, $0.icon2].contains { Pad($0).map(what) ?? false } }
    }
    private func words(_ button: PadButtons, _ otherwise: String) -> String {
        named.first { $0.button == button && !$0.text.isEmpty }?.text ?? AppLanguage.choose(otherwise)
    }

    // MARK: Arranging

    private var placed: [(key: String, view: WorkPart, frame: CGRect)] = []
    private var used: PadButtons = []
    private var safe: CGRect { bounds.inset(by: safeAreaInsets) }
    private var scale: CGFloat { max(0.8, min(1.25, min(safe.width / 832, safe.height / 407))) * CGFloat(GameSettings.shared.controlScale) }

    /// A part that was there before stays, with the finger on it.
    private func put<Part: WorkPart>(_ key: String, _ frame: CGRect, _ make: () -> Part) -> Part {
        let part = parts.first { $0.key == key }?.view as? Part ?? make()
        placed.append((key, part, frame))
        return part
    }
    private func at(_ fx: CGFloat, _ fy: CGFloat, _ width: CGFloat, _ height: CGFloat? = nil) -> CGRect {
        let size = CGSize(width: width * scale, height: (height ?? width) * scale)
        return CGRect(x: safe.minX + fx * safe.width - size.width / 2, y: safe.minY + fy * safe.height - size.height / 2, width: size.width, height: size.height)
    }
    /// A round button for the main thing to do.
    @discardableResult
    private func round(_ button: PadButtons, _ icon: String?, _ otherwise: String, _ fx: CGFloat, _ fy: CGFloat, _ size: CGFloat) -> WordButton {
        used.insert(button)
        let text = words(button, otherwise)
        return put("round \(button.rawValue) \(icon ?? "") \(text)", at(fx, fy, size)) { WordButton(.round, icon: icon, text: text) { $0.hold(button) } }
    }
    /// Where the play controls put something of that place and size for the right thumb.
    private func thumb(_ fx: CGFloat, _ fy: CGFloat, _ size: CGFloat) -> CGRect {
        let area = TouchControlsView.thumbArea(safe, phone: traitCollection.userInterfaceIdiom == .phone)
        let centre = TouchControlsView.thumbPoint(fx, fy, in: area), side = max(44, size * scale)
        return CGRect(x: centre.x - side / 2, y: centre.y - side / 2, width: side, height: side)
    }
    private func arrows(_ fx: CGFloat = 0.13, _ fy: CGFloat = 0.72, _ size: CGFloat = 168) {
        used.formUnion([.up, .down, .left, .right])
        _ = put("arrows", at(fx, fy, size)) { ArrowPad.buttons() }
    }
    private func half(_ side: StickZone.Side) -> CGRect {
        CGRect(x: side == .left ? bounds.minX : bounds.midX, y: safe.minY + safe.height * 0.16, width: bounds.width / 2, height: bounds.maxY - safe.minY - safe.height * 0.16)
    }
    @discardableResult
    private func stick(_ side: StickZone.Side, gain: Float = 1, spot: CGPoint = CGPoint(x: 0.5, y: 0.5)) -> StickZone {
        let zone = put("stick \(side) \(gain)", half(side)) { StickZone(side, gain: gain) }
        zone.spot = spot
        return zone
    }

    /// Everything named that has no control yet, as a line of words: right to left from `corner`, then
    /// on to the next line above it (or below it).
    private func rest(from corner: CGPoint, width: CGFloat, up: Bool, besides: PadButtons = []) {
        var x = corner.x, line = 0
        let height = max(40, 44 * scale), gap = 8 * scale
        for one in named where !used.contains(one.button) && !besides.contains(one.button) {
            let key = "words \(one.button.rawValue) \(one.text)"
            let pill = parts.first { $0.key == key }?.view as? WordButton
                ?? WordButton(.pill, icon: one.glyph, text: one.text) { $0.hold(one.button) }
            let w = pill.fitting * max(1, scale)
            if x - w < corner.x - width, x < corner.x { x = corner.x; line += 1 }
            let y = up ? corner.y - height - CGFloat(line) * (height + gap) : corner.y + CGFloat(line) * (height + gap)
            placed.append((key, pill, CGRect(x: x - w, y: y, width: w, height: height)))
            x -= w + gap
            used.insert(one.button)
        }
    }
    /// The line of words under the top bar.
    private func restOnTop() { rest(from: CGPoint(x: safe.minX + safe.width * 0.82, y: safe.minY + safe.height * 0.17), width: safe.width * 0.64, up: false) }

    private func arrange() {
        placed = []
        used = []
        takesOver = !moment.menu
        switch Int(moment.work) {
        case _ where moment.menu: menu()
        case PGWorkDrill: drill()
        case PGWorkCursor: pointer()
        case PGWorkGrid: arrows(); round(.a, "accept", "Pick", 0.9, 0.7, 84); restOnTop()
        case PGWorkStop: round(.a, "pin", "Now", 0.87, 0.68, 128); restOnTop()
        case PGWorkSwipe: round(.a, "keycard", "Swipe the card", 0.87, 0.68, 128); restOnTop()
        case PGWorkSteer: steer()
        case PGWorkDial: dial()
        case PGWorkTap: tap("Tap as fast as you can", "cash")
        case PGWorkRespawn: tap("Tap to get back sooner")
        case PGWorkCameras: cameras()
        case PGWorkGolf: golf()
        case PGWorkTennis: tennis()
        case PGWorkDarts: darts()
        case PGWorkArms: arms()
        case PGWorkParachute: parachute()
        case PGWorkRace where !moment.waiting: race()
        default: moment.waiting && !named.isEmpty ? screen() : asked()
        }
        show()
    }

    /// A screen of the game that waits for its buttons: a board, a result, a vote, somebody to watch.
    private func screen() {
        // Boards ask for both sticks (zoom, look around): beside the arrows and above the words.
        stick(.left, spot: CGPoint(x: 0.76, y: 0.36)).asked = asks { if case .leftStick = $0 { return true }; return false }
        stick(.right, spot: CGPoint(x: 0.5, y: 0.3)).asked = asks { if case .rightStick = $0 { return true }; return false }
        arrows(); used = []
        rest(from: CGPoint(x: safe.maxX - 14, y: safe.maxY - 14), width: safe.width * 0.62, up: true,
             besides: named.filter { $0.text.isEmpty && [.up, .down, .left, .right].contains($0.button) }.reduce(into: PadButtons()) { $0.insert($1.button) })
    }
    /// The pause menu and lobbies have arrows, A, B, LB and RB of their own. Before a job A and B say what they
    /// do, and LB and RB as well where they do something: the screens look alike, and A may pay, join or start.
    private func menu() {
        var own: PadButtons = [.a, .b, .l1, .r1, .up, .down, .left, .right, .start]
        if Int(moment.work) == PGWorkLobby {
            own = [.a, .b, .up, .down, .left, .right, .start]
            func big(_ button: PadButtons, _ icon: String, _ text: String?, _ frame: CGRect) {
                guard let text, !text.isEmpty else { return }
                used.insert(button)
                _ = put("menu \(button.rawValue) \(icon) \(text)", frame) { WordButton(.round, icon: icon, text: text) { $0.hold(button) } }
            }
            let says = { (button: PadButtons) in self.named.first { $0.button == button }?.text }
            switch moment.item {   // the list only says "Select"
            case 1: big(.a, "join_team", AppLanguage.choose("Join team"), thumb(0.905, 0.70, 68))
            case 2: big(.a, "accept", AppLanguage.choose("Ready"), thumb(0.905, 0.70, 68))
            default: big(.a, "accept", says(.a), thumb(0.905, 0.70, 68))
            }
            big(.b, "back", says(.b), thumb(0.765, 0.84, 56))
        }
        rest(from: CGPoint(x: safe.minX + safe.width * 0.70, y: safe.maxY - 6), width: safe.width * 0.46, up: true,
             besides: own)
    }
    /// In play: only what the controls on screen do not have.
    private func asked() {
        takesOver = false
        rest(from: CGPoint(x: safe.minX + safe.width * 0.66, y: safe.minY + safe.height * 0.26), width: safe.width * 0.36, up: false,
             besides: PadButtons(rawValue: moment.covered))
    }

    // MARK: Work

    private weak var push: PressureSlider?
    private weak var power: PressureSlider?
    private weak var depth: DepthBar?
    private weak var moments: WordButton?   // lights up at the right moment
    private var dials: [WordButton] = []

    private func drill() {
        let size = CGSize(width: 92 * scale, height: safe.height * 0.72)
        let y = safe.maxY - size.height - 10
        push = put("push", CGRect(x: safe.minX + 34, y: y, width: size.width, height: size.height)) {
            PressureSlider(icon: "drill", text: AppLanguage.choose("Push")) { $0.leftY = $1 * 0.82 }   // the drill is all the way in there
        }
        power = put("power", CGRect(x: safe.maxX - 34 - size.width, y: y, width: size.width, height: size.height)) {
            PressureSlider(icon: "boost", text: AppLanguage.choose("Power")) { $0.rightTrigger = $1 }
        }
        depth = put("depth", CGRect(x: safe.midX - 130 * scale, y: safe.minY + safe.height * 0.17, width: 260 * scale, height: 14)) { DepthBar() }
        rest(from: CGPoint(x: safe.maxX - 34 - size.width - 40, y: safe.maxY - 12), width: safe.width * 0.5, up: true)
    }
    private func pointer() {
        _ = put("pointer", bounds) { PointerZone() }
        round(.a, "accept", "Open", 0.92, 0.66, 74)
        round(.b, "back", "Back", 0.82, 0.86, 60)
        restOnTop()
    }
    private func steer() {
        _ = put("swipe", bounds) { SwipeZone() }
        arrows()
        if !named.isEmpty { round(.a, "accept", "Start", 0.9, 0.7, 84) }
        restOnTop()
    }
    private func dial() {
        func side(_ icon: String, _ text: String, _ x: CGFloat, _ way: Float) -> WordButton {
            put("dial \(icon)", at(x, 0.66, 128)) { WordButton(.round, icon: icon, text: AppLanguage.choose(text), lit: AppLanguage.choose("Let go")) { $0.leftX = way } }
        }
        dials = [side("dial_left", "Turn left", 0.13, -1), side("dial_right", "Turn right", 0.87, 1)]
        restOnTop()
    }
    private func tap(_ text: String, _ icon: String = "tap") {
        used.insert(.a)
        _ = put("tap", CGRect(x: safe.minX + 14, y: safe.minY + safe.height * 0.42, width: safe.width - 28, height: safe.height * 0.56)) { TapZone(icon: icon, text: AppLanguage.choose(text)) }
        restOnTop()
    }
    private func cameras() {
        _ = put("camera", bounds) { CameraZone() }
        round(.left, "left", "Previous", 0.08, 0.7, 72)
        round(.right, "right", "Next", 0.92, 0.7, 72)
        restOnTop()
    }
    private func golf() {
        let flying = moment.step == 5
        stick(.right, gain: 0.7).asked = !flying
        if flying {
            stick(.left).asked = true
            round(.a, "golf", "Spin", 0.9, 0.7, 84)
        } else {
            _ = put("swing", CGRect(x: safe.minX + 24, y: safe.minY + safe.height * 0.24, width: 170 * scale, height: safe.height * 0.74)) {
                SwingPad(text: AppLanguage.choose("Pull down, flick up"))
            }
            round(.up, "up", "Club", 0.29, 0.56, 52)
            round(.down, "down", "Club", 0.29, 0.82, 52)
        }
        restOnTop()
    }
    private func tennis() {
        stick(.left).asked = true
        if moment.step == 1 {
            moments = round(.a, "tennis", "Serve", 0.88, 0.66, 118)
        } else {
            round(.a, "script_a", "Flat", 0.86, 0.86, 66)
            round(.b, "script_b", "Topspin", 0.95, 0.62, 66)
            round(.x, "script_x", "Slice", 0.77, 0.62, 66)
            round(.y, "script_y", "Lob", 0.86, 0.38, 66)
        }
        restOnTop()
    }
    private func darts() {
        used.formUnion([.up, .down, .left, .right])
        // The hand moves at full speed for the slightest push: one direction at a time, or it always drifts.
        _ = put("nudge", at(0.14, 0.68, 184)) { ArrowPad.leftStick(0.7) }
        round(.a, "dart", "Throw", 0.9, 0.68, 100)
        round(.r2, "aim", "Steady", 0.77, 0.84, 62)
        round(.r1, "dial", "Slow", 0.77, 0.52, 62)
        restOnTop()
    }
    private func arms() {
        _ = put("strip", CGRect(x: safe.minX + 14, y: safe.maxY - 120 * scale, width: safe.width - 28, height: 104 * scale)) { StripZone() }
        restOnTop()
    }
    private func parachute() {
        stick(.left); stick(.right)
        if moment.step == 2 {
            round(.l1, "brake_left", "Brake left", 0.76, 0.76, 74)
            round(.r1, "brake_right", "Brake right", 0.88, 0.76, 74)
            round(.a, "smoke", "Smoke", 0.95, 0.44, 54)
            round(.y, "parachute_cut", "Cut loose", 0.95, 0.2, 48)
        } else {
            round(.a, "parachute", "Open", 0.88, 0.66, 104)
        }
        restOnTop()
    }
    private func race() {
        takesOver = false
        if moment.passenger && moment.item == 0 && asks({ if case .arrows = $0 { return true }; return false }) {  // a rally: the way, for the driver
            arrows()
        }
        switch moment.item {
        case 1: round(.l3, "special", "Rocket", 0.56, 0.36, 60)
        case 2: round(.l3, "spikes", "Spikes", 0.56, 0.36, 60)
        case 3: round(.l3, "boost", "Boost", 0.56, 0.36, 60)
        default: break
        }
        round(.b, "checkpoint", "Checkpoint", 0.46, 0.36, 48)
        rest(from: CGPoint(x: safe.minX + safe.width * 0.66, y: safe.minY + safe.height * 0.17), width: safe.width * 0.36, up: false,
             besides: PadButtons(rawValue: moment.covered))
    }

    private func follow(_ work: PGWork) {
        let v = work.value
        switch Int(work.kind) {
        case PGWorkDrill:
            push?.good = v.4 > v.3 ? CGFloat(max(0, v.3))...CGFloat(min(1, v.4)) : nil
            power?.heat = CGFloat(v.5)
            depth?.value = CGFloat(v.2)
        case PGWorkStop:
            (parts.first { $0.key.hasPrefix("round \(PadButtons.a.rawValue) ") }?.view as? WordButton)?.lit = v.0 != 0
        case PGWorkDial:
            for side in dials { side.lit = v.1 != 0 }
        case PGWorkTennis:
            moments?.progress(CGFloat(v.0)); moments?.lit = v.0 > 0.94
        default: break
        }
    }

    /// Puts the parts on screen; those that are gone let go of what they held.
    private func show() {
        let kept = Set(placed.map { ObjectIdentifier($0.view) })
        for (_, part) in parts where !kept.contains(ObjectIdentifier(part)) {
            part.isUserInteractionEnabled = false
            UIView.animate(withDuration: 0.15, animations: { part.alpha = 0 }) { _ in part.removeFromSuperview() }
        }
        let opacity = min(1, CGFloat(GameSettings.shared.controlOpacity) + 0.15)
        for (_, part, frame) in placed {
            if part.superview == nil {
                part.alpha = 0
                addSubview(part)
                UIView.animate(withDuration: 0.15) { part.alpha = opacity }
            } else { bringSubviewToFront(part) }
            part.bounds.size = frame.size
            part.center = CGPoint(x: frame.midX, y: frame.midY)
            part.setNeedsLayout()
        }
        parts = placed.map { ($0.key, $0.view) }
        worded = used
        placed = []
    }
}

extension PGPadState {
    /// Presses a button; the triggers all the way.
    mutating func hold(_ button: PadButtons) {
        padButtons.formUnion(button)
        if button.contains(.l2) { leftTrigger = 1 }
        if button.contains(.r2) { rightTrigger = 1 }
    }
}

/// How deep the drill is, and the pins on its way.
final class DepthBar: WorkPart {
    private let fill = UIView()
    private let pins: [(at: CGFloat, view: UIView)] = [0.325, 0.475, 0.625, 0.775].map { ($0, UIView()) }
    var value: CGFloat = 0 { didSet { if value != oldValue { setNeedsLayout() } } }
    override init(frame: CGRect) {
        super.init(frame: frame)
        isUserInteractionEnabled = false
        isAccessibilityElement = false
        backgroundColor = UIColor.black.withAlphaComponent(0.5)
        fill.backgroundColor = ControlStyle.accent
        addSubview(fill)
        for (_, view) in pins { addSubview(view) }
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func layoutSubviews() {
        super.layoutSubviews()
        layer.cornerRadius = bounds.height / 2
        let whole: CGFloat = 0.8
        fill.layer.cornerRadius = bounds.height / 2
        fill.frame = CGRect(x: 0, y: 0, width: bounds.width * min(1, value / whole), height: bounds.height)
        for (at, view) in pins {
            view.frame = CGRect(x: bounds.width * at / whole - 1.5, y: -3, width: 3, height: bounds.height + 6)
            view.backgroundColor = value >= at ? .systemGreen : .white
        }
    }
}
