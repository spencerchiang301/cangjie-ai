#pragma once

#include "Globals.h"

#include <functional>
#include <string>
#include <vector>

namespace cangjie {

struct CandidateDisplayState {
    std::wstring headerText;       // e.g. radicals "日月" or "聯想"
    std::wstring badgeText;        // e.g. "預覽" or "Tab" or "1/2"
    std::vector<std::wstring> items; // visible page items (1..9)
    int selectedIndex{0};          // 0-based within visible page
    bool isAssociation{false};
};

class CandidateWindow {
public:
    explicit CandidateWindow(std::function<void(int)> onItemClicked);
    ~CandidateWindow();

    CandidateWindow(const CandidateWindow&) = delete;
    CandidateWindow& operator=(const CandidateWindow&) = delete;

    void Show(const CandidateDisplayState& state, const RECT& caretRect);
    void Update(const CandidateDisplayState& state);
    void Hide();
    bool IsVisible() const;
    void Destroy();

private:
    bool EnsureCreated();
    UINT QueryDpiForPoint(POINT pt) const;
    int Scale(int px) const;
    void RecalculateAndPosition(const RECT& caretRect);
    void Paint(HDC hdc);
    int HitTestRow(int y) const;

    static ATOM RegisterWindowClass();
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    HWND m_hwnd{nullptr};
    CandidateDisplayState m_state;
    RECT m_lastCaretRect{};
    UINT m_dpi{96};
    int m_hoverIndex{-1};
    bool m_trackingMouse{false};
    int m_headerHeight{0};
    int m_itemHeight{0};
    int m_padX{0};
    int m_padY{0};
    std::function<void(int)> m_onItemClicked;
};

} // namespace cangjie
