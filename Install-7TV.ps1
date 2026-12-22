$ErrorActionPreference = "Stop"
$homeDir = Join-Path $env:LOCALAPPDATA "DiscordPhoenix\sunbird"
$plugins = Join-Path $homeDir "plugins"
if (!(Test-Path -LiteralPath $plugins -PathType Container)) { throw "Sunbird plugins folder not found: $plugins" }

$source = Join-Path $PSScriptRoot "7tv.js"
$dll = Join-Path $PSScriptRoot "7tv-picker.dll"
$hash = (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash.ToLowerInvariant()
if (![IO.File]::ReadAllText($source).Contains('const pickerHash = "' + $hash + '";')) {
    throw "7tv.js and 7tv-picker.dll do not match. Extract the complete release."
}
$native = Join-Path $homeDir "native"
New-Item -ItemType Directory -Path $native -Force | Out-Null
$cached = Join-Path $native "$hash.dll"
if (!(Test-Path -LiteralPath $cached)) { [IO.File]::Copy($dll, $cached) }
if ((Get-FileHash -LiteralPath $cached).Hash -ne $hash) { throw "The cached DLL is damaged: $cached" }

$target = Join-Path $plugins "7tv.js"
if (Test-Path -LiteralPath $target) {
    if ((Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $source).Hash) {
        $backup = "$target.$(Get-Date -Format yyyyMMdd-HHmmss-fff).bak"
        $temp = "$target.$([guid]::NewGuid()).tmp"
        [IO.File]::Copy($source, $temp)
        [IO.File]::Replace($temp, $target, $backup)
        Write-Output "Previous version saved to $backup"
    }
} else {
    [IO.File]::Copy($source, $target)
}
Write-Output "7TV installed. Restart Sunbird, then review its native code prompt to enable the image grid."
