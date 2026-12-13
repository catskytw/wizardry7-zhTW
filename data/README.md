# 翻譯資料

**這個資料夾不是 MIT 授權。** 譯文以 [wicanr2/wizardry7-cht](https://github.com/wicanr2/wizardry7-cht)（作者 wicanr2 / Wang Chun-Yu）為底，沿用其 **RRSAL-1.0**：限非商業使用，須保留授權全文、註明作者與來源、標示修改。授權全文見 [LICENSE-RRSAL-1.0.md](LICENSE-RRSAL-1.0.md)。

授權條款指定標示的原始出處：<https://github.com/wicanr2/psychic_war_cht>

## 對原譯文做過的修改

這是修改版，由 wizardry7-zhTW 專案貢獻者修改，並非原作者發行或認可。

- 劇情文字重新潤稿（約 1,400 段改寫），通讀兩遍並修正連貫性。
- 補上物品、怪物、技能、法術、戰鬥訊息等原專案沒有的詞和整句翻譯。
- 專有名詞統一（例如 Dracon 龍人、Rawulf 犬人、Holy Work 聖典、Thaumaturgy 魔法學）。
- 轉成本外掛的格式。劇情表改以「訊息位置」指向遊戲文字，不附遊戲的英文劇本。

## 檔案

| 檔案 | 內容 |
|---|---|
| `story.idx` | 劇情。每行「位置<Tab>中文」；位置是 `訊息編號:起點:長度`（以該訊息的英數字計），多段用 `+` 相接。`*` 是遊戲執行時填入名稱的位置，中文用 `{1}`～`{3}` 代入；`=` 開頭的行是可填入的名稱 |
| `signs.txt` | 門牌招牌。每行「訊息編號<Tab>中文」，`\|` 表示換行 |
| `dict.txt` | 選單、物品、怪物等詞彙。每行「畫面上的英文<Tab>中文」 |
| `combat.txt` | 戰鬥訊息的整句句型 |
| `config.ini` | 安裝後的預設設定（不是翻譯資料，MIT） |

要修劇情譯文，只改 `story.idx` 每行 Tab 後面的中文。想對照英文，用你自己的遊戲跑 `python tools/show_story.py <遊戲資料夾>`；輸出含遊戲劇本，**請不要提交上來**。
