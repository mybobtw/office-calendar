# 建置、簽章、檢查與發佈

## 需求

- Visual Studio（或 Build Tools）的 MSVC x64 工具與 Windows SDK（含 C++/WinRT 標頭）
- 重新產生農曆資料表時另需「C++/CLI 支援」元件

```
winget install Microsoft.VisualStudio.2022.BuildTools --override "--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --passive"
```

## 建置指令（命令提示字元）

| 指令 | 用途 |
|---|---|
| `build.bat` | 產生 `build\office-calendar_x64.exe` 與 `.sha256` |
| `build.bat test` | 核心邏輯測試（含與基準 HTML 逐位元組比對） |
| `build.bat lint` | MSVC `/analyze` |
| `build.bat audit` | 檢查 x64、靜態 CRT、禁止的匯入；匯入清單存 `build\imports.txt` |
| `build.bat guitest` | 實際操作介面的整合測試（以 `build\guitest_data` 中的執行檔複本進行，不碰 `build\` 的 XML） |
| `build.bat icon` | 由 `src\logo.webp` 重新產生 `src\app.ico`（需系統 WEBP 解碼器） |
| `build.bat lunar` | 由 .NET `ChineseLunisolarCalendar` 重新產生 `src\lunar_table.inc` 並逐日比對 |

`build.bat` 會設定 `VSCMD_SKIP_SENDTELEMETRY=1`，避免 Visual Studio 環境指令稿啟動額外的命令殼層。

未安裝 .NET Framework SDK 時沒有 `mscoree.lib`，`build.bat lunar` 會以 `lib.exe` 產生所需的匯入程式庫（僅建置工具使用）。

版本號（檔案版本與產品版本）為建置時間 `YYYYMMDD_HHMMSS`，輸出檔名固定。

## 原始碼配置

| 路徑 | 內容 |
|---|---|
| `src\calendar.*` | CSV、農曆、節氣、HTML |
| `src\export.*` | 檔案寫入、Edge 匯出 PDF、PNG |
| `src\preview.*` | 以 Windows.Data.Pdf 將 PDF 轉成圖片（預覽與 PNG） |
| `src\watermark.*` | 底圖驗證（WIC）與嵌入 |
| `src\store.*` | XML 資料檔（XmlLite） |
| `src\main.cpp` | 介面版面、命令列 |
| `src\ui.*` | DPI 縮放、字型、色彩、雙緩衝、圓角面板與自繪控制項（GDI+），含底圖縮圖格狀清單 |
| `src\bobtw-logo.png` | 版權頁標誌（併入執行檔資源） |
| `src\app.manifest` | 宣告 Per-Monitor V2 DPI 感知（建置時併入執行檔資訊清單） |
| `src\tools\` | 建置工具（圖示、農曆資料表） |
| `src\tests\` | 測試與測試資料 |

## 簽章

將自己的程式碼簽章憑證放在 `CurrentUser\My` 憑證存放區，然後：

```
set SIGN_SHA1=<憑證指紋>
build.bat
```

目前使用自簽憑證（私鑰不可匯出），未加時間戳記（避免連線外部服務），因此憑證到期後簽章即失效。
自簽憑證不在受信任根目錄中，`signtool verify /pa /v <exe>` 只會回報根憑證不受信任。
憑證、私鑰與機敏檔案不得加入版本庫（`.gitignore` 已排除常見副檔名）。

## 檢查碼

`build.bat` 於簽章後以 `certutil` 產生 `build\office-calendar_x64.exe.sha256`。

## 安全檢查（木馬行為）

- 程式沒有任何網路程式碼；`build.bat audit` 確認未匯入網路、程式注入、鍵盤攔截相關函式
- 寫入範圍僅限：執行檔資料夾中的 XML 資料檔、`%APPDATA%\office-calendar\`、使用者指定的匯出資料夾、系統暫存資料夾；不寫入登錄機碼，不常駐背景
- 唯一啟動的外部程式是 Microsoft Edge（無介面模式匯出 PDF，停用擴充功能與背景連線，隨工作物件一併結束），以及使用者按下按鈕或連結時由系統開啟預覽檔、資料夾，或版權頁的四個固定網址 `https://data.gov.tw/license`、`https://data.gov.tw/dataset/14718`、`https://web.ija.one`、`https://github.com/mybobtw`（由預設瀏覽器連線，程式本身不連網）
- 可用 Defender 掃描：

```
"%ProgramFiles%\Windows Defender\MpCmdRun.exe" -Scan -ScanType 3 -File <exe 完整路徑> -DisableRemediation
```

## 發佈

