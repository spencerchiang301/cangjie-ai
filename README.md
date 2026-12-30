# 倉頡 AI (`cangjie-ai`)

一款專為 **macOS 與 Windows 10/11** 打造的**本地智慧倉頡三代／五代雙兼容輸入法**（共用 Rust 核心引擎與碼表詞庫 ＋ macOS Swift `InputMethodKit`／Windows C++ `TSF` 原生前端）。

**免連網、零延遲、越打越順手**——開箱即相容 macOS／Windows 內建倉頡三代與倉頡五代拆碼，自帶繁中常用詞聯想，還會自動學習你的重碼選字習慣與個人常用詞組；並預留選用的本地 Ollama AI 補全介面。

---

## 為什麼用「倉頡 AI」？（與系統內建倉頡的差別）

| 能力 | macOS 內建倉頡 | 倉頡 AI (`cangjie-ai`) |
| :--- | :---: | :---: |
| 倉頡三代＋五代雙兼容（完整 20,992 漢字、無亂碼豆腐塊） | 僅三代 | ✓（三代／五代皆可打，自動過濾缺字方框） |
| 個人同碼重碼記憶（常選字自動排第 1） | 有限 | ✓ 即時學習（`code_choices`） |
| 前後字語境排序（依前字自動推最合理重碼） | — | ✓ 即時 Bigram 語境加權 |
| 2～6 字個人詞組自動學習（公司名／人名／口頭禪） | — | ✓ 打過 1～2 次就記住，下次按 `Tab` 補完 |
| 打完字自動聯想下一詞（不打擾正常打字） | — | ✓ 支援 `Tab`、`1–9`、`↓/↑ + Tab` |
| 前綴預覽快選（打 2～4 碼提前選字） | — | ✓ |
| 打錯碼防呆（不送出字根垃圾） | ✓ | ✓ |
| 100% 本地離線、隱私不上雲 | ✓ | ✓（SQLite 存本機） |

---

## 安裝方式（支援 macOS 13+，Apple Silicon 與 Intel Mac）

### 方法一：直接下載安裝檔（推薦，免裝任何開發工具）

