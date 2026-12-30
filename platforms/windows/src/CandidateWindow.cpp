#include "CandidateWindow.h"

#include <algorithm>
#include <cmath>

namespace cangjie {

namespace {

constexpr wchar_t kCandidateWndClass[] = L"CangJieAI_CandidateWindow";

using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);

constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwcpRound = 2;

struct Palette {
    COLORREF bg;
    COLORREF border;
    COLORREF headerBg;
    COLORREF headerText;
    COLORREF badgeBg;
    COLORREF badgeText;
    COLORREF text;
    COLORREF indexText;
    COLORREF selectBg;
    COLORREF selectAccent;
    COLORREF hoverBg;
    COLORREF divider;
};

Palette GetThemePalette(bool dark) {
    if (dark) {
        return Palette{
            RGB(38, 38, 40),    // bg
            RGB(72, 72, 76),    // border
            RGB(46, 46, 49),    // headerBg
            RGB(230, 230, 235), // headerText
            RGB(62, 78, 98),    // badgeBg
            RGB(140, 206, 255), // badgeText
            RGB(243, 243, 243), // text
            RGB(154, 154, 162), // indexText
            RGB(52, 72, 96),    // selectBg
            RGB(96, 205, 255),  // selectAccent
            RGB(56, 56, 60),    // hoverBg
            RGB(60, 60, 64),    // divider
        };
    }
    return Palette{
        RGB(252, 252, 253), // bg
        RGB(214, 216, 220), // border
        RGB(245, 246, 248), // headerBg
        RGB(32, 33, 36),    // headerText
        RGB(230, 240, 252), // badgeBg
        RGB(0, 103, 192),   // badgeText
        RGB(26, 26, 28),    // text
        RGB(115, 118, 125), // indexText
        RGB(230, 241, 252), // selectBg
        RGB(0, 103, 192),   // selectAccent
        RGB(242, 244, 247), // hoverBg
        RGB(232, 234, 238), // divider
    };
}

void ApplyRoundedCorners(HWND hwnd) {
    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (!hDwm) return;
    auto fn = reinterpret_cast<DwmSetWindowAttributeFn>(
        GetProcAddress(hDwm, "DwmSetWindowAttribute"));
    if (fn) {
        DWORD pref = kDwmwcpRound;
        fn(hwnd, kDwmwaWindowCornerPreference, &pref, sizeof(pref));
    }
    FreeLibrary(hDwm);
}

HFONT CreateUiFont(int heightPx, int weight) {
    LOGFONTW lf{};
    lf.lfHeight = -heightPx;
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Microsoft JhengHei UI");
    return CreateFontIndirectW(&lf);
}

void FillRoundRect(HDC hdc, const RECT& rc, int radius, COLORREF fill) {
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, fill);
    HGDIOBJ oldBrush = SelectObject(hdc, brush);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

} // namespace

CandidateWindow::CandidateWindow(std::function<void(int)> onItemClicked)
    : m_onItemClicked(std::move(onItemClicked)) {}

CandidateWindow::~CandidateWindow() {
    Destroy();
}

ATOM CandidateWindow::RegisterWindowClass() {
    static ATOM s_atom = 0;
    if (s_atom != 0) return s_atom;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kCandidateWndClass;
    s_atom = RegisterClassExW(&wc);
    if (s_atom == 0 && GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        s_atom = 1;
    }
    return s_atom;
}

bool CandidateWindow::EnsureCreated() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        return true;
    }
    if (!RegisterWindowClass()) {
        return false;
    }
    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kCandidateWndClass,
        L"",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr,
        nullptr,
        g_hInst,
        this);
    if (m_hwnd) {
        ApplyRoundedCorners(m_hwnd);
    }
    return m_hwnd != nullptr;
}

