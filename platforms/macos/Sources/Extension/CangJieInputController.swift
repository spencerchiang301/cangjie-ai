import AppKit
import CoreText
import InputMethodKit

@objc(CangJieInputController)
class CangJieInputController: IMKInputController {

    private static let radicalMap: [Character: String] = [
        "a": "日", "b": "月", "c": "金", "d": "木", "e": "水",
        "f": "火", "g": "土", "h": "竹", "i": "戈", "j": "十",
        "k": "大", "l": "中", "m": "一", "n": "弓", "o": "人",
        "p": "心", "q": "手", "r": "口", "s": "尸", "t": "廿",
        "u": "山", "v": "女", "w": "田", "x": "難", "y": "卜",
        "z": "重",
    ]

    private static let fullWidthPunctuation: [Character: String] = [
        ",": "，",
        ".": "。",
        "?": "？",
        "!": "！",
        ":": "：",
        ";": "；",
        "(": "（",
        ")": "）",
        "[": "「",
        "]": "」",
        "\\": "、",
    ]

    // Invisible zero-width marked placeholder kept ONLY while association popup is open,
    // so Chromium/Electron apps know an IME session is active and never submit chat on Enter.
    private static let associationPlaceholder = NSAttributedString(
        string: "\u{200B}",
        attributes: [.underlineStyle: 0]
    )

    private static let uiFont: CTFont = NSFont.systemFont(ofSize: 16) as CTFont

    /// Returns false if any character in `text` falls back to macOS's `LastResort` tofu ([?]) font.
    private static func isRenderable(_ text: String) -> Bool {
        for ch in text {
            let s = String(ch) as CFString
            let fallback = CTFontCreateForString(uiFont, s, CFRange(location: 0, length: CFStringGetLength(s)))
            if (CTFontCopyPostScriptName(fallback) as String) == "LastResort" {
                return false
            }
        }
        return true
    }

    // Current Cangjie code being composed, e.g. "ab"
    private var buffer = ""
    // The buffer string corresponding to cachedCandidates (to avoid stale fast-typing commits)
    private var cachedBuffer = ""
    // Rolling committed CJK context (up to 24 chars) for phrase learning & associations
    private var recentContext = ""
    // Candidates currently shown in IMKCandidates (either code matches or post-commit associations)
    private var cachedCandidates: [String] = []
    // True when cachedCandidates are prefix previews (no exact match yet)
    private var isPrefixPreview = false
    // True when buffer is empty and candidateWindow is showing post-commit next-word associations
    private var isShowingAssociations = false
    // True once the user explicitly navigated the candidate list with arrow keys
    private var hasNavigatedCandidates = false
    // Tracked selection from IMKCandidates (candidateSelectionChanged + arrow keys)
    private var selectedCandidateIndex = 0
    private var selectedCandidateText: String?
    // Monotonic token to drop stale async responses
    private var queryGeneration: UInt64 = 0

    private var candidateWindow: IMKCandidates!
    private let daemon = DaemonClient()

    // MARK: - Init

    override init!(server: IMKServer!, delegate: Any!, client: Any!) {
        super.init(server: server, delegate: delegate, client: client)
        candidateWindow = IMKCandidates(
            server: server,
            panelType: kIMKSingleColumnScrollingCandidatePanel
        )
    }

    // MARK: - Keystroke handling

