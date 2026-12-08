# Record a bug report (rood-boi for Windows): "Record bug report.bat" in the play folder starts this.
#
# The game runs as usual while it records your button presses. You play on COPIES of your saves
# and settings, so nothing you do while recording changes your own saves. When you close the game
# window, one zip file is made in the bug-reports folder: attach it to your GitHub issue. With it
# we can replay what you did on our PC and see the bug happen.
#
# The zip holds: the recording (your button presses), copies of your saves and settings as they
# were when you started, the game's log (with timing lines, for slowdowns) and a short info file
# (which game file, Windows version, graphics card). Your Windows user name is taken out of them.
#
# (pc/tools/bug_report/record-bug-report.ps1 in the source; pc/tools/replay_report.py replays a zip.
#  -Exe NAME picks the game without asking; -NoWait skips the closing pause and Explorer, for tests.)
param([string]$Exe = "", [switch]$NoWait)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)  # this file is <play folder>\pc\bug-report\
Set-Location -LiteralPath $Root
[Environment]::CurrentDirectory = $Root

function Say([string]$Text = "") { Write-Host $Text }
function Finish([int]$Code) {
    if (-not $NoWait) { Say; Read-Host "Press Enter to close this window" | Out-Null }
    exit $Code
}
function Stop-WithProblem([string]$Text) {
    Say; Write-Host "PROBLEM: $Text" -ForegroundColor Yellow
    Finish 1
}
function Get-FullPath([string]$Path) {
    if ([IO.Path]::IsPathRooted($Path)) { return $Path }
    return [IO.Path]::GetFullPath((Join-Path $Root $Path))
}

Say "=== Record a bug report ==="
Say

# --- Which game -------------------------------------------------------------------------------
$games = @()
foreach ($g in @(@("rood.exe", "the game"), @("rood-callo.exe", "the game with Merlose"),
                 @("rood-extras.exe", "the game with the extras (without Merlose)"))) {
    if (Test-Path -LiteralPath (Join-Path $Root $g[0])) { $games += , $g }
}
if ($Exe) {
    if (-not (Test-Path -LiteralPath (Join-Path $Root $Exe))) { Stop-WithProblem "There is no $Exe in this folder." }
} elseif ($games.Count -eq 0) {
    Stop-WithProblem "There is no rood.exe in this folder. Run this from the folder the builder made."
} elseif ($games.Count -eq 1) {
    $Exe = $games[0][0]
} else {
    Say "Which one shows the bug?"
    for ($i = 0; $i -lt $games.Count; $i++) { Say ("  {0} = {1} ({2})" -f ($i + 1), $games[$i][1], $games[$i][0]) }
    while (-not $Exe) {
        $answer = Read-Host "Type its number and press Enter"
        if ($null -eq $answer) { Stop-WithProblem "No answer." }
        $n = 0
        if ([int]::TryParse($answer.Trim(), [ref]$n) -and $n -ge 1 -and $n -le $games.Count) { $Exe = $games[$n - 1][0] }
    }
}

# --- The session folder: start\ = your saves and settings now (they go into the zip), play\ = copies to play on
$stamp = Get-Date -Format "yyyy-MM-dd_HH-mm-ss"
$reports = Join-Path $Root "bug-reports"
$session = Join-Path $reports "session-$stamp"
$report = Join-Path $session "report"  # what goes into the zip
$start = Join-Path $report "start"
$play = Join-Path $session "play"
New-Item -ItemType Directory -Force -Path $start, $play | Out-Null

# Settings (the game's own reading rules: "key value", "default" or nothing = the built-in path)
$settingsFile = if ($env:ROOD_SETTINGS) { Get-FullPath $env:ROOD_SETTINGS } else { Join-Path $Root "pc\user\settings.cfg" }
$settingLines = @()
if (Test-Path -LiteralPath $settingsFile) { $settingLines = @(Get-Content -LiteralPath $settingsFile) }
function Get-Setting([string]$Name) {
    $value = ""
    foreach ($line in $settingLines) {
        if ($line.Trim() -match '^(\S+)\s*(.*)$' -and $Matches[1] -eq $Name) {
            $value = $Matches[2].Trim()
            if ($value.Length -ge 2 -and $value.StartsWith('"') -and $value.EndsWith('"')) { $value = $value.Substring(1, $value.Length - 2) }
            if ($value -eq "default") { $value = "" }
        }
    }
    return $value
}

