# Установщик прошивки purple · формулы на M5StickC Plus2 (Windows)
# Запускается из install.bat. Сам скачивает arduino-cli, плату M5Stack и
# библиотеку M5Unified, собирает прошивку и заливает её на стик по USB.
# Всё ставится в %LOCALAPPDATA%\m5stik_installer и не мешает Arduino IDE.
#
# Запуск вручную:  powershell -ExecutionPolicy Bypass -File install.ps1 [-Port COM5]

param([string]$Port = '')

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch {}
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Version  = '1.5'
$Root     = Split-Path -Parent $PSScriptRoot
$Sketch   = Join-Path $Root 'm5stick_formulas'
$Tools    = Join-Path $env:LOCALAPPDATA 'm5stik_installer'
$Cli      = Join-Path $Tools 'arduino-cli.exe'
$CliUrl   = 'https://downloads.arduino.cc/arduino-cli/arduino-cli_latest_Windows_64bit.zip'
$Board    = 'm5stack:esp32:m5stack_stickc_plus2'

# отдельные папки, чтобы не трогать настройки Arduino IDE
$env:ARDUINO_DIRECTORIES_DATA      = Join-Path $Tools 'data'
$env:ARDUINO_DIRECTORIES_DOWNLOADS = Join-Path $Tools 'staging'
$env:ARDUINO_DIRECTORIES_USER      = Join-Path $Tools 'user'
$env:ARDUINO_BOARD_MANAGER_ADDITIONAL_URLS = 'https://static-cdn.m5stack.com/resource/arduino/package_m5stack_index.json'

function Step($n, $text) { Write-Host ''; Write-Host "[$n/5] $text" -ForegroundColor White }
function Ok($text)       { Write-Host "      $text" -ForegroundColor Gray }
function Fail($text) {
    Write-Host ''
    Write-Host "ОШИБКА: $text" -ForegroundColor Red
    exit 1
}
function Cli {
    & $Cli @args
    if ($LASTEXITCODE -ne 0) { throw "arduino-cli $($args -join ' ') завершился с ошибкой $LASTEXITCODE" }
}

Write-Host '==============================================' -ForegroundColor White
Write-Host "  purple · формулы на стике — установка v$Version" -ForegroundColor White
Write-Host '==============================================' -ForegroundColor White

if (-not (Test-Path (Join-Path $Sketch 'm5stick_formulas.ino'))) {
    Fail "не найден файл $Sketch\m5stick_formulas.ino. Распакуй архив целиком и запускай install.bat из него."
}

try {
    # ---------- 1. arduino-cli ----------
    Step 1 'Инструменты сборки (arduino-cli)'
    if (-not (Test-Path $Cli)) {
        New-Item -ItemType Directory -Force -Path $Tools | Out-Null
        $zip = Join-Path $Tools 'arduino-cli.zip'
        Ok 'скачиваю arduino-cli…'
        Invoke-WebRequest -UseBasicParsing -Uri $CliUrl -OutFile $zip
        Expand-Archive -Force -Path $zip -DestinationPath $Tools
        Remove-Item $zip
    }
    Ok 'готово'

    # ---------- 2. плата M5Stack ----------
    Step 2 'Пакет платы M5Stack (в первый раз ~500 МБ, 5–15 минут)'
    Cli core update-index
    Cli core install m5stack:esp32
    Ok 'готово'

    # ---------- 3. библиотека ----------
    Step 3 'Библиотека M5Unified'
    Cli lib update-index
    Cli lib install M5Unified
    Ok 'готово'

    # раздел памяти: нужен со SPIFFS (там хранятся страницы)
    $fqbn = $Board
    try {
        $d = (& $Cli board details -b $Board --format json | Out-String) | ConvertFrom-Json
        if ($d.PSObject.Properties.Name -contains 'board') { $d = $d.board }
        $opt = $d.config_options | Where-Object { $_.option -eq 'PartitionScheme' }
        if ($opt) {
            $sel = $opt.values | Where-Object { $_.selected }
            if (-not ($sel -and $sel.value_label -match 'SPIFFS')) {
                $sp = $opt.values | Where-Object { $_.value_label -match 'SPIFFS' } | Select-Object -First 1
                if ($sp) { $fqbn = "${Board}:PartitionScheme=$($sp.value)"; Ok "раздел памяти: $($sp.value_label)" }
            }
        }
    } catch { Ok 'раздел памяти: по умолчанию' }

    # ---------- 4. порт ----------
    Step 4 'Ищу стик на USB'
    while (-not $Port) {
        $all = @(Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match '\(COM\d+\)' } |
            ForEach-Object { [pscustomobject]@{ Port = [regex]::Match($_.Name, 'COM\d+').Value; Name = $_.Name } })
        $usb = @($all | Where-Object { $_.Name -match 'USB|CH9|CH34|CP210|Serial|ESP|JTAG' -and $_.Name -notmatch 'Bluetooth' })
        if ($usb.Count -eq 0) { $usb = @($all | Where-Object { $_.Name -notmatch 'Bluetooth' }) }

        if ($usb.Count -eq 1) {
            $Port = $usb[0].Port
            Ok "нашёл: $($usb[0].Name)"
        } elseif ($usb.Count -gt 1) {
            Write-Host '      Найдено несколько портов:'
            for ($i = 0; $i -lt $usb.Count; $i++) { Write-Host ("        {0}) {1}" -f ($i + 1), $usb[$i].Name) }
            $n = Read-Host '      Номер порта стика'
            if ($n -match '^\d+$' -and [int]$n -ge 1 -and [int]$n -le $usb.Count) { $Port = $usb[[int]$n - 1].Port }
        } else {
            Write-Host '      Стик не найден.' -ForegroundColor Yellow
            Write-Host '      • подключи стик кабелем USB-C и включи его'
            Write-Host '      • кабель должен передавать данные (не только зарядка)'
            Write-Host '      • нужен драйвер CH9102: https://www.wch-ic.com/downloads/CH343SER_EXE.html'
            Read-Host '      Нажми Enter, чтобы поискать снова' | Out-Null
        }
    }

    # ---------- 5. сборка и прошивка ----------
    Step 5 "Собираю и прошиваю ($Port). Не отключай стик!"
    Cli compile --fqbn $fqbn --upload -p $Port $Sketch
}
catch {
    Write-Host ''
    Write-Host $_.Exception.Message -ForegroundColor Red
    Write-Host ''
    Write-Host 'Что проверить:' -ForegroundColor Yellow
    Write-Host '  • есть интернет (нужен только при первом запуске)'
    Write-Host '  • закрыт Arduino IDE и другие программы, которые держат порт'
    Write-Host '  • другой кабель или другой USB-разъём'
    Write-Host '  • запусти install.bat ещё раз'
    exit 1
}

Write-Host ''
Write-Host '==============================================' -ForegroundColor Green
Write-Host "  Готово! Прошивка v$Version на стике." -ForegroundColor Green
Write-Host '  Подключись к Wi-Fi «M5Stick» (пароль 12345678)' -ForegroundColor Green
Write-Host '  и открой http://192.168.4.1' -ForegroundColor Green
Write-Host '==============================================' -ForegroundColor Green
exit 0