    override func handle(_ event: NSEvent!, client sender: Any!) -> Bool {
        guard let event, event.type == .keyDown else { return false }

        // Never intercept Command/Control/Option shortcuts (e.g. Cmd+C, Cmd+V).
        // Clear any invisible association placeholder first so shortcuts act on clean text.
        let modifiers = event.modifierFlags.intersection([.command, .control, .option])
        if !modifiers.isEmpty {
            if isShowingAssociations {
                dismissAssociations(client: sender)
            }
            return false
        }

        // ── Mode 1: Post-commit association mode (buffer is empty, popup visible) ──
        if buffer.isEmpty && isShowingAssociations {
            switch event.keyCode {
            case 48: // Tab — accept highlighted (or #1) association immediately
                if let chosen = currentSelectedCandidate() {
                    commit(chosen, typedCode: nil, client: sender)
                    return true
                }
                dismissAssociations(client: sender)
                return true
            case 36, 76: // Return / Keypad Enter — commit if arrow-selected; otherwise safely close popup without sending chat
                if hasNavigatedCandidates, let chosen = currentSelectedCandidate() {
                    commit(chosen, typedCode: nil, client: sender)
                    return true
                }
                dismissAssociations(client: sender)
                recentContext = ""
                return true
            case 49: // Space — close popup and insert a normal space atomically (replaces placeholder)
                dismissAssociations(client: sender, clearMarked: false)
                recentContext = ""
                (sender as? IMKTextInput)?.insertText(
                    " ",
                    replacementRange: NSRange(location: NSNotFound, length: NSNotFound)
                )
                return true
            case 53: // Escape — dismiss association popup
                dismissAssociations(client: sender)
                return true
            case 125: // Down — move selection down in association list
                navigateCandidates(delta: 1, event: event)
                return true
            case 126: // Up — move selection up in association list
                navigateCandidates(delta: -1, event: event)
                return true
            case 51: // Backspace — clear placeholder, trim context, pass through to delete previous char
                dismissAssociations(client: sender)
                if !recentContext.isEmpty {
                    recentContext.removeLast()
                }
                return false
            default:
                // Number keys 1–9 pick association directly
                if let ch = event.charactersIgnoringModifiers?.first,
                   let digit = Int(String(ch)), digit >= 1, digit <= 9 {
                    let idx = digit - 1
                    if idx < cachedCandidates.count {
                        commit(cachedCandidates[idx], typedCode: nil, client: sender)
                        return true
                    }
                }
                // Check if user is immediately starting the next Cangjie letter (a-z);
                // if so, updateComposition will replace the marked placeholder directly.
                if let rawChar = event.charactersIgnoringModifiers?.first,
                   !event.modifierFlags.contains(.shift) {
                    let lower = Character(rawChar.lowercased())
                    if lower.isASCII, lower.isLetter {
                        dismissAssociations(client: sender, clearMarked: false)
                    } else {
                        dismissAssociations(client: sender)
                    }
                } else {
                    dismissAssociations(client: sender)
                }
            }
        }

        // ── Mode 2: Active Cangjie composition (buffer non-empty) ──
        if !buffer.isEmpty {
            switch event.keyCode {
            case 36, 76: // Return / Keypad Enter
                if hasNavigatedCandidates, let chosen = currentSelectedCandidate() {
                    let usedCode = isPrefixPreview ? nil : buffer
                    commit(chosen, typedCode: usedCode, client: sender)
                    return true
                }
                return commitFromBuffer(allowPrefixPreview: false, client: sender)
            case 48: // Tab — commit highlighted or first candidate (including prefix preview!)
                if hasNavigatedCandidates, let chosen = currentSelectedCandidate() {
                    let usedCode = isPrefixPreview ? nil : buffer
                    commit(chosen, typedCode: usedCode, client: sender)
                    return true
                }
                return commitFromBuffer(allowPrefixPreview: true, client: sender)
            case 49: // Space — commit highlighted or exact match #1; if invalid/no exact match, beep & clear
                if hasNavigatedCandidates, let chosen = currentSelectedCandidate() {
                    let usedCode = isPrefixPreview ? nil : buffer
                    commit(chosen, typedCode: usedCode, client: sender)
                    return true
                }
                return commitFromBuffer(allowPrefixPreview: false, client: sender)
            case 51: // Backspace
                buffer.removeLast()
                updateComposition(client: sender)
                return true
            case 53: // Escape
                clearBuffer(client: sender)
                return true
            case 125, 124: // Down / Right — next candidate
                guard !cachedCandidates.isEmpty else { return true }
                navigateCandidates(delta: 1, event: event)
                return true
            case 126, 123: // Up / Left — previous candidate
                guard !cachedCandidates.isEmpty else { return true }
                navigateCandidates(delta: -1, event: event)
                return true
            default:
                break
            }

            // Number keys 1–9 select candidate directly (works for both exact & prefix preview)
            if let ch = event.charactersIgnoringModifiers?.first,
               let digit = Int(String(ch)), digit >= 1, digit <= 9 {
                let idx = digit - 1
                if idx < cachedCandidates.count {
                    let chosen = cachedCandidates[idx]
                    let usedCode = isPrefixPreview ? nil : buffer
                    commit(chosen, typedCode: usedCode, client: sender)
                    return true
                }
                return true
            }
        }

        // ── Mode 3: Start / continue Cangjie code (lowercase a-z) ──
        if let rawChar = event.charactersIgnoringModifiers?.first {
            let lower = Character(rawChar.lowercased())
            if lower.isASCII, lower.isLetter, !event.modifierFlags.contains(.shift) {
                if buffer.count < 5 {
                    buffer.append(lower)
                    updateComposition(client: sender)
                } else {
                    NSSound.beep()
                }
                return true
            }
        }

        // ── Mode 4: Full-width punctuation when buffer is empty ──
        if buffer.isEmpty,
           let typedChar = event.characters?.first,
           let fullWidth = Self.fullWidthPunctuation[typedChar] {
            (sender as? IMKTextInput)?.insertText(
                fullWidth,
                replacementRange: NSRange(location: NSNotFound, length: NSNotFound)
            )
            recentContext = ""
            return true
        }

        // Reset context on Return / Space / Backspace when idle
        if buffer.isEmpty {
            if event.keyCode == 36 || event.keyCode == 76 || event.keyCode == 49 {
                recentContext = ""
            } else if event.keyCode == 51, !recentContext.isEmpty {
                recentContext.removeLast()
            }
        }

        return false
    }

