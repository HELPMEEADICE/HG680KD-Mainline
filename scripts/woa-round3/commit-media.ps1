param(
    [Parameter(Mandatory)][string] $Stage,
    [switch] $AddWmi
)

$ErrorActionPreference = 'Stop'
$dism = Join-Path (Split-Path $Stage) 'woa-round2/kit/Deployment Tools/amd64/DISM/dism.exe'
$mount = Join-Path $Stage 'mount-pe'
$system32 = Join-Path $mount 'Windows/System32'
$donor = Join-Path $Stage 'mount-donor/Windows/System32'
$manifest = Join-Path $Stage 'wim-payload.csv'
$payload = [Collections.Generic.List[object]]::new()

function Invoke-Dism {
    & $dism /English @args "/LogPath:$Stage/dism-commit.log"
    if ($LASTEXITCODE -ne 0) { throw "DISM exit $LASTEXITCODE for $args" }
}

function Install-File([string] $Source, [string] $Destination) {
    $parent = Split-Path $Destination
    New-Item -ItemType Directory -Path $parent -Force | Out-Null
    $hash = (Get-FileHash -LiteralPath $Source).Hash
    if (Test-Path -LiteralPath $Destination) {
        # Backup mode preserves the image's existing ACLs for protected PE files.
        if ((Split-Path $Source -Leaf) -ine (Split-Path $Destination -Leaf)) {
            throw "Source and existing destination names differ: $Destination"
        }
        & robocopy.exe (Split-Path $Source) $parent (Split-Path $Source -Leaf) /B /COPY:DAT /IS /IT /R:0 /W:0 /NFL /NDL /NJH /NJS /NP
        if ($LASTEXITCODE -ge 8) { throw "Robocopy exit $LASTEXITCODE for $Destination" }
    } else {
        Copy-Item -LiteralPath $Source -Destination $Destination
    }
    if ((Get-FileHash -LiteralPath $Destination).Hash -ne $hash) { throw "Hash mismatch: $Destination" }
    $payload.Add([pscustomobject]@{
        Path = [IO.Path]::GetRelativePath($mount, $Destination)
        Bytes = (Get-Item -LiteralPath $Destination).Length
        SHA256 = $hash
    })
}

Start-Transcript -LiteralPath (Join-Path $Stage 'commit-media.log')
try {
    $imports = Get-Content -Raw -LiteralPath (Join-Path $Stage 'pe-imports.json') | ConvertFrom-Json
    if (@($imports.unresolved | Where-Object kind -EQ normal).Count -or $imports.missing_normal_symbols.Count) {
        throw 'WinPE payload has unresolved normal PE imports'
    }
    if ($AddWmi) {
        Invoke-Dism "/Image:$mount" /Add-Package "/PackagePath:$Stage/oci/WinPE-WMI.cab" "/PackagePath:$Stage/oci/en-us/WinPE-WMI_en-us.cab"
    }

    $files = @($imports.payload) + 'devmgmt.msc'
    foreach ($name in $files) {
        Install-File (Join-Path $donor $name) (Join-Path $system32 $name)
        foreach ($language in 'en-US', 'zh-CN') {
            $resource = if ($name -eq 'devmgmt.msc') { $name } else { "$name.mui" }
            $relative = Join-Path $language $resource
            $source = Join-Path $donor $relative
            if (Test-Path -LiteralPath $source -PathType Leaf) {
                Install-File $source (Join-Path $system32 $relative)
            }
        }
    }

    $apps = Join-Path $mount 'Program Files'
    Install-File "$Stage/WoaDesktop.exe" "$apps/WoA Desktop/WoaDesktop.exe"
    foreach ($file in Get-ChildItem -LiteralPath "$Stage/downloads/cpuz" -File) {
        Install-File $file.FullName "$apps/CPU-Z-ARM64/$($file.Name)"
    }
    foreach ($file in Get-ChildItem -LiteralPath "$Stage/downloads/explorerpp" -File) {
        Install-File $file.FullName "$apps/Explorer++/$($file.Name)"
    }
    Install-File "$PSScriptRoot/startnet.cmd" "$system32/startnet.cmd"
    Install-File "$PSScriptRoot/WoaInit.cmd" "$system32/WoaInit.cmd"
    Install-File "$PSScriptRoot/WoaUnattend.xml" "$system32/WoaUnattend.xml"

    $desktop = Join-Path $mount 'Users/Public/Desktop'
    New-Item -ItemType Directory -Path $desktop -Force | Out-Null
    $shell = New-Object -ComObject WScript.Shell
    $shortcuts = [ordered]@{
        'CPU-Z ARM64' = 'X:\Program Files\CPU-Z-ARM64\cpuz_arm64.exe'
        'Task Manager' = 'X:\Windows\System32\Taskmgr.exe'
        'File Explorer' = 'X:\Program Files\Explorer++\Explorer++.exe'
    }
    foreach ($item in $shortcuts.GetEnumerator()) {
        $link = Join-Path $desktop ($item.Key + '.lnk')
        $shortcut = $shell.CreateShortcut($link)
        $shortcut.TargetPath = $item.Value
        $shortcut.WorkingDirectory = Split-Path $item.Value
        if ($item.Key -eq 'File Explorer') { $shortcut.Arguments = 'X:\' }
        $shortcut.Save()
        if ($shell.CreateShortcut($link).TargetPath -ine $item.Value) { throw "Shortcut target mismatch: $link" }
        $payload.Add([pscustomobject]@{
            Path = [IO.Path]::GetRelativePath($mount, $link)
            Bytes = (Get-Item -LiteralPath $link).Length
            SHA256 = (Get-FileHash -LiteralPath $link).Hash
        })
    }
    $payload | Export-Csv -LiteralPath $manifest -NoTypeInformation
    Invoke-Dism /Unmount-Image "/MountDir:$mount" /Commit /CheckIntegrity
    Invoke-Dism /Get-ImageInfo "/ImageFile:$Stage/boot.wim" /Index:1
    Get-Item -LiteralPath "$Stage/boot.wim" | Format-List Length
    Get-FileHash -LiteralPath "$Stage/boot.wim" | Format-List Hash
    'COMMITTED'
} catch {
    Write-Host $_
    exit 1
} finally { Stop-Transcript }
