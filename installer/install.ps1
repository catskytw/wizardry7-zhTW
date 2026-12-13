# 巫術 VII 繁體中文化 安裝程式
# 做的事：在「你的 DOSBox 0.74-3 資料夾」裡把 SDL.dll 換成中文化外掛（原檔改名為 SDL_orig.dll），
# 放入 zhtw 資料夾、設定檔和啟動檔。遊戲資料夾裡的檔案一個都不會被修改（只會在需要時新增 DSAVANT 存檔資料夾）。
param(
    [string]$DosBox = '',     # DOSBox 0.74-3 的資料夾（有 DOSBox.exe 和 SDL.dll 的那個）
    [string]$Game = '',       # 巫術 VII 英文版的資料夾（有 DS.EXE 的那個）
    [switch]$Quiet            # 不問問題（測試用）
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$files = Join-Path $here 'files'
$ansi = [Text.Encoding]::Default      # DOSBox 與外掛讀設定檔用系統的 ANSI 碼頁，路徑裡有中文也能讀

function Stop-With($msg) { Write-Host ''; Write-Host "× $msg" -ForegroundColor Red; Write-Host ''; exit 1 }

function Pick-Folder($title) {
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $d = New-Object System.Windows.Forms.FolderBrowserDialog
        $d.Description = $title
        $d.ShowNewFolderButton = $false
        if ($d.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { return $d.SelectedPath }
        return ''
    } catch {
        return (Read-Host "$title（可把資料夾拖進這個視窗）").Trim('" ')
    }
}

function Is-32bit($path) {
    $b = [IO.File]::ReadAllBytes($path)
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    return [BitConverter]::ToUInt16($b, $pe + 4) -eq 0x14C
}

function Has-Text($path, $text) {
    $s = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($path))
    return $s.Contains($text)
}

Write-Host ''
Write-Host '=== 巫術 VII 繁體中文化 安裝 ===' -ForegroundColor Cyan
Write-Host ''

if (-not (Test-Path (Join-Path $files 'SDL.dll'))) { Stop-With '找不到 files\SDL.dll。請先把整個壓縮檔解開再執行安裝。' }

# ---- 1. DOSBox
if (-not $DosBox) {
    Write-Host '第 1 步：請選擇 DOSBox 0.74-3 的資料夾（裡面有 DOSBox.exe 和 SDL.dll）。'
    $DosBox = Pick-Folder '選擇 DOSBox 0.74-3 的資料夾（有 DOSBox.exe 和 SDL.dll）'
}
if (-not $DosBox) { Stop-With '沒有選擇資料夾，已取消。' }
$DosBox = (Resolve-Path -LiteralPath $DosBox).Path
$sdl = Join-Path $DosBox 'SDL.dll'
$orig = Join-Path $DosBox 'SDL_orig.dll'
if (-not (Test-Path (Join-Path $DosBox 'DOSBox.exe'))) { Stop-With "這個資料夾裡沒有 DOSBox.exe：$DosBox" }
if (-not (Test-Path $sdl)) {
    if (Test-Path (Join-Path $DosBox 'SDL2.dll')) { Stop-With '這是用 SDL2 的 DOSBox（例如 DOSBox-X、DOSBox Staging），本中文化只支援 DOSBox 0.74-3。' }
    Stop-With '找不到 SDL.dll。本中文化只支援 DOSBox 0.74-3（Windows 版）。'
}
$ours = Has-Text $sdl 'SDL_orig.'
if ($ours) {
    if (-not (Test-Path $orig)) { Stop-With 'SDL.dll 已是中文化外掛，但找不到 SDL_orig.dll，無法更新。請重新安裝 DOSBox 後再來。' }
    Write-Host '這個 DOSBox 已裝過中文化，這次會更新。'
} else {
    if (-not (Is-32bit $sdl)) { Stop-With '這個 DOSBox 是 64 位元版本；本中文化只支援 32 位元的 DOSBox 0.74-3。' }
    if (-not (Has-Text $sdl 'SDL_SetVideoMode')) { Stop-With '這個 SDL.dll 看起來不是 SDL 1.2，無法使用。' }
}

