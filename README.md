# 辦公日曆表產生器（office-calendar）

匯入「政府行政機關辦公日曆表」CSV，產生美化的年度行事曆（HTML／PDF，A4 橫向兩頁），並可直接在程式內檢視。
單一執行檔（Windows 10/11 x64），不需安裝，程式本身不含任何網路功能。

## 功能

- 每年手動匯入 CSV（UTF-8 或 Big5），完整檢查後才保存
- 頁籤依序為「行事曆」（啟動時顯示）、「行事曆預覽」、「排程」
- 程式內「行事曆預覽」：上半年／下半年，隨視窗大小等比例縮放
- 匯出 HTML、PDF（檔名如 `116年行事曆.pdf`），或以瀏覽器預覽
- 月曆格子標示節日名稱、農曆日期、月大小（含閏月）與二十四節氣
- 每日／每週排程匯出、系統匣駐留、開機自動啟動
- 命令列匯出

## 快速開始

1. 執行 `office-calendar_x64.exe`。
2. 在「行事曆」頁按「匯入 CSV」。
3. 切到「行事曆預覽」頁檢視，或在「行事曆」頁按「匯出 PDF」／「匯出 HTML」。

PDF 匯出與程式內預覽使用 Windows 內建的 Microsoft Edge；若缺少，程式會提示安裝指令 `winget install Microsoft.Edge`。

## 文件

- [使用說明](docs/usage.md)
- [建置、簽章、檢查、發佈與更新紀錄](docs/build.md)

## 下載檔案驗證

發佈頁附有 `office-calendar_x64.exe.sha256`。在命令提示字元執行：

```
certutil -hashfile office-calendar_x64.exe SHA256
```

執行檔以自簽憑證簽章，Windows 會顯示「未受信任的根憑證」，屬預期情形；請以 SHA-256 核對檔案。