1. 工作目錄乾淨並已提交。
2. 設定 `SIGN_SHA1` 後執行 `build.bat`，再執行 `build.bat audit`、Defender 掃描與 `signtool verify /pa /v`。
3. 建立 GitHub Release，附上 `build\office-calendar_x64.exe` 與 `.sha256`（不得附上 `build\` 中的 XML，內含使用者資料），標籤使用檔案版本號。

## 更新紀錄

### 第九版（`20261224_165312`）

- 底圖張數限 0、1、2、3、4、6、12；第 m 個月用第 `(m-1) % 張數` 張，預覽、PNG、HTML、PDF 與命令列的 12 個月全部填滿
- 匯入後合計張數不符時整批不匯入並說明；移除圖片或舊資料造成的 5、7–11 張照樣重覆套用，卡片以紅字提醒
- 清單與縮圖標示每張圖涵蓋的全部月份；每張圖在 HTML／PDF 中只嵌一次

### 測試修正（不重建執行檔，`v20261224_142330` 不變；已推送）

- 介面測試的拖曳自動捲動偶發失敗 3 項：測試以訊息送入拖曳座標，但實體游標停在測試視窗上時，系統另外送出實體位置的 `WM_MOUSEMOVE`，蓋掉送入的座標
- 測試改為讓實體游標跟著送入的座標，等待期間固定在原位；檢查項目不變。執行 `build.bat guitest` 期間請勿操作滑鼠

### 第八版（`20261224_142330`）

- 版權頁加入完整顯名聲明（與 README 逐字相同），授權條款網址 https://data.gov.tw/license 可點按；長句自動換行
- 版權頁版面收緊以容納新增內容；最小視窗大小不變（用戶區 680×620）

### 第七版（`20261224_135108`）

- 版權頁「資料說明」載明行事曆 CSV 資料版權屬中華民國政府，由行政院人事行政總處提供與維護，依政府資料開放授權條款－第1版
- 資料來源網址 https://data.gov.tw/dataset/14718 可點按，也可用鍵盤操作；程式本身仍不連網下載
- 程式改採 MIT License（新增根目錄 `LICENSE`，不含政府資料與 bob.tw 標誌），取代原授權說明

### 第六版（`20261224_123104`）

- 縮圖檢視自適應：依清單區大小與張數選出欄列數，縮圖隨視窗放大縮小並重新排列
- 匯出改用「另存新檔」：可指定資料夾與檔名（預設 `<民國年>年行事曆`）；PNG 為 `<檔名>_1.png`、`_2.png`

### 第五版（`20261224_114007`）

- 按「匯出 PNG／HTML／PDF」後先選擇匯出位置；同名檔案先詢問是否覆寫
- 匯出完成顯示寫出的檔案並可開啟資料夾；失敗顯示原因與已寫出的部分
- 「版權」頁加入作者、授權說明、專案網址（可點按）與 bob.tw 標誌；移除「版權所有」字樣
- 底圖清單新增縮圖檢視（預設），可切換回清單；XML `settings` 增加 `wmView`

### 第四版（`20261224_110033`）

- 底圖可匯入最多 12 張（多選，依檔名自然順序），在「匯入」頁以滑鼠拖曳或上移、下移調整順序，可移除或全部移除，依清單順序套用 1 月起各月；只有 1 張時套用全部月份
- 單張上限 20 MB、合計上限 60 MB
- XML 的 `watermark` 改為多個 `image` 子元素；舊版單張格式可直接載入（新版存檔後舊版程式無法讀取底圖）
- 命令列 `--watermark` 可重複，最多 12 次
- 新增第四個頁籤「注意事項」，列出底圖圖檔需求與建議
- 新增第五個頁籤「版權」；檔案資訊的版權字串改為 `Copyright © 2026 office-calendar`
- 程式標誌與圖示改用新圖樣（`src\logo.webp`）
- 視窗最小用戶區高度改為 620

### 第三版（`20261224_101313`）

- 介面改版：基準字型 14px、圓角面板與加大間距、按鈕／下拉選單／頁籤四種狀態（未選取頁籤以頁籤色框線與文字呈現，與停用灰色區分）、反鋸齒與雙緩衝、支援高 DPI（匯出的行事曆內容不變）
- 匯入與匯出分成不同頁籤，順序為「匯入」「預覽」「匯出」
- 底圖限日期格線內且不裁切（置中為預設，舊的「填滿」改為置中，另有「拉伸填滿」）；重複執行時顯示提醒
- 移除舊版 `%APPDATA%` 資料的自動轉入：沒有 XML 時程式為空白
- 新增 PNG 匯出（兩張，A4 橫向 200 dpi）；命令列 `--export` 一併寫出 PNG；結束代碼 5 表示只有 PNG 失敗

### 第二版

- 新增底圖（浮水印）：匯入、移除、不透明度、置中／拉伸填滿；命令列 `--watermark`、`--opacity`
- 資料與設定改存與執行檔同主檔名的 XML，舊版 ini／CSV 自動轉入（第三版起移除）
- 預覽可選每頁 1、3、6、12 個月
- 移除排程、系統匣與開機自動啟動；關閉視窗即結束程式

### 首版

- 匯入 CSV、程式內預覽、匯出 HTML／PDF、排程、系統匣、開機自動啟動、命令列匯出
- 頁籤順序調整為「行事曆」在前