# ---- 2. 遊戲
if (-not $Game) {
    Write-Host ''
    Write-Host '第 2 步：請選擇巫術 VII 英文版的資料夾（裡面有 DS.EXE）。'
    $Game = Pick-Folder '選擇巫術 VII（Wizardry VII: Crusaders of the Dark Savant）英文版的資料夾（有 DS.EXE）'
}
if (-not $Game) { Stop-With '沒有選擇資料夾，已取消。' }
$Game = (Resolve-Path -LiteralPath $Game).Path.TrimEnd('\')
foreach ($n in 'DS.EXE', 'VBFONT0.VGA', 'MSG.DBS', 'SCENARIO.DBS') {
    if (-not (Test-Path (Join-Path $Game $n))) { Stop-With "遊戲資料夾裡找不到 $n：$Game`n請選有 DS.EXE 的那個資料夾。" }
}
$verified = (Get-Item (Join-Path $Game 'DS.EXE')).Length -eq 69206
if (-not $verified) {
    Write-Host ''
    Write-Host '注意：這份 DS.EXE 和我們測試過的版本（69206 位元組）不同。' -ForegroundColor Yellow
    Write-Host '中文化多半仍能運作，但小地圖或部分文字可能不正常。'
    if (-not $Quiet) {
        $a = Read-Host '要繼續安裝嗎？(Y/N)'
        if ($a -notmatch '^[Yy]') { Stop-With '已取消。' }
    }
}

# ---- 3. 動手
Write-Host ''
Write-Host '安裝中…'
if (-not $ours) {
    if (Test-Path $orig) { Move-Item -LiteralPath $orig -Destination ($orig + '.bak-' + (Get-Date -Format 'yyyyMMddHHmmss')) }
    Move-Item -LiteralPath $sdl -Destination $orig
}
Copy-Item -LiteralPath (Join-Path $files 'SDL.dll') -Destination $sdl -Force

$zh = Join-Path $DosBox 'zhtw'
New-Item -ItemType Directory -Force $zh | Out-Null
foreach ($n in 'dict.txt', 'story.idx', 'combat.txt', 'signs.txt') { Copy-Item -LiteralPath (Join-Path $files "zhtw\$n") -Destination $zh -Force }
$ini = Join-Path $zh 'config.ini'
if (Test-Path $ini) {
    $text = [IO.File]::ReadAllText($ini, $ansi)
    if ($text -match '(?m)^gamedir=.*$') { $text = $text -replace '(?m)^gamedir=.*$', ('gamedir=' + $Game.Replace('$', '$$')) }
    else { $text = "[overlay]`r`ngamedir=$Game`r`n" + $text }
} else {
    $text = ([IO.File]::ReadAllText((Join-Path $files 'zhtw\config.ini'), [Text.Encoding]::UTF8)) -replace '(?m)^gamedir=.*$', ('gamedir=' + $Game.Replace('$', '$$'))
}
[IO.File]::WriteAllText($ini, $text, $ansi)

# 設定檔：外掛需要 output=surface、scaler=none、aspect=false。cycles 與 prebuffer 是為了聲音不斷續（見說明文件）。
$conf = @"
[sdl]
fullscreen=false
output=surface
autolock=false
[render]
aspect=false
scaler=none
[cpu]
core=auto
cycles=fixed 10000
[mixer]
prebuffer=80
[autoexec]
mount c "$Game"
c:
ds
exit
"@
[IO.File]::WriteAllText((Join-Path $DosBox 'wiz7zh.conf'), $conf, $ansi)

$run = '@echo off' + "`r`n" + 'cd /d "%~dp0"' + "`r`n" + 'start "" DOSBox.exe -conf wiz7zh.conf -noconsole'
[IO.File]::WriteAllText((Join-Path $DosBox '啟動巫術7中文版.bat'), $run + "`r`n", [Text.Encoding]::ASCII)
[IO.File]::WriteAllText((Join-Path $DosBox '啟動巫術7中文版(全螢幕).bat'), $run + ' -fullscreen' + "`r`n", [Text.Encoding]::ASCII)
$undo = '@echo off' + "`r`n" + 'cd /d "%~dp0"' + "`r`n" +
    'if not exist SDL_orig.dll (echo SDL_orig.dll not found: nothing to undo & pause & exit /b 1)' + "`r`n" +
    'del /q SDL.dll' + "`r`n" + 'ren SDL_orig.dll SDL.dll' + "`r`n" +
    'echo Done. DOSBox is back to the original SDL.dll. The zhtw folder and the launchers can be deleted.' + "`r`n" + 'pause' + "`r`n"
[IO.File]::WriteAllText((Join-Path $DosBox '還原DOSBox原狀.bat'), $undo, [Text.Encoding]::ASCII)

# 遊戲存檔用的資料夾（遊戲預設存到 C:\DSAVANT，而我們把遊戲資料夾當成 C 槽）
$save = Join-Path $Game 'DSAVANT'
$madeSave = $false
if (-not (Test-Path $save)) { New-Item -ItemType Directory $save | Out-Null; $madeSave = $true }

Write-Host ''
Write-Host '安裝完成。' -ForegroundColor Green
Write-Host ''
Write-Host "  DOSBox 資料夾：$DosBox"
Write-Host "  遊戲資料夾　：$Game"
if ($madeSave) { Write-Host '  已在遊戲資料夾新增空的 DSAVANT 資料夾（遊戲存檔用，沒有它存檔會失敗）。' }
Write-Host ''
Write-Host '開始玩：到 DOSBox 資料夾雙擊「啟動巫術7中文版.bat」（全螢幕請用另一個）。'
Write-Host '想還原：雙擊「還原DOSBox原狀.bat」。'
Write-Host ''