UINT CandidateWindow::QueryDpiForPoint(POINT pt) const {
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    if (hMon) {
        HMODULE hShcore = LoadLibraryW(L"shcore.dll");
        if (hShcore) {
            auto fn = reinterpret_cast<GetDpiForMonitorFn>(
                GetProcAddress(hShcore, "GetDpiForMonitor"));
            UINT dpiX = 96, dpiY = 96;
            if (fn && SUCCEEDED(fn(hMon, 0 /*MDT_EFFECTIVE_DPI*/, &dpiX, &dpiY)) && dpiX >= 72) {
                FreeLibrary(hShcore);
                return dpiX;
            }
            FreeLibrary(hShcore);
        }
    }
    HDC hdc = GetDC(nullptr);
    UINT dpi = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    return dpi >= 72 ? dpi : 96;
}

int CandidateWindow::Scale(int px) const {
    return MulDiv(px, static_cast<int>(m_dpi), 96);
}

void CandidateWindow::Show(const CandidateDisplayState& state, const RECT& caretRect) {
    if (state.items.empty()) {
        Hide();
        return;
    }
    if (!EnsureCreated()) {
        return;
    }
    m_state = state;
    m_lastCaretRect = caretRect;
    m_hoverIndex = -1;
    RecalculateAndPosition(caretRect);
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);
}

void CandidateWindow::Update(const CandidateDisplayState& state) {
    if (state.items.empty()) {
        Hide();
        return;
    }
    if (!IsVisible()) {
        Show(state, m_lastCaretRect);
        return;
    }
    m_state = state;
    m_hoverIndex = -1;
    RecalculateAndPosition(m_lastCaretRect);
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);
}

void CandidateWindow::Hide() {
    m_hoverIndex = -1;
    if (m_hwnd && IsWindow(m_hwnd)) {
        ShowWindow(m_hwnd, SW_HIDE);
    }
}

bool CandidateWindow::IsVisible() const {
    return m_hwnd && IsWindow(m_hwnd) && IsWindowVisible(m_hwnd);
}

void CandidateWindow::Destroy() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        DestroyWindow(m_hwnd);
    }
    m_hwnd = nullptr;
}

