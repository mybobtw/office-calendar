# 辦公日曆表產生器（office-calendar）

匯入「政府行政機關辦公日曆表」CSV，產生美化的年度行事曆（PNG／HTML／PDF，A4 橫向兩頁），並可直接在程式內檢視。
單一執行檔（Windows 10/11 x64），不需安裝，程式本身不含任何網路功能。

## 功能

- 每年手動匯入 CSV（UTF-8 或 Big5），完整檢查後才保存
- 頁籤依序為「匯入」（啟動時顯示）、「預覽」、「匯出」、「注意事項」、「版權」
- 程式內「預覽」：每頁 1、3、6 或 12 個月，可前後翻頁，隨視窗大小等比例縮放
- 可匯入圖檔作為年曆底圖（浮水印）：張數為 0、1、2、3、4、6 或 12，依序重覆填滿 12 個月（第 m 個月用第 `(m-1) % 張數` 張，序號自 0 起）；以縮圖或清單檢視，以滑鼠拖曳或上移／下移調整順序，套用於預覽、PNG、HTML 與 PDF
- 匯入資料與設定存於與執行檔同主檔名的 XML
- 匯出 PNG（兩張）、HTML、PDF（檔名如 `116年行事曆.pdf`；匯出時可指定資料夾與檔名，完成後提醒），或以瀏覽器預覽
- 月曆格子標示節日名稱、農曆日期、月大小（含閏月）與二十四節氣
- 命令列匯出

## 快速開始

1. 執行 `office-calendar_x64.exe`。
2. 在「匯入」頁按「匯入 CSV」。
3. 在「預覽」頁檢視。
4. 在「匯出」頁按「匯出 PNG」／「匯出 HTML」／「匯出 PDF」。

PNG、PDF 匯出與程式內預覽使用 Windows 內建的 Microsoft Edge；若缺少，程式會提示安裝指令 `winget install Microsoft.Edge`。

## 文件

- [專案彙整](docs/summary.md)
- [異動紀錄](docs/changelog.md)
- [使用說明](docs/usage.md)
- [建置、簽章、檢查、發佈與更新紀錄](docs/build.md)

## 作者與授權

- 作者：嘸用
- 授權說明：本程式採用 MIT License（全文見根目錄 `LICENSE`；不含政府資料與 bob.tw 標誌）
- 歡迎推廣 https://web.ija.one（非授權條件）
- 專案網址：https://github.com/mybobtw

### 行事曆資料

行事曆 CSV 資料「中華民國政府行政機關辦公日曆表」版權屬中華民國政府，由行政院人事行政總處提供與維護，不在 MIT License 範圍內（含 `src/tests/data` 的測試資料與由其產生的內容）。

來源：政府資料開放平臺 https://data.gov.tw/dataset/14718 。

顯名聲明：

> 行政院人事行政總處 2026 年「中華民國政府行政機關辦公日曆表」（116 年版）
> 此開放資料依政府資料開放授權條款（Open Government Data License）進行公眾釋出，使用者於遵守本條款各項規定之前提下，得利用之。
> 政府資料開放授權條款：https://data.gov.tw/license

## 下載檔案驗證

發佈頁附有 `office-calendar_x64.exe.sha256`。在命令提示字元執行：

```
certutil -hashfile office-calendar_x64.exe SHA256
```

執行檔以自簽憑證簽章，Windows 會顯示「未受信任的根憑證」，屬預期情形；請以 SHA-256 核對檔案。
