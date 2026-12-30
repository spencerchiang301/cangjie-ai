import AppKit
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
        let modifiers = event.modifierFlags.intersection([.command, .control, .option])
        if !modifiers.isEmpty {
            return false
        }

        // ── Mode 1: Post-commit association mode (buffer is empty, popup visible) ──
        if buffer.isEmpty && isShowingAssociations {
            switch event.keyCode {
            case 48: // Tab — accept top (or highlighted) association immediately
                if hasNavigatedCandidates {
                    candidateWindow.interpretKeyEvents([event])
                    return true
                }
                if let first = cachedCandidates.first {
                    commit(first, typedCode: nil, client: sender)
                    return true
                }
                dismissAssociations()
                return false
            case 36: // Return — commit ONLY if user navigated associations; otherwise pass through
                if hasNavigatedCandidates {
                    candidateWindow.interpretKeyEvents([event])
                    return true
                }
                dismissAssociations()
                recentContext = ""
                return false
            case 53: // Escape — dismiss association popup
                dismissAssociations()
                return true
            case 125, 126: // Down / Up — navigate association candidates
                hasNavigatedCandidates = true
                candidateWindow.interpretKeyEvents([event])
                return true
            case 51: // Backspace — dismiss popup, trim context, pass through to delete text
                dismissAssociations()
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
                // Any other key (including a-z): dismiss associations and fall through to normal handling!
                dismissAssociations()
            }
        }

        // ── Mode 2: Active Cangjie composition (buffer non-empty) ──
        if !buffer.isEmpty {
            switch event.keyCode {
            case 36: // Return
                if hasNavigatedCandidates {
                    candidateWindow.interpretKeyEvents([event])
                    return true
                }
                return commitFromBuffer(allowPrefixPreview: false, client: sender)
            case 48: // Tab — commit first candidate (including prefix preview!)
                if hasNavigatedCandidates {
                    candidateWindow.interpretKeyEvents([event])
                    return true
                }
                return commitFromBuffer(allowPrefixPreview: true, client: sender)
            case 49: // Space — commit exact match #1; if invalid/no exact match, beep & clear (never output raw radicals)
                if hasNavigatedCandidates {
                    candidateWindow.interpretKeyEvents([event])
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
            case 123, 124, 125, 126: // Arrow keys — navigate candidate window
                guard !cachedCandidates.isEmpty else { return true }
                hasNavigatedCandidates = true
                candidateWindow.interpretKeyEvents([event])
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
            if event.keyCode == 36 || event.keyCode == 49 {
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

    override func candidateSelected(_ candidateString: NSAttributedString!) {
        let chosen = candidateString.string
        let usedCode: String? = (!buffer.isEmpty && !isPrefixPreview) ? buffer : nil
        commit(chosen, typedCode: usedCode, client: client())
    }

    // MARK: - Lifecycle

    override func commitComposition(_ sender: Any!) {
        if !buffer.isEmpty {
            _ = commitFromBuffer(allowPrefixPreview: false, client: sender)
        } else {
            dismissAssociations()
        }
    }

    override func deactivateServer(_ sender: Any!) {
        clearBuffer(client: sender)
        dismissAssociations()
        recentContext = ""
    }

    // MARK: - Private helpers

    private func radicalsDisplay(for code: String) -> String {
        code.map { Self.radicalMap[$0] ?? String($0) }.joined()
    }

    private func updateComposition(client: Any?) {
        hasNavigatedCandidates = false
        isShowingAssociations = false

        let display = radicalsDisplay(for: buffer)
        setMarked(display, client: client)

        queryGeneration &+= 1
        let gen = queryGeneration

        guard !buffer.isEmpty else {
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
                if !res.exact.isEmpty {
                    self.cachedCandidates = res.exact
                    self.isPrefixPreview = false
                } else if !res.prefix.isEmpty {
                    self.cachedCandidates = res.prefix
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
            if !res.exact.isEmpty {
                cachedCandidates = res.exact
                isPrefixPreview = false
            } else if !res.prefix.isEmpty {
                cachedCandidates = res.prefix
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

        // Clear marked text if we were composing
        if !buffer.isEmpty {
            setMarked("", client: client)
        }
        (client as? IMKTextInput)?.insertText(
            text,
            replacementRange: NSRange(location: NSNotFound, length: NSNotFound)
        )

        buffer = ""
        cachedBuffer = ""
        cachedCandidates = []
        isPrefixPreview = false
        isShowingAssociations = false
        hasNavigatedCandidates = false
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
                self.hasNavigatedCandidates = false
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
        hasNavigatedCandidates = false
        setMarked("", client: client)
        candidateWindow.hide()
    }

    private func dismissAssociations() {
        queryGeneration &+= 1
        isShowingAssociations = false
        hasNavigatedCandidates = false
        if buffer.isEmpty {
            cachedCandidates = []
            candidateWindow.hide()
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
