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
| `build.bat guitest` | 實際操作介面的整合測試（會暫時寫入再移除開機啟動機碼） |
| `build.bat icon` | 由 `book.svg` 重新產生 `src\app.ico` |
| `build.bat lunar` | 由 .NET `ChineseLunisolarCalendar` 重新產生 `src\lunar_table.inc` 並逐日比對 |

`build.bat` 會設定 `VSCMD_SKIP_SENDTELEMETRY=1`，避免 Visual Studio 環境指令稿啟動額外的命令殼層。

未安裝 .NET Framework SDK 時沒有 `mscoree.lib`，`build.bat lunar` 會以 `lib.exe` 產生所需的匯入程式庫（僅建置工具使用）。

版本號（檔案版本與產品版本）為建置時間 `YYYYMMDD_HHMMSS`，輸出檔名固定。

## 原始碼配置

| 路徑 | 內容 |
|---|---|
| `src\calendar.*` | CSV、農曆、節氣、HTML |
| `src\export.*` | 檔案寫入、Edge 匯出 PDF |
| `src\preview.*` | 以 Windows.Data.Pdf 顯示預覽 |
| `src\main.cpp` | 介面、系統匣、排程、命令列 |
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
- 寫入範圍僅限：`%APPDATA%\office-calendar\`、使用者指定的匯出資料夾、系統暫存資料夾、開機啟動機碼（使用者勾選時）
- 唯一啟動的外部程式是 Microsoft Edge（無介面模式匯出 PDF，停用擴充功能與背景連線，隨工作物件一併結束），以及使用者按下按鈕時由系統開啟預覽檔或資料夾
- 可用 Defender 掃描：

```
"%ProgramFiles%\Windows Defender\MpCmdRun.exe" -Scan -ScanType 3 -File <exe 完整路徑> -DisableRemediation
```

## 發佈

1. 工作目錄乾淨並已提交。
2. 設定 `SIGN_SHA1` 後執行 `build.bat`，再執行 `build.bat audit`、Defender 掃描與 `signtool verify /pa /v`。
3. 建立 GitHub Release，附上 `build\office-calendar_x64.exe` 與 `.sha256`，標籤使用檔案版本號。

## 更新紀錄

### 首版

- 匯入 CSV、程式內預覽、匯出 HTML／PDF、排程、系統匣、開機自動啟動、命令列匯出
