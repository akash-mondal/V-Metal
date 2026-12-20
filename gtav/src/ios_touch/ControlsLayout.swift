import UIKit

/// The player's own touch-control layout. Each moved control is stored by group ("foot" or
/// "vehicle") and name, as its centre in the safe area (0...1 on both axes), a size factor and
/// whether it is hidden. Controls without an entry use the default layout.
struct ControlsLayout {
    struct Entry: Equatable {
        var x: CGFloat, y: CGFloat, scale: CGFloat, hidden: Bool
    }
    private static let key = "controlsLayout"
    /// Never hidden: the game cannot be played (or left) without them.
    static let essential: Set<String> = ["fire", "aim", "enter", "gas", "brake", "pause", "settings", "airFire", "pad_menu"]

    static var entries: [String: Entry] {
        get {
            guard let raw = UserDefaults.standard.dictionary(forKey: key) as? [String: [Double]] else { return [:] }
            return raw.compactMapValues { v in
                v.count >= 4 ? Entry(x: CGFloat(v[0]), y: CGFloat(v[1]), scale: CGFloat(v[2]), hidden: v[3] != 0) : nil
            }
        }
        set {
            let raw = newValue.mapValues { [Double($0.x), Double($0.y), Double($0.scale), $0.hidden ? 1 : 0] }
            UserDefaults.standard.set(raw, forKey: key)
        }
    }
    static func entry(group: String, name: String) -> Entry? { entries["\(group).\(name)"] }
    static func set(_ entry: Entry?, group: String, name: String) {
        var all = entries
        all["\(group).\(name)"] = entry
        entries = all
    }
    static func reset(group: String) { entries = entries.filter { !$0.key.hasPrefix(group + ".") } }
    static var isCustomized: Bool { !entries.isEmpty }
}
// V Metal: the reference port's on-screen layout editor (ControlsLayoutEditorController) is left out for now.