$info = New-Object System.Collections.Generic.List[string]
$native = (Get-Setting "native_saves") -ne "0"
$saveRoot = Get-Setting "save_dir"
if (-not $saveRoot) { $saveRoot = "pc/save/saves" }
$info.Add("saves: " + $(if ($native) { "native" } else { "card" }))

Say "Copying your saves (you play on the copies; your own saves stay as they are)..."
foreach ($slot in 1, 2) {
    $cardSetting = Get-Setting "card$slot"
    $cardName = if ($cardSetting) { $cardSetting } else { "pc/save/card$slot.mcd" }
    $card = Get-FullPath $cardName
    $hasCard = Test-Path -LiteralPath $card -PathType Leaf
    if ($hasCard) {
        # the card and what is kept beside it (<card>.container<N>, <card>.bigbag<N>)
        Copy-Item -LiteralPath $card -Destination (Join-Path $start "card$slot.mcd")
        $leaf = Split-Path -Leaf $card
        foreach ($f in @(Get-ChildItem -LiteralPath (Split-Path -Parent $card) -File | Where-Object { $_.Name.StartsWith("$leaf.") })) {
            Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $start ("card$slot.mcd" + $f.Name.Substring($leaf.Length)))
        }
    }
    $info.Add("card${slot}: " + $(if ($hasCard) { "yes" } else { "no" }))
    if ($native) {
        # one file per save (.rsav, the bigger bag's .bigbag...) in <save_dir>\slot<N>
        $dir = Get-FullPath "$saveRoot/slot$slot"
        $hasDir = Test-Path -LiteralPath $dir -PathType Container
        if ($hasDir) {
            New-Item -ItemType Directory -Force -Path (Join-Path $start "saves") | Out-Null
            Copy-Item -LiteralPath $dir -Destination (Join-Path $start "saves\slot$slot") -Recurse
        }
        # The game takes the card's saves into the folder once (imported.txt lists the cards it took):
        # if that hasn't happened yet, it happens at the start of the recording too.
        $import = $false
        if ($hasCard) {
            $done = @()
            $list = Join-Path $dir "imported.txt"
            if (Test-Path -LiteralPath $list) { $done = @(Get-Content -LiteralPath $list | ForEach-Object { $_.Trim().Replace('\', '/') }) }
            $import = -not ($done -contains $cardName.Replace('\', '/'))
        }
        $info.Add("import${slot}: " + $(if ($import) { "yes" } else { "no" }))
    }
}
if (Test-Path -LiteralPath $settingsFile) { Copy-Item -LiteralPath $settingsFile -Destination (Join-Path $report "settings.cfg") }
$info.Add("settings: " + $(if (Test-Path -LiteralPath $settingsFile) { "yes" } else { "no (first start: the game's defaults)" }))
Copy-Item -Path (Join-Path $start "*") -Destination $play -Recurse
if (Test-Path -LiteralPath (Join-Path $report "settings.cfg")) { Copy-Item -LiteralPath (Join-Path $report "settings.cfg") -Destination (Join-Path $play "settings.cfg") }

# --- Play ---------------------------------------------------------------------------------------
foreach ($name in "ROOD_CARD1", "ROOD_CARD2", "ROOD_SAVE_DIR", "ROOD_SAVE_IMPORT1", "ROOD_SAVE_IMPORT2", "ROOD_REPLAY") {
    Remove-Item -LiteralPath "env:$name" -ErrorAction SilentlyContinue
}
foreach ($slot in 1, 2) {
    $copy = Join-Path $play "card$slot.mcd"
    if (-not $native) {
        Set-Item -LiteralPath "env:ROOD_CARD$slot" -Value $copy
    } elseif ($info -contains "import${slot}: yes") {
        Set-Item -LiteralPath "env:ROOD_SAVE_IMPORT$slot" -Value $copy
    }
}
if ($native) {
    # relative to the play folder: the game makes the save folder one path piece at a time, and on Windows
    # it can't get past "C:" (access denied), so a full path on C: (Desktop, Downloads...) would fail
    $env:ROOD_SAVE_DIR = "bug-reports/session-$stamp/play/saves"
    New-Item -ItemType Directory -Force -Path (Join-Path $play "saves") | Out-Null
}
$env:ROOD_SETTINGS = Join-Path $play "settings.cfg"
$env:ROOD_RECORD = Join-Path $report "recording.rec"
$env:ROOD_PERF = "1"  # timing lines in the log, for slowdowns
if (-not $env:ROOD_RENDERER) { $env:ROOD_RENDERER = "vulkan" }
if (-not $env:ROOD_GI) { $env:ROOD_GI = "1" }
New-Item -ItemType Directory -Force -Path (Join-Path $Root "pc\build\boot") | Out-Null
$gameArgs = @("--window", "--skip-movies")
$rawLog = Join-Path $session "rood.log"

Say
Say "Starting $Exe. Play until the bug happens (from the title screen: Continue and load"
Say "your save, or New Game), then close the game window. Everything you press is recorded."
Say "Saves you make now go to the copies and are not kept."
$started = Get-Date
$game = Start-Process -FilePath (Join-Path $Root $Exe) -ArgumentList $gameArgs -WorkingDirectory $Root `
    -RedirectStandardError $rawLog -NoNewWindow -PassThru
$null = $game.Handle  # (keeps the exit code readable)
$game.WaitForExit()
$exitCode = $game.ExitCode
$ended = Get-Date

# --- The report ------------------------------------------------------------------------------------
Say
Say "Making the bug report..."
# Your Windows user name out of everything that goes into the zip
$profileDir = [Environment]::GetFolderPath("UserProfile")
function Hide-UserName([string]$Text, [switch]$PathsOnly) {
    if ($profileDir) {
        $hidden = ((Split-Path -Parent $profileDir) + "\<user>").Replace('$', '$$')
        $Text = [regex]::Replace($Text, [regex]::Escape($profileDir), $hidden, "IgnoreCase")
    }
    $Text = [regex]::Replace($Text, '(?i)([a-z]:[\\/]+(?:Users|Documents and Settings)[\\/]+)[^\\/\r\n"<>|:*?]+', '$1<user>')
    if (-not $PathsOnly -and $env:USERNAME -and $env:USERNAME.Length -ge 3) {
        $Text = [regex]::Replace($Text, '(?i)(?<![A-Za-z0-9])' + [regex]::Escape($env:USERNAME) + '(?![A-Za-z0-9])', '<user>')
    }
    return $Text
}
$logText = ""
if (Test-Path -LiteralPath $rawLog) { $logText = [IO.File]::ReadAllText($rawLog) }
[IO.File]::WriteAllText((Join-Path $report "rood.log"), (Hide-UserName $logText))
$settingsCopy = Join-Path $report "settings.cfg"
if (Test-Path -LiteralPath $settingsCopy) { [IO.File]::WriteAllText($settingsCopy, (Hide-UserName ([IO.File]::ReadAllText($settingsCopy)) -PathsOnly)) }

$exeFile = Get-Item -LiteralPath (Join-Path $Root $Exe)
$lines = New-Object System.Collections.Generic.List[string]
$lines.Add("rood-boi bug report (Record bug report.bat)")
$lines.Add("exe: $Exe")
$lines.Add("exe size: $($exeFile.Length)")
$lines.Add("exe sha256: " + (Get-FileHash -LiteralPath $exeFile.FullName -Algorithm SHA256).Hash.ToLower())
$lines.Add("exe date: " + $exeFile.LastWriteTime.ToString("yyyy-MM-dd HH:mm:ss"))
$buildInfo = Join-Path $Root "build-info.txt"  # written by the builder: which source it built
if (Test-Path -LiteralPath $buildInfo) {
    foreach ($l in Get-Content -LiteralPath $buildInfo) { if ($l.Trim()) { $lines.Add("build " + $l.Trim()) } }
}
$lines.Add("args: " + ($gameArgs -join " "))
$lines.Add("started: " + $started.ToString("yyyy-MM-dd HH:mm:ss zzz"))
$lines.Add("ended: " + $ended.ToString("yyyy-MM-dd HH:mm:ss zzz"))
$lines.Add("exit code: $exitCode")
$rec = Join-Path $report "recording.rec"
if (Test-Path -LiteralPath $rec) {
    $last = Get-Content -LiteralPath $rec -Tail 1
    if ($last -match '^E (\d+)') { $lines.Add("recording vsyncs: $($Matches[1]) (about $([math]::Round([int64]$Matches[1] / 60)) s)") }
} else {
    $lines.Add("recording: missing")
}
foreach ($l in $info) { $lines.Add($l) }
try {
    $os = Get-CimInstance Win32_OperatingSystem
    $lines.Add("windows: $($os.Caption) $($os.Version) $($os.OSArchitecture)")
    $lines.Add("memory: $([math]::Round($os.TotalVisibleMemorySize / 1MB, 1)) GB")
    foreach ($c in @(Get-CimInstance Win32_Processor)) { $lines.Add("cpu: $($c.Name.Trim())") }
    foreach ($v in @(Get-CimInstance Win32_VideoController)) { $lines.Add("graphics card: $($v.Name), driver $($v.DriverVersion)") }
} catch {
    $lines.Add("windows: " + [Environment]::OSVersion.VersionString)
}
$gpu = [regex]::Match($logText, '(?m)^(\[vk\] .+?, Vulkan \d|\[gl\] .+?, OpenGL ).*$')
if ($gpu.Success) { $lines.Add("game's gpu line: " + $gpu.Value.Trim()) }
foreach ($name in @(Get-ChildItem env: | Where-Object { $_.Name -like "ROOD_*" } | Sort-Object Name)) {
    if ($name.Name -notin "ROOD_RPC", "ROOD_RPC_TOKEN_FILE", "ROOD_RECORD", "ROOD_SETTINGS", "ROOD_SAVE_DIR", "ROOD_SAVE_IMPORT1", "ROOD_SAVE_IMPORT2", "ROOD_CARD1", "ROOD_CARD2") {
        $lines.Add("env $($name.Name): $($name.Value)")
    }
}
[IO.File]::WriteAllText((Join-Path $report "info.txt"), (Hide-UserName (($lines -join "`r`n") + "`r`n")))

$zip = Join-Path $reports "report-$stamp.zip"
try {
    # Entry by entry, with / between folders: Windows PowerShell's Compress-Archive and ZipFile.CreateFromDirectory
    # write \, which unzip on Linux and macOS takes as part of the file name.
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $stream = [IO.File]::Open($zip, [IO.FileMode]::Create)
    $archive = New-Object IO.Compression.ZipArchive($stream, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($f in @(Get-ChildItem -LiteralPath $report -Recurse -File)) {
            $entry = $f.FullName.Substring($report.Length).TrimStart('\').Replace('\', '/')
            $null = [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $f.FullName, $entry, [IO.Compression.CompressionLevel]::Optimal)
        }
    } finally {
        $archive.Dispose()
        $stream.Dispose()
    }
} catch {
    Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
    Compress-Archive -Path (Join-Path $report "*") -DestinationPath $zip -Force
}
if (-not (Test-Path -LiteralPath $zip)) { Stop-WithProblem "The zip could not be made. The files are in $session" }
Remove-Item -LiteralPath $session -Recurse -Force -ErrorAction SilentlyContinue

Say
if ($exitCode -ne 0) { Say "(The game stopped with an error, code ${exitCode}: that is in the report too.)" }
Write-Host "Done! Your bug report is:" -ForegroundColor Green
Say "  $zip"
Say
Say "Attach this zip file to your GitHub issue (drag it into the comment box), and"
Say "write what went wrong and roughly when."
if (-not $NoWait) {
    Say "The folder with it opens now."
    Start-Process explorer.exe -ArgumentList "/select,`"$zip`""
}
Finish 0