void CandidateWindow::RecalculateAndPosition(const RECT& caretRect) {
    POINT anchor{caretRect.left, caretRect.bottom};
    if (caretRect.left == 0 && caretRect.top == 0 && caretRect.right == 0 && caretRect.bottom == 0) {
        GetCursorPos(&anchor);
    }
    m_dpi = QueryDpiForPoint(anchor);

    m_padX = Scale(10);
    m_padY = Scale(6);
    m_headerHeight = Scale(26);
    m_itemHeight = Scale(30);

    HDC hdc = GetDC(m_hwnd);
    HFONT itemFont = CreateUiFont(Scale(16), FW_NORMAL);
    HFONT idxFont = CreateUiFont(Scale(13), FW_SEMIBOLD);
    HFONT headerFont = CreateUiFont(Scale(13), FW_SEMIBOLD);

    int maxRowWidth = Scale(138);
    if (hdc) {
        HGDIOBJ oldFont = SelectObject(hdc, headerFont);
        SIZE hdrSz{};
        if (!m_state.headerText.empty()) {
            GetTextExtentPoint32W(hdc, m_state.headerText.c_str(),
                                  static_cast<int>(m_state.headerText.size()), &hdrSz);
        }
        SIZE badgeSz{};
        if (!m_state.badgeText.empty()) {
            GetTextExtentPoint32W(hdc, m_state.badgeText.c_str(),
                                  static_cast<int>(m_state.badgeText.size()), &badgeSz);
        }
        int headerNeeded = m_padX * 2 + hdrSz.cx + (badgeSz.cx > 0 ? badgeSz.cx + Scale(24) : 0);
        maxRowWidth = std::max(maxRowWidth, headerNeeded);

        SelectObject(hdc, itemFont);
        for (const auto& item : m_state.items) {
            SIZE sz{};
            GetTextExtentPoint32W(hdc, item.c_str(), static_cast<int>(item.size()), &sz);
            int rowW = m_padX * 2 + Scale(28) + sz.cx + Scale(14);
            maxRowWidth = std::max(maxRowWidth, rowW);
        }
        SelectObject(hdc, oldFont);
        ReleaseDC(m_hwnd, hdc);
    }

    DeleteObject(itemFont);
    DeleteObject(idxFont);
    DeleteObject(headerFont);

    int winW = std::min(maxRowWidth, Scale(360));
    int winH = m_headerHeight + m_padY * 2 +
               static_cast<int>(m_state.items.size()) * m_itemHeight;

    HMONITOR hMon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT workArea{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        workArea = mi.rcWork;
    }

    int gap = Scale(6);
    int x = anchor.x;
    int y = anchor.y + gap;

    // Flip above caret if overflowing the bottom of the monitor work area.
    if (y + winH > workArea.bottom) {
        int topRef = (caretRect.top != 0 || caretRect.bottom != 0) ? caretRect.top : anchor.y;
        int aboveY = topRef - winH - gap;
        if (aboveY >= workArea.top) {
            y = aboveY;
        } else {
            y = std::max(workArea.top, workArea.bottom - winH);
        }
    }
    if (x + winW > workArea.right) {
        x = std::max(workArea.left, workArea.right - winW);
    }
    if (x < workArea.left) {
        x = workArea.left;
    }

    SetWindowPos(
        m_hwnd, HWND_TOPMOST, x, y, winW, winH,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
}

int CandidateWindow::HitTestRow(int y) const {
    int listTop = m_headerHeight + m_padY;
    if (y < listTop || m_itemHeight <= 0) return -1;
    int idx = (y - listTop) / m_itemHeight;
    if (idx >= 0 && idx < static_cast<int>(m_state.items.size())) {
        return idx;
    }
    return -1;
}

void CandidateWindow::Paint(HDC hdc) {
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

    Palette pal = GetThemePalette(IsDarkModeEnabled());

    // Fill background
    HBRUSH bgBrush = CreateSolidBrush(pal.bg);
    FillRect(memDC, &rc, bgBrush);
    DeleteObject(bgBrush);

    // Header band
    RECT hdrRc{0, 0, w, m_headerHeight};
    HBRUSH hdrBrush = CreateSolidBrush(pal.headerBg);
    FillRect(memDC, &hdrRc, hdrBrush);
    DeleteObject(hdrBrush);

    // Header divider line
    HPEN divPen = CreatePen(PS_SOLID, 1, pal.divider);
    HGDIOBJ oldPen = SelectObject(memDC, divPen);
    MoveToEx(memDC, 0, m_headerHeight - 1, nullptr);
    LineTo(memDC, w, m_headerHeight - 1);
    SelectObject(memDC, oldPen);
    DeleteObject(divPen);

    SetBkMode(memDC, TRANSPARENT);

    HFONT headerFont = CreateUiFont(Scale(13), FW_SEMIBOLD);
    HFONT badgeFont = CreateUiFont(Scale(11), FW_SEMIBOLD);
    HFONT idxFont = CreateUiFont(Scale(13), FW_SEMIBOLD);
    HFONT itemFont = CreateUiFont(Scale(16), FW_NORMAL);

    // Draw header label
    HGDIOBJ oldFont = SelectObject(memDC, headerFont);
    SetTextColor(memDC, m_state.isAssociation ? pal.selectAccent : pal.headerText);
    RECT hdrTextRc{m_padX, 0, w - m_padX, m_headerHeight};
    DrawTextW(memDC, m_state.headerText.c_str(), -1, &hdrTextRc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Draw optional right badge (e.g. "Tab", "預覽", "1/2")
    if (!m_state.badgeText.empty()) {
        SelectObject(memDC, badgeFont);
        SIZE bSz{};
        GetTextExtentPoint32W(memDC, m_state.badgeText.c_str(),
                              static_cast<int>(m_state.badgeText.size()), &bSz);
        int bw = bSz.cx + Scale(10);
        int bh = Scale(18);
        RECT badgeRc{
            w - m_padX - bw,
            (m_headerHeight - bh) / 2,
            w - m_padX,
            (m_headerHeight + bh) / 2
        };
        FillRoundRect(memDC, badgeRc, Scale(6), pal.badgeBg);
        SetTextColor(memDC, pal.badgeText);
        DrawTextW(memDC, m_state.badgeText.c_str(), -1, &badgeRc,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    // Draw candidate rows
    int rowTop = m_headerHeight + m_padY;
    int radius = Scale(6);
    int insetX = Scale(5);

    for (int i = 0; i < static_cast<int>(m_state.items.size()); ++i) {
        RECT rowRc{insetX, rowTop + i * m_itemHeight, w - insetX, rowTop + (i + 1) * m_itemHeight};
        bool selected = (i == m_state.selectedIndex);
        bool hovered = (!selected && i == m_hoverIndex);

        if (selected) {
            RECT pillRc{rowRc.left, rowRc.top + Scale(1), rowRc.right, rowRc.bottom - Scale(1)};
            FillRoundRect(memDC, pillRc, radius, pal.selectBg);
            RECT accentBar{
                pillRc.left + Scale(2),
                pillRc.top + Scale(5),
                pillRc.left + Scale(5),
                pillRc.bottom - Scale(5)
            };
            FillRoundRect(memDC, accentBar, Scale(2), pal.selectAccent);
        } else if (hovered) {
            RECT pillRc{rowRc.left, rowRc.top + Scale(1), rowRc.right, rowRc.bottom - Scale(1)};
            FillRoundRect(memDC, pillRc, radius, pal.hoverBg);
        }

        // Index number 1-9
        wchar_t numBuf[4] = {};
        numBuf[0] = static_cast<wchar_t>(L'1' + i);
        SelectObject(memDC, idxFont);
        SetTextColor(memDC, selected ? pal.selectAccent : pal.indexText);
        RECT numRc{rowRc.left + Scale(10), rowRc.top, rowRc.left + Scale(28), rowRc.bottom};
        DrawTextW(memDC, numBuf, 1, &numRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Candidate text
        SelectObject(memDC, itemFont);
        SetTextColor(memDC, pal.text);
        RECT txtRc{rowRc.left + Scale(28), rowRc.top, rowRc.right - Scale(8), rowRc.bottom};
        DrawTextW(memDC, m_state.items[i].c_str(), -1, &txtRc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    // Subtle outer border
    HBRUSH borderBrush = CreateSolidBrush(pal.border);
    FrameRect(memDC, &rc, borderBrush);
    DeleteObject(borderBrush);

    SelectObject(memDC, oldFont);
    DeleteObject(headerFont);
    DeleteObject(badgeFont);
    DeleteObject(idxFont);
    DeleteObject(itemFont);

    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDC);
}

LRESULT CALLBACK CandidateWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    CandidateWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<CandidateWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<CandidateWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (self) {
                self->Paint(hdc);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE:
            if (self) {
                if (!self->m_trackingMouse) {
                    TRACKMOUSEEVENT tme{};
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_LEAVE;
                    tme.hwndTrack = hwnd;
                    TrackMouseEvent(&tme);
                    self->m_trackingMouse = true;
                }
                int y = static_cast<short>(HIWORD(lParam));
                int hit = self->HitTestRow(y);
                if (hit != self->m_hoverIndex) {
                    self->m_hoverIndex = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;

        case WM_MOUSELEAVE:
            if (self) {
                self->m_trackingMouse = false;
                if (self->m_hoverIndex != -1) {
                    self->m_hoverIndex = -1;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;

        case WM_LBUTTONDOWN:
            if (self) {
                int y = static_cast<short>(HIWORD(lParam));
                int hit = self->HitTestRow(y);
                if (hit >= 0 && self->m_onItemClicked) {
                    self->m_onItemClicked(hit);
                }
            }
            return 0;

        case WM_DPICHANGED:
            if (self) {
                self->m_dpi = HIWORD(wParam);
                self->RecalculateAndPosition(self->m_lastCaretRect);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace cangjie
