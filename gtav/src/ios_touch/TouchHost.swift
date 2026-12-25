// V Metal: hosts the situational touch controls (TouchControlsView, from the GTA V iOS port) over the
// game's SDL window, as the port's NativePortViewController.pollController does: every display frame
// it reads the game state, updates the layout and sends the pad (TouchBridge.h).
//  - The controls fade out during cutscenes, screen fades, loading and while the settings menu is open.
//    In a cutscene a tap shows a Skip button for a few seconds.
//  - A connected controller hides them.
//  - Optional gyro aim (settings menu).
import GameController
import UIKit

final class TouchHost: NSObject {
    static var shared: TouchHost?

    private let controls = TouchControlsView(frame: .zero)
    private let work = WorkView(frame: .zero)
    private let cutsceneLayer = UIView()
    private let skip = UIButton(type: .system)
    private let gyro = GyroInput()
    private var link: CADisplayLink?
    private var lastTick: CFTimeInterval = 0
    private var shown = false
    private var skipUntil: CFTimeInterval = 0
    private var skipPressUntil: CFTimeInterval = 0
    private var lastSummary = ""
    private weak var host: UIView?

    init(window: UIWindow) {
        super.init()
        // The window itself: SDL_Metal_CreateView makes the Metal view the view controller's view,
        // taking the view that was there (and anything on it) off the screen.
        let view: UIView = window
        host = view
        controls.translatesAutoresizingMaskIntoConstraints = false
        controls.alpha = 0
        controls.isHidden = true
        controls.isMultipleTouchEnabled = true
        controls.characterSwitchEnabled = true
        controls.inputChanged = { [weak self] in self?.tick(force: true) }
        controls.openSettings = { VMOpenSettings() }
        controls.hintsChanged = { line in VMLog(line) }
        view.addSubview(controls)
        work.translatesAutoresizingMaskIntoConstraints = false
        work.alpha = 0
        work.isHidden = true
        view.addSubview(work)

        // Cutscenes: an invisible layer takes taps; the first shows Skip, which then sends the skip.
        cutsceneLayer.translatesAutoresizingMaskIntoConstraints = false
        cutsceneLayer.backgroundColor = .clear
        cutsceneLayer.isHidden = true
        cutsceneLayer.addGestureRecognizer(UITapGestureRecognizer(target: self, action: #selector(cutsceneTapped)))
        view.addSubview(cutsceneLayer)
        var config = UIButton.Configuration.filled()
        config.title = "Skip"
        config.image = UIImage(systemName: "forward.end.fill")
        config.imagePadding = 6
        config.cornerStyle = .capsule
        config.baseBackgroundColor = UIColor.black.withAlphaComponent(0.55)
        config.baseForegroundColor = .white
        config.contentInsets = NSDirectionalEdgeInsets(top: 10, leading: 18, bottom: 10, trailing: 18)
        skip.configuration = config
        skip.translatesAutoresizingMaskIntoConstraints = false
        skip.alpha = 0
        skip.accessibilityLabel = "Skip cutscene"
        skip.addTarget(self, action: #selector(skipPressed), for: .touchUpInside)
        cutsceneLayer.addSubview(skip)

        NSLayoutConstraint.activate([
            controls.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            controls.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            controls.topAnchor.constraint(equalTo: view.topAnchor),
            controls.bottomAnchor.constraint(equalTo: view.bottomAnchor),
            work.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            work.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            work.topAnchor.constraint(equalTo: view.topAnchor),
            work.bottomAnchor.constraint(equalTo: view.bottomAnchor),
            cutsceneLayer.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            cutsceneLayer.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            cutsceneLayer.topAnchor.constraint(equalTo: view.topAnchor),
            cutsceneLayer.bottomAnchor.constraint(equalTo: view.bottomAnchor),
            skip.trailingAnchor.constraint(equalTo: cutsceneLayer.safeAreaLayoutGuide.trailingAnchor, constant: -24),
            skip.bottomAnchor.constraint(equalTo: cutsceneLayer.safeAreaLayoutGuide.bottomAnchor, constant: -24),
        ])
        let link = CADisplayLink(target: self, selector: #selector(frame))
        link.preferredFrameRateRange = CAFrameRateRange(minimum: 30, maximum: 60, preferred: 60)
        link.add(to: .main, forMode: .common)
        self.link = link
        VMLog("Touch controls: situational layout attached to \(type(of: view)) \(view.bounds.size), \(view.subviews.count) views there")
    }

    @objc private func frame() { tick(force: false) }

    @objc private func cutsceneTapped() {
        skipUntil = CACurrentMediaTime() + 4
        UIView.animate(withDuration: 0.2) { self.skip.alpha = 1 }
    }

    @objc private func skipPressed() {
        // A skips a cutscene (tested on the Mac build); D-pad right as well, as some screens ask for it.
        skipPressUntil = CACurrentMediaTime() + 0.15
        skipUntil = 0
        UIView.animate(withDuration: 0.2) { self.skip.alpha = 0 }
        VMLog("Touch controls: skip cutscene")
    }

    /// Fades (never flashes) a view in or out.
    private func fade(_ view: UIView, to visible: Bool) {
        if visible {
            if view.isHidden { view.alpha = 0; view.isHidden = false }
            UIView.animate(withDuration: 0.25, delay: 0, options: [.beginFromCurrentState, .allowUserInteraction]) { view.alpha = 1 }
        } else if !view.isHidden {
            UIView.animate(withDuration: 0.25, delay: 0, options: [.beginFromCurrentState]) { view.alpha = 0 } completion: { done in
                if done && view.alpha == 0 { view.isHidden = true }
            }
        }
    }

    private func tick(force: Bool) {
        let now = CACurrentMediaTime()
        let elapsed = lastTick > 0 ? min(0.1, max(1.0 / 240, now - lastTick)) : 1.0 / 60
        lastTick = now

        // The renderer's Metal view (SDL) is added to the window after the controls attach, and
        // again when it is recreated: keep the controls above it.
        if let parent = controls.superview, parent.subviews.last !== cutsceneLayer {
            parent.bringSubviewToFront(controls)
            parent.bringSubviewToFront(work)
            parent.bringSubviewToFront(cutsceneLayer)
            VMLog("Touch controls: moved above the game view")
        }
        let status = PGGameStatus()
        let enabled = VMTouchSetting("gtav_touch_controls", 1) != 0
        let controller = !GCController.controllers().filter { $0.extendedGamepad != nil }.isEmpty
        let settingsOpen = VMSettingsOpen()
        let cutscene = status & 64 != 0
        // Fades, cutscenes and no player in the world: nothing to control.
        let away = status & (4 | 16) != 0
        let pauseMenu = VMPauseMenuActive()
        // A button list over a faded screen (a result, a vote) still waits for its buttons.
        var one = PGPrompt()
        let listed = away && !cutscene && !pauseMenu && status & 16 == 0 && PGReadPrompts(&one, 1) > 0
        let active = enabled && !controller && !settingsOpen && (!away || pauseMenu || listed)
        if active != shown {
            shown = active
            controls.reset(publish: false)
            fade(controls, to: active)
            fade(work, to: active)
        }
        let skipLayer = enabled && !controller && !settingsOpen && cutscene && !pauseMenu
        if skipLayer != !cutsceneLayer.isHidden {
            cutsceneLayer.isHidden = !skipLayer
            if !skipLayer { skip.alpha = 0; skipUntil = 0 }
        }
        if skipLayer && skipUntil > 0 && now > skipUntil {
            skipUntil = 0
            UIView.animate(withDuration: 0.3) { self.skip.alpha = 0 }
        }

        var state = PGPadState()
        let vehicle = PGCurrentTouchContext()
        if active {
            controls.updateGameState(status)
            controls.updateContext(vehicle: vehicle, pauseMenu: pauseMenu)
            controls.updateHints(PGReadControlHints(vehicle))
            controls.updateMissionInputs { PGInputPolledWithin($0, 700) != 0 }
            showWork(pauseMenu: pauseMenu, listed: listed, vehicle: vehicle)
            state = controls.padState(elapsed: elapsed)
            if !work.takesOver { gyroAim(&state, onFoot: vehicle == 0, elapsed: elapsed) }
            state.merge(work.padState(elapsed: elapsed))
            let summary = "\(controls.context) status \(status)"
            if summary != lastSummary { lastSummary = summary; VMLog("Touch layout: \(summary)") }
        } else {
            gyro.setRunning(false, orientation: .landscapeRight)
        }
        if now < skipPressUntil { state.buttons |= 64 | 8192 }
        PGUpdateVirtualPad(state)
    }

    /// What the game asks for now, in its own words (WorkView).
    private func showWork(pauseMenu: Bool, listed: Bool, vehicle: UInt32) {
        func read(_ from: (UnsafeMutablePointer<PGPrompt>, Int32) -> Int32) -> [WorkView.Prompt] {
            var raw = [PGPrompt](repeating: PGPrompt(), count: 16)
            let n = Int(from(&raw, 16))
            return raw.prefix(n).map { one in
                WorkView.Prompt(icon: one.icon, icon2: one.icon2, text: withUnsafeBytes(of: one.text) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) })
            }
        }
        let now = PGReadWork()
        var moment = WorkView.Moment()
        moment.list = read(PGReadPrompts)
        moment.help = read(PGReadHelpPrompts)
        moment.work = now.kind
        moment.step = now.step
        if Int(now.kind) == PGWorkRace { moment.item = Int32(now.value.0) }
        let lobby = Int(now.kind) == PGWorkLobby
        if lobby { moment.item = Int32(now.value.2) }
        moment.menu = pauseMenu
        controls.online = now.online
        controls.crew = now.crew
        controls.showsOff = lobby && (now.step == 25 || now.step == 30)
        controls.rowChanges = lobby && now.value.1 != 0
        moment.waiting = controls.showingPrompt || listed
        moment.passenger = PGReadControlHints(vehicle).passenger
        moment.covered = controls.covered.rawValue
        work.update(moment, work: now)
        controls.yields = work.takesOver
        controls.worded = work.worded
    }

    private func gyroAim(_ state: inout PGPadState, onFoot: Bool, elapsed: Double) {
        let settings = GameSettings.shared
        let wanted = settings.gyroAim != .off && !controls.flyingWithRightStick && controls.context != .menu
        let orientation = host?.window?.windowScene?.interfaceOrientation ?? .landscapeRight
        gyro.setRunning(wanted, orientation: orientation)
        guard wanted else { return }
        let aiming = controls.aiming || state.leftTrigger > 0.1
        let active = aiming || (settings.gyroAim == .always && onFoot)
        let rate = gyro.rate(active: active, elapsed: elapsed)
        // About 2 rad/s of phone rotation is a full stick at sensitivity 1.
        let gain = 350 * settings.gyroSensitivity
        let invert: CGFloat = settings.gyroInvertY ? -1 : 1
        state.rightX = max(-1, min(1, state.rightX + TouchControlsView.lookAxis(rate.dx * gain)))
        state.rightY = max(-1, min(1, state.rightY - TouchControlsView.lookAxis(rate.dy * gain * invert)))
    }
}

/// Called by ios_setup.mm once the game window exists (a UIWindow *).
@_cdecl("VMTouchAttach")
public func VMTouchAttach(_ window: UnsafeMutableRawPointer) {
    let window = Unmanaged<UIWindow>.fromOpaque(window).takeUnretainedValue()
    DispatchQueue.main.async {
        guard TouchHost.shared == nil else { return }
        TouchHost.shared = TouchHost(window: window)
    }
}