    // MARK: - IMKCandidates data source

    override func candidates(_ sender: Any!) -> [Any]! {
        cachedCandidates
    }

    override func candidateSelectionChanged(_ candidateString: NSAttributedString!) {
        guard let str = candidateString?.string, !str.isEmpty else { return }
        selectedCandidateText = str
        if let idx = cachedCandidates.firstIndex(of: str) {
            selectedCandidateIndex = idx
        }
    }

    override func candidateSelected(_ candidateString: NSAttributedString!) {
        let chosen = candidateString.string
        let usedCode: String? = (!buffer.isEmpty && !isPrefixPreview) ? buffer : nil
        commit(chosen, typedCode: usedCode, client: client())
    }

    // MARK: - Lifecycle

    override func commitComposition(_ sender: Any!) {
        if !buffer.isEmpty {
            _ = commitFromBuffer(allowPrefixPreview: false, client: sender)
        } else if isShowingAssociations {
            dismissAssociations(client: sender)
        }
    }

    override func deactivateServer(_ sender: Any!) {
        if !buffer.isEmpty {
            clearBuffer(client: sender)
        } else if isShowingAssociations {
            dismissAssociations(client: sender)
        }
        recentContext = ""
    }

    // MARK: - Private helpers

    private func resetCandidateSelection() {
        hasNavigatedCandidates = false
        selectedCandidateIndex = 0
        selectedCandidateText = nil
    }

    private func navigateCandidates(delta: Int, event: NSEvent) {
        guard !cachedCandidates.isEmpty else { return }
        hasNavigatedCandidates = true
        let nextIndex = max(0, min(cachedCandidates.count - 1, selectedCandidateIndex + delta))
        selectedCandidateIndex = nextIndex
        selectedCandidateText = cachedCandidates[nextIndex]
        candidateWindow.interpretKeyEvents([event])
    }

    private func currentSelectedCandidate() -> String? {
        guard !cachedCandidates.isEmpty else { return nil }
        if hasNavigatedCandidates {
            if let text = selectedCandidateText, cachedCandidates.contains(text) {
                return text
            }
            if selectedCandidateIndex >= 0 && selectedCandidateIndex < cachedCandidates.count {
                return cachedCandidates[selectedCandidateIndex]
            }
        }
        return cachedCandidates.first
    }

    private func radicalsDisplay(for code: String) -> String {
        code.map { Self.radicalMap[$0] ?? String($0) }.joined()
    }

    private func updateComposition(client: Any?) {
        resetCandidateSelection()
        isShowingAssociations = false

        let display = radicalsDisplay(for: buffer)
        setMarked(display, client: client)

        queryGeneration &+= 1
        let gen = queryGeneration

        guard !buffer.isEmpty else {
            cachedBuffer = ""
            cachedCandidates = []
            isPrefixPreview = false
            candidateWindow.hide()
            return
        }

        let snap = buffer
        let prevChar = recentContext.last.map(String.init)

        Task {
            let res = await daemon.querySmart(code: snap, prevChar: prevChar, limit: 9)

            await MainActor.run { [weak self] in
                guard let self, self.queryGeneration == gen, self.buffer == snap else { return }
                self.cachedBuffer = snap
                let exact = res.exact.filter { Self.isRenderable($0) }
                let prefix = res.prefix.filter { Self.isRenderable($0) }
                if !exact.isEmpty {
                    self.cachedCandidates = exact
                    self.isPrefixPreview = false
                } else if !prefix.isEmpty {
                    self.cachedCandidates = prefix
                    self.isPrefixPreview = true
                } else {
                    self.cachedCandidates = []
                    self.isPrefixPreview = false
                }

                if self.cachedCandidates.isEmpty {
                    self.candidateWindow.hide()
                } else {
                    self.candidateWindow.update()
                    self.candidateWindow.show(kIMKLocateCandidatesAboveHint)
                }
            }
        }
    }