1. 前往本專案的 [**Releases 頁面**](https://github.com/spencerchiang301/cangjie-ai/releases) 下載最新版的 `CangJieIM-vX.Y.Z-universal.dmg`。
2. 雙擊打開 DMG，雙擊裡面的 **`點我安裝.command`**，等待顯示「安裝完成」即可。
   - 若偏好手動安裝：把 DMG 裡的 `CangJieIM.app` 複製到 `~/Library/Input Methods/`（在 Finder 按 `Cmd + Shift + G` 輸入路徑即可前往）。
3. **在系統設定啟用輸入法**：
   - 打開 **系統設定 → 鍵盤 → 文字輸入 →「編輯⋯」→ 左下角「+」**
   - 左欄選 **繁體中文** → 右欄選 **倉頡 AI** → 點 **加入**
   - 如果「系統設定」清單沒有立刻出現，**登出再登入**一次即可看到。

> **macOS 安全性提示處理**：  
> 本專案目前為開源社群免費發佈版本（未經付費 Apple Developer 公證），第一次打開或啟用若出現「無法驗證開發者」或無法點擊 `點我安裝.command`，可在終端機執行一次解除隔離：
> ```bash
> xattr -cr ~/Library/Input\ Methods/CangJieIM.app
> ```

---

### 方法二：從原始碼一鍵編譯安裝（免 Apple 開發者帳號）

只需安裝兩樣免費工具（不需要 15GB 的完整 Xcode）：
- **Rust**：`curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh`
- **Xcode Command Line Tools**：`xcode-select --install`

接著在終端機執行：

```bash
git clone https://github.com/spencerchiang301/cangjie-ai.git
cd cangjie-ai
bash install-macos.sh
```

腳本會自動編譯 Rust 引擎與 macOS App、內嵌所有詞庫並完成本機簽名與登錄。  
安裝完成後會產生**完全獨立的 `~/Library/Input Methods/CangJieIM.app`**，你可以直接刪掉下載的原始碼資料夾，完全不影響日常使用。

---

## 安裝方式（Windows 10 / 11，支援 64 位元與 32 位元應用程式）

### 方法一：直接下載安裝檔（推薦，免裝任何開發工具）

1. 前往本專案的 [**Releases 頁面**](https://github.com/spencerchiang301/cangjie-ai/releases) 下載最新版的 **`CangJieAI-Setup.exe`**。
2. 執行安裝程式並依指示完成安裝（會自動登錄 x64／x86 原生 TSF 輸入法、設定 AppContainer 權限並啟動本地引擎 `cangjie-daemon.exe`）。
3. 按 **`Win + Space`** 切換至 **倉頡 AI** 即可開始輸入（點擊工作列 **`倉`／`英`** 圖示或單按 **`Shift`** 可切換中／英文模式）。

### 方法二：從原始碼一鍵編譯安裝

需先安裝免費的 [Rust (MSVC)](https://rustup.rs)、[CMake](https://cmake.org/) 與 Visual Studio Build Tools（C++ 桌面開發），接著在 PowerShell 執行：

```powershell
git clone https://github.com/spencerchiang301/cangjie-ai.git
cd cangjie-ai
powershell -ExecutionPolicy Bypass -File .\install-windows.ps1
```

移除（預設保留個人記憶庫 `%LOCALAPPDATA%\cangjie-ai\memory.db`）：

```powershell
# 移除輸入法（保留個人記憶庫）
powershell -ExecutionPolicy Bypass -File .\uninstall-windows.ps1

# 連同個人記憶庫一併刪除
powershell -ExecutionPolicy Bypass -File .\uninstall-windows.ps1 -Purge
```

（若要自行打包 `CangJieAI-Setup.exe`，安裝 Inno Setup 6 後執行 `iscc platforms\windows\installer\CangJieAI.iss` 即可。）

---

## 怎麼使用？（快速上手指南）

切換到選單列的 **`倉`（倉頡 AI）** 後即可開始輸入：

### 1. 一般倉頡打字
- 輸入 `a`–`z` 倉頡碼（最多 5 碼），游標處會即時顯示倉頡字根（如 `ab` → `日月`）。
- 按 **`Space`** 或 **`Enter`** 送出第 1 個候選字；按 **`1`–`9`** 或 **`↓/↑` + `Tab`/`Enter`** 選擇其他候選字。
- **重碼自動學習**：假設某個碼的第 2 個字才是你常打的，選一次之後，下次它就會自動往前排。
- **打錯碼保護**：如果不小心打錯碼（沒有精確符合的字），按 `Space`／`Enter` 只會響一聲並清空字根，不會把字根送進文章。

### 2. 打完自動聯想（最省力的核心功能）
每當你送出一個中文字後，候選窗會自動浮出最常接在後面的詞組，例如：
- 打完 **`沒`** → 自動浮出 `1.有  2.關係  3.問題  4.辦法  5.什麼`
- 打完 **`今`** → 自動浮出 `1.天  2.年  3.晚  4.日  5.天晚上`

這時候你有 4 種直覺操作：
- **直接用第 1 個聯想**：按 **`Tab`** 立刻補上。
- **挑選第 2～9 個聯想**：按數字鍵 **`1`–`9`**，或按 **`↓` / `↑`** 移到想要的那一列，再按 **`Tab`**（或 **`Enter`**）補上。
- **不想用聯想、繼續打字**：直接繼續敲下一個倉頡字母（或按 `Space`、`Backspace`），聯想會自動消退，完全不擋路。
- **在聊天室防誤送**：聯想視窗開著時直接按 **`Enter`**（沒先按方向鍵）只會關閉聯想視窗，**不會誤把半句話送出聊天室**；再按一次 `Enter` 才會真的送出／換行。

### 3. 自動學習你的個人詞組
不需要手動造詞！只要你正常把常用詞（例如專案名稱、同事名字、習慣用語如「倉頡輸入法」、「沒問題我馬上處理」）連續打過 1～2 次，系統就會自動記住 2～6 字詞組與前後字搭配：
- 下次只打頭 1～2 個字，後面就會自動出現在聯想第一順位，按 **`Tab`** 一鍵完成。
- 你自己打過的詞組優先權永遠高於內建詞庫。

### 4. 前綴預覽快選
打到 2 碼以上但還沒打完完整 5 碼（尚無精確對應字）時，候選窗會預覽可能的前綴常用字；如果已經看到你要的字，可以直接按 **`Tab`** 或 **`1`–`9`** 提前上屏。

### 5. 全形標點符號
未組字時直接按鍵盤標點，即可輸入對應的繁體中文全形標點：

| 鍵盤按鍵 | `,` | `.` | `?` | `!` | `:` | `;` | `(` | `)` | `[` | `]` | `\` |
| :--- | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: |
| **輸出標點** | `，` | `。` | `？` | `！` | `：` | `；` | `（` | `）` | `「` | `」` | `、` |

---

## 完整快捷鍵一覽

| 情境 | 按鍵 | 功能 |
| :--- | :--- | :--- |
| **組字中** | `a`–`z` | 輸入倉頡碼（最多 5 碼） |
| **組字中** | `Space` / `Enter` | 送出第 1 個（或方向鍵選中的）精確候選字；無符合碼則提示並清空 |
| **組字中** | `Tab` | 送出第 1 個（或方向鍵選中的）候選字，包含前綴預覽字 |
| **組字中** | `1`–`9` | 直接選擇第 N 個候選字 |
| **組字中** | `↑` / `↓` | 上下移動選取候選字 |
| **組字中** | `Backspace` | 刪除最後 1 碼 |
| **組字中** | `Esc` | 清除目前組字字根 |
| **聯想視窗開啟** | `Tab` | 補上第 1 個（或 `↑`/`↓` 選中的）聯想詞 |
| **聯想視窗開啟** | `1`–`9` | 選擇第 N 個聯想詞 |
| **聯想視窗開啟** | `↑` / `↓` + `Tab` / `Enter` | 移動並補上選中的聯想詞 |
| **聯想視窗開啟** | `Enter` / `Esc` | 關閉聯想視窗（不誤送出聊天訊息） |
| **聯想視窗開啟** | 任意字母 / `Space` / `Backspace` | 自動忽略聯想並繼續正常輸入 |
| **系統快捷鍵** | `Cmd` / `Ctrl` / `Opt` 組合鍵 | 完全放行，不攔截複製貼上等系統快捷鍵 |

---

## 選用：啟用本地 Ollama AI 句尾補全

預設為**純本地零延遲模式**（已包含完整詞頻學習、詞組記憶與繁中聯想，不需裝任何 AI 模型）。  
如果你想嘗試接上本機 [Ollama](https://ollama.com/) 模型做進階補全，只需建立設定檔：

```bash
cat > ~/Library/Application\ Support/cangjie-ai/config.env <<'EOF'
CANGJIE_OLLAMA_URL=http://127.0.0.1:11434
CANGJIE_OLLAMA_MODEL=qwen2.5:3b
EOF
```

重新切換一次輸入法（或在終端機 `pkill -x CangJieIM`）即可生效。

---

## 常見問題（FAQ）

**Q：裝完後在「系統設定 → 鍵盤 → (+)」找不到「倉頡 AI」？**  
A：請先完全關閉「系統設定」（`Cmd + Q`）重開再看一次；若仍未出現，**登出 macOS 再重新登入**即可讓系統重新掃描 `~/Library/Input Methods/`。

**Q：我的個人學習紀錄存在哪裡？換電腦可以備份嗎？**  
A：所有個人詞頻、重碼習慣與詞組記憶都存在單一 SQLite 檔案：  
- **macOS**：`~/Library/Application Support/cangjie-ai/memory.db`  
- **Windows**：`%LOCALAPPDATA%\cangjie-ai\memory.db`  

直接複製這個檔案到新電腦（甚至 macOS ↔ Windows 跨平台互通！）即可無痛轉移。全程 100% 儲存在本機，不會上傳任何資料。

**Q：怎麼更新到新版？**  
A：下載新版 DMG 重跑 `點我安裝.command`，或在原始碼目錄執行 `git pull && bash install-macos.sh` 即可原地升級，**個人記憶庫 `memory.db` 會完整保留**。

**Q：怎麼移除？**  
A：
```bash
# 移除輸入法（保留個人記憶庫 memory.db）
bash uninstall-macos.sh

# 連同個人記憶庫一併刪除
bash uninstall-macos.sh --purge
```
（若是透過 DMG 安裝，也可以直接刪除 `~/Library/Input Methods/CangJieIM.app` 並從系統設定鍵盤清單移除。）

---

## 專案架構

- `crates/core`：倉頡五代碼表解析與查詢引擎（Rust）
- `crates/memory`：SQLite 個人詞頻（`code_choices`、`char_freq`）、語境（`bigrams`）與 2～6 字詞組學習（`phrases`）
- `crates/daemon`：本機 IPC 伺服端（macOS 使用 Unix Socket；Windows 使用支援 AppContainer ACL 的 Named Pipe `\\.\pipe\cangjie-ai`）
- `crates/llm`：選用的 Ollama 補全客戶端
- `platforms/macos`：原生 Swift `InputMethodKit` 輸入法前端與內嵌 daemon 監控器（`CangJieIM.app`）
- `platforms/windows`：輕量 C++ Windows TSF COM DLL（x64／x86）、高 DPI 候選視窗與 Inno Setup 打包腳本（`CangJieAI-Setup.exe`）
- `data/`：倉頡五代碼表（`cangjie5.txt`）與繁中常用詞庫（`phrases_zh_hant.txt`）

---

## 致謝與授權

- 本專案程式碼與碼表全面以 [MIT License](LICENSE) 釋出，歡迎自由使用、修改與分享。
- 倉頡三代＋五代碼表（`data/cangjie5.txt`）整理自 [cangjie-system/rime-cangjie-integrated](https://github.com/cangjie-system/rime-cangjie-integrated)（MIT License，原著朱邦復、RIME 倉頡輸入法集成）。