    private func commitFromBuffer(allowPrefixPreview: Bool, client: Any?) -> Bool {
        guard !buffer.isEmpty else { return false }

        // If user pressed Space/Enter faster than the async socket roundtrip, fetch synchronously now.
        if cachedBuffer != buffer {
            let prevChar = recentContext.last.map(String.init)
            let res = daemon.querySmartSync(code: buffer, prevChar: prevChar, limit: 9)
            cachedBuffer = buffer
            let exact = res.exact.filter { Self.isRenderable($0) }
            let prefix = res.prefix.filter { Self.isRenderable($0) }
            if !exact.isEmpty {
                cachedCandidates = exact
                isPrefixPreview = false
            } else if !prefix.isEmpty {
                cachedCandidates = prefix
                isPrefixPreview = true
            } else {
                cachedCandidates = []
                isPrefixPreview = false
            }
        }

        if isPrefixPreview && !allowPrefixPreview {
            // Invalid or incomplete code with no exact match: never output raw radicals!
            NSSound.beep()
            clearBuffer(client: client)
            return true
        }

        guard let first = cachedCandidates.first else {
            NSSound.beep()
            clearBuffer(client: client)
            return true
        }

        let usedCode = isPrefixPreview ? nil : buffer
        commit(first, typedCode: usedCode, client: client)
        return true
    }

    private func commit(_ text: String, typedCode: String?, client: Any?) {
        let contextBefore = recentContext

        // IMPORTANT: Do NOT call setMarked("") before insertText()!
        // insertText(_:replacementRange:) atomically replaces any active marked text
        // (both composing radicals and the invisible association placeholder) so
        // Electron/Chromium keeps isComposing=true for Enter and never submits chat early.
        (client as? IMKTextInput)?.insertText(
            text,
            replacementRange: NSRange(location: NSNotFound, length: NSNotFound)
        )

        buffer = ""
        cachedBuffer = ""
        cachedCandidates = []
        isPrefixPreview = false
        isShowingAssociations = false
        resetCandidateSelection()
        candidateWindow.hide()

        // Update rolling context (keep last 24 chars)
        recentContext.append(text)
        if recentContext.count > 24 {
            recentContext = String(recentContext.suffix(24))
        }

        // Record commit (choice freq + bigrams + 2..6 char phrases) and trigger post-commit association
        let contextAfter = recentContext
        queryGeneration &+= 1
        let gen = queryGeneration

        Task {
            await daemon.recordCommit(code: typedCode, text: text, context: contextBefore)
            let nextSuggestions = await daemon.predict(context: contextAfter, limit: 7)

            await MainActor.run { [weak self] in
                guard let self,
                      self.queryGeneration == gen,
                      self.buffer.isEmpty,
                      !nextSuggestions.isEmpty else { return }

                self.cachedCandidates = nextSuggestions
                self.isShowingAssociations = true
                self.resetCandidateSelection()
                // Hold an invisible zero-width marked text while popup is visible so
                // Chromium/Electron routes Enter to the IME instead of submitting the chat box.
                (self.client() as? IMKTextInput)?.setMarkedText(
                    Self.associationPlaceholder,
                    selectionRange: NSRange(location: 0, length: 0),
                    replacementRange: NSRange(location: NSNotFound, length: NSNotFound)
                )
                self.candidateWindow.update()
                self.candidateWindow.show(kIMKLocateCandidatesAboveHint)
            }
        }
    }

    private func clearBuffer(client: Any?) {
        queryGeneration &+= 1
        buffer = ""
        cachedBuffer = ""
        cachedCandidates = []
        isPrefixPreview = false
        resetCandidateSelection()
        setMarked("", client: client)
        candidateWindow.hide()
    }

    private func dismissAssociations(client: Any?, clearMarked: Bool = true) {
        queryGeneration &+= 1
        let wasShowing = isShowingAssociations
        isShowingAssociations = false
        resetCandidateSelection()
        if buffer.isEmpty {
            cachedCandidates = []
            candidateWindow.hide()
            if wasShowing && clearMarked {
                setMarked("", client: client)
            }
        }
    }

    private func setMarked(_ text: String, client: Any?) {
        (client as? IMKTextInput)?.setMarkedText(
            text,
            selectionRange: NSRange(location: text.count, length: 0),
            replacementRange: NSRange(location: NSNotFound, length: NSNotFound)
        )
    }
}
